@echo off
rem Quick build of Core Code on Windows.
rem
rem   build.bat                release build with MinGW (Qt Creator kit) into build\release
rem   build.bat run            build, then start the app
rem   build.bat debug          debug build into build\debug
rem   build.bat dist           portable folder dist\CoreCode + zip (scripts\build-windows.ps1)
rem   build.bat msvc [arch]    MSVC build, arch x64 (default) or arm64 (scripts\build-windows-msvc.ps1)
rem   build.bat store          Microsoft Store package .msix/.msixupload (scripts\build-store.ps1)
rem   build.bat clean          remove build\release, build\debug, dist and dist-store
rem
rem Paths (override with environment variables):
rem   QTDIR        Qt for MinGW         default C:\Qt\6.11.1\mingw_64
rem   QTTOOLS      Qt Tools folder      default C:\Qt\Tools
rem   OPENSSL_DIR  OpenSSL (MSYS2)      default C:\msys64\mingw64
rem   QTDIR_MSVC   Qt for MSVC (x64)    default C:\Qt\6.11.1\msvc2022_64
rem   QTDIR_ARM64  Qt for MSVC ARM64    default C:\Qt\6.11.1\msvc2022_arm64
setlocal
cd /d "%~dp0"
if "%QTDIR%"=="" set "QTDIR=C:\Qt\6.11.1\mingw_64"
if "%QTTOOLS%"=="" set "QTTOOLS=C:\Qt\Tools"
if "%OPENSSL_DIR%"=="" set "OPENSSL_DIR=C:\msys64\mingw64"
if "%QTDIR_MSVC%"=="" set "QTDIR_MSVC=C:\Qt\6.11.1\msvc2022_64"
if "%QTDIR_ARM64%"=="" set "QTDIR_ARM64=C:\Qt\6.11.1\msvc2022_arm64"
set "PS=powershell -NoProfile -ExecutionPolicy Bypass -File"

set "MODE=%~1"
if "%MODE%"=="" set "MODE=release"

if /i "%MODE%"=="dist"  (%PS% scripts\build-windows.ps1 -QtDir "%QTDIR%" -QtTools "%QTTOOLS%" -OpenSslDir "%OPENSSL_DIR%" & exit /b)
if /i "%MODE%"=="store" (%PS% scripts\build-store.ps1 -QtDir "%QTDIR%" -QtTools "%QTTOOLS%" -OpenSslDir "%OPENSSL_DIR%" & exit /b)
if /i "%MODE%"=="msvc"  goto msvc
if /i "%MODE%"=="clean" goto clean
if /i "%MODE%"=="release" (set "TYPE=Release" & set "DIR=build\release" & goto build)
if /i "%MODE%"=="run"     (set "TYPE=Release" & set "DIR=build\release" & goto build)
if /i "%MODE%"=="debug"   (set "TYPE=Debug" & set "DIR=build\debug" & goto build)
echo Unknown mode "%MODE%". Run build.bat with: release, run, debug, dist, msvc [x64^|arm64], store, clean
exit /b 1

:build
rem MinGW, CMake and Ninja from the Qt Online Installer
for /d %%d in ("%QTTOOLS%\mingw*_64") do set "MINGW=%%d"
set "PATH=%QTDIR%\bin;%MINGW%\bin;%QTTOOLS%\CMake_64\bin;%QTTOOLS%\Ninja;%PATH%"
where cmake >nul 2>nul || (echo cmake not found: install CMake from the Qt Maintenance Tool or set QTTOOLS & exit /b 1)
set "GEN=MinGW Makefiles"
where ninja >nul 2>nul && set "GEN=Ninja"
echo ==^> Configure (%TYPE%, %GEN%)
cmake -S . -B "%DIR%" -G "%GEN%" -DCMAKE_BUILD_TYPE=%TYPE% "-DCMAKE_PREFIX_PATH=%QTDIR%" "-DOPENSSL_ROOT_DIR=%OPENSSL_DIR%" %CMAKE_ARGS% || exit /b 1
echo ==^> Build
cmake --build "%DIR%" --parallel || exit /b 1
echo ==^> Done: %DIR%\SshEditor.exe
rem Qt DLLs come from %QTDIR%\bin in PATH (set above); libssh2/OpenSSL are copied next to the exe by CMake
if /i "%MODE%"=="run" start "" "%DIR%\SshEditor.exe"
exit /b 0

:msvc
set "ARCH=%~2"
if "%ARCH%"=="" set "ARCH=x64"
if /i "%ARCH%"=="arm64" (
    %PS% scripts\build-windows-msvc.ps1 -Arch arm64 -QtDir "%QTDIR_ARM64%" -QtHostDir "%QTDIR_MSVC%"
) else (
    %PS% scripts\build-windows-msvc.ps1 -Arch x64 -QtDir "%QTDIR_MSVC%"
)
exit /b %ERRORLEVEL%

:clean
for %%d in (build\release build\debug dist dist-store) do if exist "%%d" rmdir /s /q "%%d"
echo Cleaned.
exit /b 0
