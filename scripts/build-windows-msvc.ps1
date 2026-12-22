<#
.SYNOPSIS
  Release build of Core Code with MSVC for Windows x64 or ARM64 (the same steps as CI).

.DESCRIPTION
  1. MSVC environment (vcvarsall via vswhere) unless cl.exe is already in PATH.
  2. libssh2 + OpenSSL from vcpkg for the target triplet (x64-windows / arm64-windows).
  3. CMake + Ninja release build; QScintilla is built from source (bundled).
     ARM64 is cross-compiled on an x64 PC: -QtDir is the Qt for ARM64
     (msvc2022_arm64), -QtHostDir the x64 Qt of the same version (its tools run the build).
  4. dist\CoreCode-<arch>\: SshEditor.exe, Qt (windeployqt), vcpkg DLLs, themes, translations;
     dist\CoreCode-<version>-windows-<arch>.zip

.EXAMPLE
  .\scripts\build-windows-msvc.ps1 -QtDir C:\Qt\6.8.3\msvc2022_64
  .\scripts\build-windows-msvc.ps1 -Arch arm64 -QtDir C:\Qt\6.8.3\msvc2022_arm64 -QtHostDir C:\Qt\6.8.3\msvc2022_64
#>
param(
    [ValidateSet("x64", "arm64")] [string]$Arch = "x64",
    [Parameter(Mandatory = $true)] [string]$QtDir,
    [string]$QtHostDir = "",
    [string]$Version = "",
    [string]$Vcpkg = $(if ($env:VCPKG_INSTALLATION_ROOT) { $env:VCPKG_INSTALLATION_ROOT } elseif ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { "C:\vcpkg" }),
    [string]$OutDir = "dist",
    [switch]$NoZip
)

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

function Step($text) { Write-Host "`n==> $text" -ForegroundColor Cyan }
$PSNativeCommandUseErrorActionPreference = $false
$script:lastLog = @()
# Runs a native command, shows its output and keeps it; on failure the tail goes into
# the error message (and into a GitHub Actions annotation, which is readable without logs).
function Invoke-Logged([string]$what, [scriptblock]$cmd) {
    $script:lastLog = @()
    & $cmd 2>&1 | ForEach-Object { $line = "$_"; Write-Host $line; $script:lastLog += $line }
    if ($LASTEXITCODE -ne 0) { Fail "$what failed (exit code $LASTEXITCODE)" }
}
function Fail($text) {
    Write-Host "ERROR: $text" -ForegroundColor Red
    if ($env:GITHUB_ACTIONS) {
        $important = @($script:lastLog | Where-Object { $_ -match '(?i)\berror\b|CMake Error|fatal|not found|cannot|failed' } | Select-Object -Last 25)
        $tail = @($script:lastLog | Select-Object -Last 25)
        $body = (@($text, "--- errors ---") + $important + @("--- last lines ---") + $tail) -join "`n"
        $body = $body.Replace('%', '%25').Replace("`r", '').Replace("`n", '%0A')
        Write-Host "::error title=$($MyInvocation.ScriptName | Split-Path -Leaf)::$body"
    }
    exit 1
}

if (-not $Version) {
    $m = Select-String -Path (Join-Path $root "CMakeLists.txt") -Pattern 'set\(CORECODE_VERSION\s+"([0-9.]+)"'
    $Version = if ($m) { $m.Matches[0].Groups[1].Value } else { "0.0.0" }
}
$triplet = "$Arch-windows"
$cross = $Arch -eq "arm64" -and $env:PROCESSOR_ARCHITECTURE -ne "ARM64"
if ($cross -and -not $QtHostDir) { Fail "Cross-compiling for ARM64 needs -QtHostDir (x64 Qt of the same version)" }
if (-not $QtHostDir) { $QtHostDir = $QtDir }
# CMake reads these inside its own strings: backslashes would be escape sequences ("\a" in D:\a\...)
$QtDir = $QtDir.Replace('\', '/')
$QtHostDir = $QtHostDir.Replace('\', '/')
$Vcpkg = $Vcpkg.Replace('\', '/')

# ---- MSVC environment
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    Step "MSVC environment ($Arch)"
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { Fail "Visual Studio not found (vswhere.exe)" }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { Fail "Visual Studio with C++ tools not found" }
    $vcvarsArch = if ($Arch -eq "x64") { "x64" } elseif ($cross) { "amd64_arm64" } else { "arm64" }
    $envDump = & cmd.exe /c "`"$vs\VC\Auxiliary\Build\vcvarsall.bat`" $vcvarsArch >nul && set"
    foreach ($line in $envDump) {
        if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2]) }
    }
}

# ---- libssh2 + OpenSSL
Step "vcpkg: libssh2 + OpenSSL ($triplet)"
$vcpkgExe = Join-Path $Vcpkg "vcpkg.exe"
if (-not (Test-Path $vcpkgExe)) { Fail "vcpkg not found in $Vcpkg (-Vcpkg or VCPKG_ROOT)" }
Invoke-Logged "vcpkg install" { & $vcpkgExe install "libssh2[core,openssl]:$triplet" "openssl:$triplet" }

# ---- build
$build = Join-Path $root "build-msvc-$Arch"
Step "Release build $Version ($Arch)"
$cmakeArgs = @("-S", $root, "-B", $build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
    "-DCMAKE_TOOLCHAIN_FILE=$Vcpkg/scripts/buildsystems/vcpkg.cmake", "-DVCPKG_TARGET_TRIPLET=$triplet",
    "-DCMAKE_PREFIX_PATH=$QtDir", "-DCORECODE_BUNDLED_QSCINTILLA=ON", "-DCORECODE_VERSION=$Version")
if ($cross) {
    $cmakeArgs += @("-DCMAKE_SYSTEM_NAME=Windows", "-DCMAKE_SYSTEM_PROCESSOR=ARM64", "-DQT_HOST_PATH=$QtHostDir")
}
Invoke-Logged "cmake configure" { & cmake @cmakeArgs }
Invoke-Logged "build" { & cmake --build $build }
$exe = Join-Path $build "SshEditor.exe"
if (-not (Test-Path $exe)) { Fail "No $exe" }

# ---- layout
Step "Layout"
$out = Join-Path $root $OutDir
$layout = Join-Path $out "CoreCode-$Arch"
if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
New-Item -ItemType Directory -Force -Path $layout | Out-Null
Copy-Item $exe $layout
Get-ChildItem (Join-Path $Vcpkg "installed\$triplet\bin") -Filter *.dll | ForEach-Object { Copy-Item $_.FullName $layout }

$windeployqt = Join-Path $QtHostDir "bin\windeployqt.exe"
if (-not (Test-Path $windeployqt)) { Fail "windeployqt not found in $QtHostDir\bin" }
$deployArgs = @("--release", "--no-system-d3d-compiler", "--no-opengl-sw", "--no-compiler-runtime")
if ($cross) {
    # Target Qt's paths come from its qtpaths wrapper (the ARM64 tools cannot run here)
    $qtpaths = @("qtpaths.bat", "qtpaths6.bat", "qtpaths.exe") | ForEach-Object { Join-Path $QtDir "bin\$_" } |
        Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $qtpaths) { Fail "No qtpaths wrapper in $QtDir\bin" }
    $deployArgs += @("--qtpaths", $qtpaths)
}
Invoke-Logged "windeployqt" { & $windeployqt @deployArgs (Join-Path $layout "SshEditor.exe") }
if (-not (Test-Path (Join-Path $layout "Qt6PrintSupport.dll"))) {
    Copy-Item (Join-Path $QtDir "bin\Qt6PrintSupport.dll") $layout
}
# MSVC runtime next to the exe (no separate VC++ Redistributable install needed)
$redist = Get-ChildItem "$env:VCToolsRedistDir\$Arch" -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue | Select-Object -First 1
if ($redist) { Copy-Item (Join-Path $redist.FullName "*.dll") $layout }
else { Write-Warning "MSVC runtime DLLs not found (VCToolsRedistDir); users will need the VC++ Redistributable" }

Copy-Item (Join-Path $root "themes") (Join-Path $layout "themes") -Recurse
New-Item -ItemType Directory -Force -Path (Join-Path $layout "translations") | Out-Null
Copy-Item (Join-Path $root "translations\*.qm") (Join-Path $layout "translations")
Get-ChildItem $layout -Recurse -Include *.pdb | Remove-Item -Force -ErrorAction SilentlyContinue

# Optional Authenticode signature: CORECODE_SIGN_PFX (path to a .pfx) and CORECODE_SIGN_PASSWORD.
# In CI they come from the WINDOWS_CERT_PFX_BASE64 / WINDOWS_CERT_PASSWORD secrets; without them nothing is signed.
if ($env:CORECODE_SIGN_PFX) {
    Step "Sign"
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -Last 1
    if (-not $signtool) { Fail "signtool.exe not found (Windows 10/11 SDK)" }
    $ts = if ($env:CORECODE_SIGN_TIMESTAMP) { $env:CORECODE_SIGN_TIMESTAMP } else { "http://timestamp.digicert.com" }
    & $signtool.FullName sign /f $env:CORECODE_SIGN_PFX /p $env:CORECODE_SIGN_PASSWORD /fd SHA256 /tr $ts /td SHA256 `
        /d "Core Code" (Join-Path $layout "SshEditor.exe")
    if ($LASTEXITCODE -ne 0) { Fail "signtool failed" }
}

if (-not $NoZip) {
    Step "Zip"
    $zip = Join-Path $out "CoreCode-$Version-windows-$Arch.zip"
    if (Test-Path $zip) { Remove-Item $zip -Force }
    Compress-Archive -Path (Join-Path $layout "*") -DestinationPath $zip
    Write-Host "Archive: $zip"
}
Step "Done"
Write-Host "Folder: $layout"
