@echo off
setlocal

rem Usage: build-cli.cmd [x64^|x86^|arm64]   (default x64)
rem Output: build\<arch>\voxel-cli-<version>-windows-<arch>.exe  (+ copy to %LOCALAPPDATA%\VoxelLauncher*)
rem Note: keep this file ASCII-only so cmd.exe does not misparse it on UTF-8/GBK consoles.
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"
if /i not "%ARCH%"=="x64" if /i not "%ARCH%"=="x86" if /i not "%ARCH%"=="arm64" (
  echo [cli] unknown arch: %ARCH%  ^(x64 / x86 / arm64 only^)
  exit /b 1
)

set "APP_VERSION=2.6.1"
set "OUTPUT_NAME=voxel-cli-%APP_VERSION%-windows-%ARCH%"
set "MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207"
set "WINSDK=C:\Program Files (x86)\Windows Kits\10"
set "SDKVER=10.0.22621.0"

if /i "%ARCH%"=="x64" (
  set "HOSTBIN=x64"
) else (
  set "HOSTBIN=x86"
)
if /i "%ARCH%"=="arm64" set "HOSTBIN=arm64"
set "PATH=%MSVC%\bin\HostX64\%HOSTBIN%;%PATH%"
set "LIB=%MSVC%\lib\%ARCH%;%WINSDK%\Lib\%SDKVER%\ucrt\%ARCH%;%WINSDK%\Lib\%SDKVER%\um\%ARCH%"
set "INCLUDE=%MSVC%\include;%WINSDK%\Include\%SDKVER%\ucrt;%WINSDK%\Include\%SDKVER%\um;%WINSDK%\Include\%SDKVER%\shared;%WINSDK%\Include\%SDKVER%\winrt"

set "ROOT=%~dp0"
set "OUT=%ROOT%build\%ARCH%"
if not exist "%OUT%\obj-cli" mkdir "%OUT%\obj-cli"

echo [cli] architecture: %ARCH%
echo [cli] compiling command line launcher...
cl /nologo /std:c++20 /utf-8 /EHsc /O2 /W3 /MD /DUNICODE /D_UNICODE /DNOMINMAX ^
   /I"%ROOT%." /I"%ROOT%core" /I"%ROOT%net" /I"%ROOT%launch" /I"%ROOT%cli" /I"%ROOT%third_party" ^
   "%ROOT%cli\main.cpp" "%ROOT%cli\ui.cpp" "%ROOT%cli\term.cpp" ^
   "%ROOT%core\config.cpp" "%ROOT%core\versions.cpp" "%ROOT%core\crypto.cpp" ^
   "%ROOT%core\crypto_win.cpp" "%ROOT%core\manifest.cpp" "%ROOT%core\auth.cpp" ^
   "%ROOT%core\dirs.cpp" "%ROOT%core\proc.cpp" "%ROOT%core\installer.cpp" ^
   "%ROOT%core\loader.cpp" "%ROOT%core\vmeta.cpp" "%ROOT%core\skin.cpp" ^
   "%ROOT%core\oauth.cpp" "%ROOT%core\mods.cpp" "%ROOT%core\curseforge.cpp" "%ROOT%core\modpack.cpp" ^
   "%ROOT%platform\process_win.cpp" "%ROOT%net\http.cpp" ^
   "%ROOT%launch\launch.cpp" ^
   /Fo"%OUT%\obj-cli\\" /Fe"%OUT%\%OUTPUT_NAME%.exe" ^
   /link /SUBSYSTEM:CONSOLE ^
   user32.lib gdi32.lib ole32.lib oleaut32.lib shell32.lib shlwapi.lib advapi32.lib winhttp.lib bcrypt.lib crypt32.lib

if errorlevel 1 (
  echo [cli] FAILED
  exit /b 1
)
echo [cli] OK: %OUT%\%OUTPUT_NAME%.exe

rem Copy to a normal directory: the repo folder is tagged Low Mandatory Level,
rem and binaries built there inherit the tag, which breaks writes to user dirs.
set "DIST=%LOCALAPPDATA%\VoxelLauncher"
if /i not "%ARCH%"=="x64" set "DIST=%LOCALAPPDATA%\VoxelLauncher-%ARCH%"
if not exist "%DIST%" mkdir "%DIST%"
copy /Y "%OUT%\%OUTPUT_NAME%.exe" "%DIST%\%OUTPUT_NAME%.exe" >nul
if errorlevel 1 (
  echo [cli] WARN: copy to DIST failed
) else (
  echo [cli] RUN:  "%DIST%\%OUTPUT_NAME%.exe"
)
