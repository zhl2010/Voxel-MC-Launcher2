# legacy/webview — 旧 WebView GUI（仅存档）

本目录是 Voxel Launcher 2 早期的 WebView GUI，仅作迁移参考保留，**不属于当前 Windows 构建目标**，也不再保证可编译或与新核心功能同步。

| 路径 | 说明 |
| --- | --- |
| `main.cpp` | 旧 Windows WebView2 入口 |
| `app/webview.*`、`app/bridge_win.*`、`app/assets.*` | 旧 Windows WebView2 宿主、传输与内嵌资源 |
| `app/linux/` | 旧 Linux GTK + WebKit2GTK 宿主（CMake 中保留可选构建分支） |
| `src/` | 旧版的 HTML/CSS/JS 界面（原生版不含这些文件） |
| `third_party/webview2/` | 旧 Windows WebView2 SDK 头文件与静态库 |
| `tools/gen_assets.cmake` | 将 `src/` 内嵌到旧 Linux 宿主时使用的脚本 |

当前 Windows 桌面版完全位于仓库根目录的 `main_native.cpp`、`app/native/`，通过 `build-native.cmd` 构建。若需重新启用 Windows WebView 目标，可参考本目录结构和 git 历史中的旧版 CMake 配置。
