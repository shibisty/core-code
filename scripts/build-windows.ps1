<#
.SYNOPSIS
  Release build of Core Code for Windows: a portable folder and a .zip.

.DESCRIPTION
  1. CMake + Ninja release build with Qt (MinGW from the Qt Online Installer).
  2. dist\CoreCode\: SshEditor.exe, Qt (windeployqt), MinGW runtime,
     libssh2 + OpenSSL, themes, translations.
  3. dist\CoreCode-<version>-windows-x64.zip

  QScintilla and libssh2 are expected in the Qt folder (lib + include), OpenSSL in MSYS2.

.EXAMPLE
  .\scripts\build-windows.ps1
  .\scripts\build-windows.ps1 -QtDir C:\Qt\6.11.1\mingw_64 -OpenSslDir C:\msys64\mingw64
  .\scripts\build-windows.ps1 -NoZip          # only the folder (used by build-store.ps1)
#>
param(
    [string]$Version = "",
    [string]$QtDir = "C:\Qt\6.11.1\mingw_64",
    [string]$QtTools = "C:\Qt\Tools",
    [string]$OpenSslDir = "C:\msys64\mingw64",
    [string]$BuildDir = "build-release",
    [string]$OutDir = "dist",
    [switch]$NoBuild,
    [switch]$NoZip
)

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

function Step($text) { Write-Host "`n==> $text" -ForegroundColor Cyan }
function Fail($text) { Write-Host "ERROR: $text" -ForegroundColor Red; exit 1 }

# Version: -Version, else set(CORECODE_VERSION "x.y.z" ...) in CMakeLists.txt
$version = $Version
if (-not $version) {
    $m = Select-String -Path (Join-Path $root "CMakeLists.txt") -Pattern 'set\(CORECODE_VERSION\s+"([0-9.]+)"'
    $version = if ($m) { $m.Matches[0].Groups[1].Value } else { "0.0.0" }
}

# ---- tools: Qt, MinGW, CMake, Ninja
$mingwDir = Get-ChildItem $QtTools -Directory -Filter "mingw*_64" -ErrorAction SilentlyContinue |
    Sort-Object Name -Descending | Select-Object -First 1
$pathAdd = @("$QtDir\bin")
if ($mingwDir) { $pathAdd += (Join-Path $mingwDir.FullName "bin") }
$pathAdd += @("$QtTools\CMake_64\bin", "$QtTools\Ninja")
$env:PATH = ($pathAdd -join ";") + ";" + $env:PATH

$windeployqt = Join-Path $QtDir "bin\windeployqt.exe"
if (-not (Test-Path $windeployqt)) { $windeployqt = Join-Path $QtDir "bin\windeployqt6.exe" }
if (-not (Test-Path $windeployqt)) { Fail "windeployqt not found in $QtDir\bin" }

# ---- build
$build = Join-Path $root $BuildDir
if (-not $NoBuild) {
    Step "Release build $version ($QtDir)"
    & cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_PREFIX_PATH=$QtDir" "-DOPENSSL_ROOT_DIR=$OpenSslDir" "-DCORECODE_VERSION=$version"
    if ($LASTEXITCODE -ne 0) { Fail "cmake configure failed" }
    & cmake --build $build --config Release
    if ($LASTEXITCODE -ne 0) { Fail "build failed" }
}
$exe = Join-Path $build "SshEditor.exe"
if (-not (Test-Path $exe)) { Fail "No $exe (run without -NoBuild)" }

# ---- layout
Step "Layout"
$out = Join-Path $root $OutDir
$layout = Join-Path $out "CoreCode"
if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
New-Item -ItemType Directory -Force -Path $layout | Out-Null
Copy-Item $exe $layout
foreach ($dll in @("libssh2*.dll", "libcrypto-3-x64.dll", "libssl-3-x64.dll", "zlib1.dll")) {
    Get-ChildItem $build -Filter $dll -ErrorAction SilentlyContinue | ForEach-Object { Copy-Item $_.FullName $layout }
}
if (-not (Test-Path (Join-Path $layout "libcrypto-3-x64.dll"))) {
    Fail "libcrypto-3-x64.dll was not found next to the build: libssh2 cannot start without it (see -OpenSslDir)"
}

& $windeployqt --release --compiler-runtime --no-system-d3d-compiler --no-opengl-sw (Join-Path $layout "SshEditor.exe")
if ($LASTEXITCODE -ne 0) { Fail "windeployqt failed" }
# QScintilla needs Qt6PrintSupport
if (-not (Test-Path (Join-Path $layout "Qt6PrintSupport.dll"))) {
    Copy-Item (Join-Path $QtDir "bin\Qt6PrintSupport.dll") $layout
}
if ($mingwDir) {
    foreach ($rt in @("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll")) {
        $src = Join-Path $mingwDir.FullName "bin\$rt"
        if ((Test-Path $src) -and -not (Test-Path (Join-Path $layout $rt))) { Copy-Item $src $layout }
    }
}
Copy-Item (Join-Path $root "themes") (Join-Path $layout "themes") -Recurse
New-Item -ItemType Directory -Force -Path (Join-Path $layout "translations") | Out-Null
Copy-Item (Join-Path $root "translations\*.qm") (Join-Path $layout "translations")
Get-ChildItem $layout -Recurse -Include *.pdb, *.debug | Remove-Item -Force -ErrorAction SilentlyContinue

if (-not $NoZip) {
    Step "Zip"
    $zip = Join-Path $out "CoreCode-$version-windows-x64.zip"
    if (Test-Path $zip) { Remove-Item $zip -Force }
    Compress-Archive -Path $layout -DestinationPath $zip
    Write-Host "Archive: $zip"
}
Step "Done"
Write-Host "Folder: $layout"
