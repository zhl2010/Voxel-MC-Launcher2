@echo off
setlocal
rem WebView2 GUI target has been removed from this repository.
rem Legacy WebView sources are archived under legacy\webview\ for reference only.
rem build.cmd is kept as a compatibility wrapper that builds the native Direct2D launcher.
echo [build] WebView2 GUI target is no longer built. Building native launcher instead...
call "%~dp0build-native.cmd" %*
exit /b %errorlevel%
