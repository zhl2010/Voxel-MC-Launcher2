@echo off
setlocal enabledelayedexpansion

rem Native UI build (Direct2D, no WebView2).
rem Usage: build-native.cmd [x64|x86|arm64] [debug]
rem   debug: /Od /Zi /RTC1, no LTCG; exe keeps its name, pdb lands next to it
rem   (start with --debug for the DEBUG badge / F12 overlay / console log mirror).
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"
set "APP_VERSION=2.6.1"
set "OUTPUT_NAME=voxel-%APP_VERSION%-windows-%ARCH%"
set "CONFIG=release"
if /i "%~2"=="debug" set "CONFIG=debug"
if /i "%ARCH%"=="debug" (
  set "ARCH=x64"
  set "CONFIG=debug"
)
if /i not "%ARCH%"=="x64" if /i not "%ARCH%"=="x86" if /i not "%ARCH%"=="arm64" (
  echo [build] unknown arch: %ARCH% ^(only x64 / x86 / arm64^)
  exit /b 1
)

set "OUTPUT_NAME=voxel-%APP_VERSION%-windows-%ARCH%"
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
set "OUT=%ROOT%build\native-%ARCH%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"

echo [build] architecture: %ARCH%  config: %CONFIG%  ^(native UI^)
if /i "%CONFIG%"=="debug" (
  set "CLOPT=/Od /Zi /RTC1 /MDd /D_DEBUG"
  set "LINKOPT=/DEBUG /INCREMENTAL:NO"
) else (
  set "CLOPT=/O2 /GL /Gw /MD"
  set "LINKOPT=/LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO"
)

echo [build] compiling resources...
rem 资源编译器按宿主选择：x64 宿主交叉编译 arm64 时不能运行 ARM64 版 rc.exe
set "RC_ARCH=%ARCH%"
if /i "%ARCH%"=="arm64" if /i not "%PROCESSOR_ARCHITECTURE%"=="ARM64" set "RC_ARCH=x64"
"%WINSDK%\bin\%SDKVER%\%RC_ARCH%\rc.exe" /nologo /fo "%OUT%\obj\resources.res" "%ROOT%resources.rc"
if errorlevel 1 (
  echo [build] FAILED: resource compile
  exit /b 1
)

echo [build] compiling native host...
cl /nologo /std:c++20 /utf-8 /EHsc %CLOPT% /W3 /DUNICODE /D_UNICODE /DNOMINMAX /D_WIN32_WINNT=0x0A00 ^
   /I"%ROOT%." ^
   /I"%ROOT%app" ^
   /I"%ROOT%core" ^
   /I"%ROOT%net" ^
   /I"%ROOT%launch" ^
   /I"%ROOT%third_party" ^
   "%ROOT%main_native.cpp" ^
   "%ROOT%app\window.cpp" ^
   "%ROOT%app\bridge.cpp" ^
   "%ROOT%app\commands.cpp" ^
   "%ROOT%app\native\nui.cpp" ^
   "%ROOT%app\native\shell.cpp" ^
   "%ROOT%app\native\shell_ui.cpp" ^
   "%ROOT%app\native\shell_ui2.cpp" ^
   "%ROOT%core\config.cpp" ^
   "%ROOT%core\versions.cpp" ^
   "%ROOT%core\crypto.cpp" ^
   "%ROOT%core\crypto_win.cpp" ^
   "%ROOT%core\manifest.cpp" ^
   "%ROOT%core\auth.cpp" ^
   "%ROOT%core\dirs.cpp" ^
   "%ROOT%core\proc.cpp" ^
   "%ROOT%core\installer.cpp" ^
   "%ROOT%core\loader.cpp" ^
   "%ROOT%core\mods.cpp" ^
   "%ROOT%core\curseforge.cpp" ^
   "%ROOT%core\modpack.cpp" ^
   "%ROOT%core\vmeta.cpp" ^
   "%ROOT%core\oauth.cpp" ^
   "%ROOT%core\skin.cpp" ^
   "%ROOT%platform\process_win.cpp" ^
   "%ROOT%net\http.cpp" ^
   "%ROOT%launch\launch.cpp" ^
   "%OUT%\obj\resources.res" ^
   /Fo"%OUT%\obj\\" ^
   /Fe"%OUT%\%OUTPUT_NAME%.exe" ^
   /link /SUBSYSTEM:WINDOWS %LINKOPT% ^
   d2d1.lib dwrite.lib windowscodecs.lib imm32.lib user32.lib gdi32.lib ole32.lib oleaut32.lib ^
   shell32.lib shlwapi.lib advapi32.lib dwmapi.lib winhttp.lib bcrypt.lib dbghelp.lib ws2_32.lib

if errorlevel 1 (
  echo [build] FAILED
  exit /b 1
)
echo [build] OK: %OUT%\%OUTPUT_NAME%.exe

set "DIST=%LOCALAPPDATA%\VoxelLauncher"
if /i not "%ARCH%"=="x64" set "DIST=%LOCALAPPDATA%\VoxelLauncher-%ARCH%"
if not exist "%DIST%" mkdir "%DIST%"
copy /Y "%OUT%\%OUTPUT_NAME%.exe" "%DIST%\%OUTPUT_NAME%.exe" >nul
if errorlevel 1 (
  echo [build] WARN: dist copy failed
) else (
  echo [build] RUN:  %DIST%\%OUTPUT_NAME%.exe
)