param([switch]$Offline,[string]$Pdf)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\FileHash.ps1"
$root=Split-Path -Parent $PSScriptRoot
& "$PSScriptRoot\Build.ps1" -Offline:$Offline
$bin=Join-Path $root 'build-win\Release'
$work=Join-Path $root ('dist\run-'+[Guid]::NewGuid())
$payload=Join-Path $work 'NativeERP'
$null=New-Item -ItemType Directory -Path $payload -Force
$evidence=Join-Path $payload 'verification'
& "$PSScriptRoot\Test-Desktop.ps1" -Exe "$bin\NativeERP.exe" -Evidence $evidence -Pdf $Pdf | Tee-Object -Variable desktopLog
$desktopLog | Set-Content -Encoding UTF8 "$evidence\desktop.txt"
Copy-Item "$bin\NativeERP.exe","$bin\pdf-inspect.exe","$bin\pdfium.dll","$root\README.md" -Destination $payload
$legal=Join-Path $payload 'licenses\pdfium'
$null=New-Item -ItemType Directory -Force -Path $legal
Copy-Item "$root\.deps\win\LICENSE" $legal
Copy-Item "$root\.deps\win\licenses" $legal -Recurse
Copy-Item "$root\docs" $payload -Recurse
$tests = & ctest --test-dir "$root\build-win" -C Release -V 2>&1
if ($LASTEXITCODE) { throw 'CTest receipt failed' }
$tests | Set-Content -Encoding UTF8 "$evidence\ctest.txt"
$commit=& git -C $root rev-parse HEAD
if($LASTEXITCODE){throw 'A committed checkout is required for a release'}
if((& git -C $root status --porcelain --untracked-files=normal)){throw 'Release from a clean checkout'}
$receipt=[ordered]@{
    commit=$commit;utc=[DateTime]::UtcNow.ToString('o')
    tests='ctest.txt';desktop='desktop.txt'
    sha256=[ordered]@{}
}
foreach($name in 'NativeERP.exe','pdf-inspect.exe','pdfium.dll'){
    $receipt.sha256[$name]=Get-Sha256 (Join-Path $payload $name)
}
$receipt | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 "$evidence\receipt.json"
$zip=Join-Path $root 'dist\NativeERP-Windows-x64.zip'
tar.exe -caf $zip -C $payload .
if($LASTEXITCODE){throw 'ZIP archive failed'}
Get-Sha256 $zip
