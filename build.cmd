@echo off
setlocal enabledelayedexpansion

rem 用法: build.cmd [x64|x86]     默认 x64
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=x64"
if /i not "%ARCH%"=="x64" if /i not "%ARCH%"=="x86" (
  echo [build] 未知架构: %ARCH%  ^(只支持 x64 / x86^)
  exit /b 1
)

set "MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207"
set "WINSDK=C:\Program Files (x86)\Windows Kits\10"
set "SDKVER=10.0.22621.0"

rem HostX64\x86 是「64 位宿主编译 32 位目标」，比 HostX86 稳，也用不着 WoW64
if /i "%ARCH%"=="x64" (
  set "HOSTBIN=x64"
) else (
  set "HOSTBIN=x86"
)
set "PATH=%MSVC%\bin\HostX64\%HOSTBIN%;%PATH%"
set "LIB=%MSVC%\lib\%ARCH%;%WINSDK%\Lib\%SDKVER%\ucrt\%ARCH%;%WINSDK%\Lib\%SDKVER%\um\%ARCH%"
rem winrt must be in INCLUDE: WebView2.h depends on EventToken.h which only lives there
set "INCLUDE=%MSVC%\include;%WINSDK%\Include\%SDKVER%\ucrt;%WINSDK%\Include\%SDKVER%\um;%WINSDK%\Include\%SDKVER%\shared;%WINSDK%\Include\%SDKVER%\winrt"

set "ROOT=%~dp0"
set "OUT=%ROOT%build\%ARCH%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"

echo [build] architecture: %ARCH%
echo [build] embedding frontend resources...
"%WINSDK%\bin\%SDKVER%\%ARCH%\rc.exe" /nologo /fo "%OUT%\obj\resources.res" "%ROOT%resources.rc"
if errorlevel 1 (
  echo [build] FAILED: 资源编译失败
  exit /b 1
)

echo [build] compiling native host...
rem /GL + /LTCG：跨编译单元内联与死代码消除。这个项目把大量小工具函数放在头文件里
rem （fs.h / util.h / config.h），开了全程序优化后才能跨 TU 内联，实测体积与耗时都下降。
rem /Gw 把只读全局量单独分节，配合 /OPT:REF,ICF 能进一步压缩。
cl /nologo /std:c++20 /utf-8 /EHsc /O2 /GL /Gw /W3 /MD /DUNICODE /D_UNICODE /DNOMINMAX ^
   /I"%ROOT%." ^
   /I"%ROOT%app" ^
   /I"%ROOT%core" ^
   /I"%ROOT%net" ^
   /I"%ROOT%launch" ^
   /I"%ROOT%third_party" ^
   /I"%ROOT%third_party\webview2\include" ^
   "%ROOT%main.cpp" ^
   "%ROOT%app\window.cpp" ^
   "%ROOT%app\webview.cpp" ^
   "%ROOT%app\bridge.cpp" ^
   "%ROOT%app\bridge_win.cpp" ^
   "%ROOT%app\commands.cpp" ^
   "%ROOT%app\assets.cpp" ^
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
   "%ROOT%core\modpack.cpp" ^
   "%ROOT%core\vmeta.cpp" ^
   "%ROOT%core\oauth.cpp" ^
   "%ROOT%core\skin.cpp" ^
   "%ROOT%platform\process_win.cpp" ^
   "%ROOT%net\http.cpp" ^
   "%ROOT%launch\launch.cpp" ^
   "%OUT%\obj\resources.res" ^
   /Fo"%OUT%\obj\\" ^
   /Fe"%OUT%\voxel-launcher.exe" ^
   /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO ^
   /LIBPATH:"%ROOT%third_party\webview2\lib\%ARCH%" ^
   WebView2LoaderStatic.lib user32.lib gdi32.lib ole32.lib oleaut32.lib shell32.lib shlwapi.lib advapi32.lib dwmapi.lib winhttp.lib bcrypt.lib

if errorlevel 1 (
  echo [build] FAILED
  exit /b 1
)
echo [build] OK: %OUT%\voxel-launcher.exe

rem 交付副本：放到普通目录，避免工作区继承到的低完整性标签。
rem 这个项目目录被 DSH 沙箱标了 Low Mandatory Level，在此编出的 exe 会继承该标签；
rem 低完整性的 exe 以普通用户启动时，WebView2 的 msedge_elf.dll 会直接崩（0x80000003），
rem 只有管理员权限能绕过——这正是"必须用管理员启动"的真正原因。
rem 复制到 LABEL 正常的目录后，exe 不带低标签，普通双击即可运行。
rem
rem 两个架构用不同目录，避免互相覆盖。
set "DIST=%LOCALAPPDATA%\VoxelLauncher"
if /i not "%ARCH%"=="x64" set "DIST=%LOCALAPPDATA%\VoxelLauncher-%ARCH%"
if not exist "%DIST%" mkdir "%DIST%"
copy /Y "%OUT%\voxel-launcher.exe" "%DIST%\voxel-launcher.exe" >nul
if errorlevel 1 (
  echo [build] 警告: 交付副本复制失败
) else (
  echo [build] RUN:  %DIST%\voxel-launcher.exe   ^(可直接双击，无需管理员^)
  echo [build] 便携模式: 配置/账户存 %DIST%\VOXEL，游戏文件存 %DIST%\.minecraft
)
