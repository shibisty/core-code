<#
.SYNOPSIS
  Builds Core Code as an MSIX package for the Microsoft Store.

.DESCRIPTION
  1. Release build and folder layout (scripts\build-windows.ps1 -NoZip).
  2. AppxManifest.xml from packaging\msix\AppxManifest.xml.in + store.config.json,
     tile and icon assets from packaging\msix\Assets.
  3. resources.pri (MakePri), so Windows picks the right icon sizes.
  4. MakeAppx: dist-store\CoreCode_<version>_x64.msix and .msixupload for Partner Center.
  Optional: -Sign signs with a local test certificate (created on first use) so the package
  can be installed on this PC; -Install installs it; -Wack runs the App Certification Kit.

  Requires the Windows 10/11 SDK (makeappx, makepri, signtool).

.EXAMPLE
  .\scripts\build-store.ps1                          # package for upload to the Store
  .\scripts\build-store.ps1 -Version 1.1.0.0
  .\scripts\build-store.ps1 -Sign -Install           # test install on this PC
  .\scripts\build-store.ps1 -NoBuild -Sign -Install  # repackage the existing build
  .\scripts\build-store.ps1 -Arch arm64 -FromDir dist\CoreCode-arm64   # package an MSVC/ARM64 build (CI)
#>
param(
    [string]$Version = "",
    [string]$QtDir = "C:\Qt\6.11.1\mingw_64",
    [string]$QtTools = "C:\Qt\Tools",
    [string]$OpenSslDir = "C:\msys64\mingw64",
    [string]$OutDir = "dist-store",
    [string]$Arch = "x64",
    [string]$FromDir = "",     # package this ready folder (e.g. from build-windows-msvc.ps1) instead of building
    [switch]$NoBuild,
    [switch]$Sign,
    [switch]$Install,
    [switch]$Wack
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

# ---- settings
$cfgPath = Join-Path $root "packaging\msix\store.config.json"
$cfg = Get-Content $cfgPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($Version -eq "") { $Version = $cfg.version }
if ($Version -notmatch '^\d+\.\d+\.\d+\.\d+$') { Fail "Version must look like 1.0.0.0, not '$Version'" }
if ($Version.Split('.')[3] -ne "0") { Write-Warning "The Store requires the last part of the version to be 0 ($Version)" }
if ($cfg.publisher -like "*00000000-0000*") {
    Write-Warning "store.config.json still has the sample publisher. Fill identityName/publisher/publisherDisplayName from Partner Center before uploading."
}

# ---- Windows SDK
$sdkBin = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^10\.' -and (Test-Path (Join-Path $_.FullName "x64\makeappx.exe")) } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $sdkBin) { Fail "Windows 10/11 SDK not found (makeappx.exe). Install it from https://developer.microsoft.com/windows/downloads/windows-sdk/" }
$sdk = Join-Path $sdkBin.FullName "x64"
$makeappx = Join-Path $sdk "makeappx.exe"
$makepri = Join-Path $sdk "makepri.exe"
$signtool = Join-Path $sdk "signtool.exe"

# ---- build + layout (shared with the portable build)
$out = Join-Path $root $OutDir
$layout = Join-Path $out "layout"
New-Item -ItemType Directory -Force -Path $out | Out-Null
if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
if ($FromDir) {
    # Note: PowerShell names are case-insensitive, so this cannot be called $Layout ($layout is the package folder)
    $src = Resolve-Path $FromDir
    if (-not (Test-Path (Join-Path $src "SshEditor.exe"))) { Fail "No SshEditor.exe in $src" }
    Copy-Item $src $layout -Recurse
} else {
    $buildArgs = @{ QtDir = $QtDir; QtTools = $QtTools; OpenSslDir = $OpenSslDir; BuildDir = "build-store"; OutDir = $OutDir; NoZip = $true }
    if ($NoBuild) { $buildArgs.NoBuild = $true }
    & (Join-Path $PSScriptRoot "build-windows.ps1") @buildArgs
    if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne $null) { Fail "build-windows.ps1 failed" }
    Move-Item (Join-Path $out "CoreCode") $layout
}
Copy-Item (Join-Path $root "packaging\msix\Assets") (Join-Path $layout "Assets") -Recurse

# ---- manifest
Step "AppxManifest.xml ($Version, $Arch)"
function Esc([string]$s) { return [System.Security.SecurityElement]::Escape($s) }
$resources = ($cfg.languages | ForEach-Object { "    <Resource Language=`"$_`" />" }) -join "`r`n"
$manifest = Get-Content (Join-Path $root "packaging\msix\AppxManifest.xml.in") -Raw -Encoding UTF8
$tokens = [ordered]@{
    "@IDENTITY_NAME@"          = (Esc $cfg.identityName)
    "@PUBLISHER_DISPLAY_NAME@" = (Esc $cfg.publisherDisplayName)
    "@PUBLISHER@"              = (Esc $cfg.publisher)
    "@DISPLAY_NAME@"           = (Esc $cfg.displayName)
    "@SHORT_NAME@"             = (Esc $cfg.shortName)
    "@DESCRIPTION@"            = (Esc $cfg.description)
    "@VERSION@"                = $Version
    "@ARCH@"                   = $Arch
    "@MIN_VERSION@"            = $cfg.minWindowsVersion
    "@MAX_VERSION_TESTED@"     = $cfg.maxVersionTested
    "@RESOURCES@"              = $resources
}
foreach ($t in $tokens.GetEnumerator()) { $manifest = $manifest.Replace($t.Key, [string]$t.Value) }
if ($manifest -match "@[A-Z_]+@") { Fail "Unfilled token in the manifest: $($Matches[0])" }
[System.IO.File]::WriteAllText((Join-Path $layout "AppxManifest.xml"), $manifest, (New-Object System.Text.UTF8Encoding($false)))

# ---- resources.pri
Step "resources.pri"
$priCfg = Join-Path $out "priconfig.xml"
Invoke-Logged "makepri createconfig" { & $makepri createconfig /cf $priCfg /dq ($cfg.languages[0]) /pv 10.0.0 /o }
Invoke-Logged "makepri new" { & $makepri new /pr $layout /cf $priCfg /mn (Join-Path $layout "AppxManifest.xml") /of (Join-Path $layout "resources.pri") /o }

# ---- MSIX
Step "MSIX"
$name = "CoreCode_$($Version)_$Arch"
$msix = Join-Path $out "$name.msix"
Invoke-Logged "makeappx pack" { & $makeappx pack /d $layout /p $msix /o }
$upload = Join-Path $out "$name.msixupload"
$zip = Join-Path $out "$name.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path $msix -DestinationPath $zip -Force
Move-Item $zip $upload -Force

# ---- local test signing
if ($Sign -or $Install) {
    Step "Signing with a test certificate ($($cfg.publisher))"
    $cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $cfg.publisher -and $_.HasPrivateKey -and $_.NotAfter -gt (Get-Date) } | Select-Object -First 1
    if (-not $cert) {
        $cert = New-SelfSignedCertificate -Type Custom -Subject $cfg.publisher -KeyUsage DigitalSignature `
            -FriendlyName "Core Code test signing" -CertStoreLocation "Cert:\CurrentUser\My" `
            -TextExtension @("2.5.29.37={text}1.3.6.1.5.5.7.3.3", "2.5.29.19={text}")
        Write-Host "Created certificate $($cert.Thumbprint)"
    }
    $trusted = Get-ChildItem Cert:\LocalMachine\TrustedPeople -ErrorAction SilentlyContinue | Where-Object { $_.Thumbprint -eq $cert.Thumbprint }
    if (-not $trusted) {
        $cer = Join-Path $out "CoreCode-test.cer"
        Export-Certificate -Cert $cert -FilePath $cer | Out-Null
        Write-Host "Trusting the test certificate (administrator prompt)..."
        Start-Process powershell -Verb RunAs -Wait -ArgumentList "-NoProfile -Command Import-Certificate -FilePath '$cer' -CertStoreLocation Cert:\LocalMachine\TrustedPeople"
    }
    & $signtool sign /fd SHA256 /sha1 $cert.Thumbprint $msix
    if ($LASTEXITCODE -ne 0) { Fail "signtool failed" }
}

if ($Install) {
    Step "Installing"
    Add-AppxPackage -Path $msix -ForceUpdateFromAnyVersion -ForceApplicationShutdown
    Write-Host "Installed. Start: Start menu > $($cfg.displayName), or 'corecode' in a terminal."
}

if ($Wack) {
    Step "Windows App Certification Kit"
    $appcert = "${env:ProgramFiles(x86)}\Windows Kits\10\App Certification Kit\appcert.exe"
    if (-not (Test-Path $appcert)) { Fail "appcert.exe not found (Windows SDK > App Certification Kit)" }
    $report = Join-Path $out "wack-report.xml"
    Start-Process $appcert -Verb RunAs -Wait -ArgumentList "test -appxpackagepath `"$msix`" -reportoutputpath `"$report`""
    Write-Host "Report: $report"
}

Step "Done"
Write-Host "Package:            $msix"
Write-Host "For Partner Center: $upload"
