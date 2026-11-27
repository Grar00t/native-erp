param([switch]$Offline)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\FileHash.ps1"
$root = Split-Path -Parent $PSScriptRoot
$deps = Join-Path $root '.deps'
$archive = Join-Path $deps 'pdfium-win-x64-8179.tgz'
$hash = '836a77c9053f624839c66010cddea7b675628a36b8831d2330178bb169d241b6'
New-Item -ItemType Directory -Force -Path $deps | Out-Null
if (!(Test-Path -LiteralPath $archive)) {
    if ($Offline) { throw "Missing PDFium archive at $archive" }
    Invoke-WebRequest -UseBasicParsing -Uri 'https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/8179/pdfium-win-x64.tgz' -OutFile $archive
}
if ((Get-Sha256 $archive) -ne $hash) { throw 'PDFium archive SHA-256 mismatch' }
$kit = Join-Path $deps 'win'
New-Item -ItemType Directory -Force -Path $kit | Out-Null
tar.exe -xzf $archive -C $kit
if ($LASTEXITCODE) { throw 'PDFium extraction failed' }
$build = Join-Path $root 'build-win'
cmake -S $root -B $build -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE) { throw 'CMake configure failed' }
cmake --build $build --config Release --parallel 3
if ($LASTEXITCODE) { throw 'MSVC build failed' }
ctest --test-dir $build -C Release --output-on-failure
if ($LASTEXITCODE) { throw 'CTest failed' }
