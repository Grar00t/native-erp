param([Parameter(Mandatory)][string]$Evidence,[switch]$Offline)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/FileHash.ps1"
$root = Split-Path -Parent $PSScriptRoot
$evidenceDir = [IO.Directory]::CreateDirectory($Evidence).FullName
$receiptPath = Join-Path $evidenceDir 'receipt.json'
$payload = Join-Path ([IO.Path]::GetTempPath()) ('nativeerp-payload-'+[Guid]::NewGuid())
$receipt = [ordered]@{
    commit = (& git -C $root rev-parse HEAD)
    utc = [DateTime]::UtcNow.ToString('o')
    exit_codes = [ordered]@{ build = $null; desktop = $null }
    sha256 = [ordered]@{}
    measurements = $null
    payload_files = @()
}
$engine = (Get-Process -Id $PID).Path
try {
    $flags = if ($Offline) { @('-Offline') } else { @() }
    & $engine -NoProfile -File "$PSScriptRoot/Build.ps1" @flags
    $receipt.exit_codes.build = $LASTEXITCODE
    if ($receipt.exit_codes.build -ne 0) { throw "Build.ps1 exited $($receipt.exit_codes.build)" }
    $null = [IO.Directory]::CreateDirectory($payload)
    foreach ($file in 'NativeERP.exe','pdfium.dll') {
        Copy-Item -LiteralPath (Join-Path "$root/build-win/Release" $file) -Destination $payload
        $receipt.sha256[$file] = Get-Sha256 (Join-Path $payload $file)
    }
    $receipt.payload_files = @(Get-ChildItem -File $payload | Select-Object -ExpandProperty Name)
    & $engine -NoProfile -File "$PSScriptRoot/Test-Desktop.ps1" -Exe "$payload/NativeERP.exe" -Evidence $evidenceDir
    $receipt.exit_codes.desktop = $LASTEXITCODE
    if ($receipt.exit_codes.desktop -ne 0) { throw "Test-Desktop.ps1 exited $($receipt.exit_codes.desktop)" }
    $receipt.measurements = Get-Content -Raw "$evidenceDir/measurements.json" | ConvertFrom-Json
} finally {
    $json = $receipt | ConvertTo-Json -Depth 5
    [IO.File]::WriteAllText($receiptPath,$json)
    Write-Output $json
    if (Test-Path -LiteralPath $payload) { Remove-Item -LiteralPath $payload -Recurse -Force }
}
