# Voxel MC Launcher 2 · 项目结构与模块说明

> 更新于 2026-12-26，对应 `main` @ `673b136` 之后的桌面版补全（H-1a 真模糊、Linux GTK3、macOS Cocoa 宿主）。构建产物目录 `build/` 不入库。

## 1. 形态与入口

| 形态 | 入口 | 界面技术 | 平台 |
| --- | --- | --- | --- |
| **Windows 原生桌面版** | `main_native.cpp` + `app/native/*` + `resources.rc` | Win32 无边框窗口 + Direct2D / DirectWrite / WIC 自绘 | Windows x64/x86 |
| **Linux 桌面版（GTK3）** | `legacy/webview/app/linux/main_linux.cpp` + 共享内嵌前端 | GTK3 + WebKit2GTK 4.1/4.0；`gtk_main` 主循环 | Linux（Debian 12 x64 已实构建/启动验证） |
| **macOS 桌面版（Cocoa）** | `legacy/webview/app/macos/main_macos.mm` + 共享内嵌前端 | Cocoa/AppKit + 系统 WKWebView（ARC Objective-C++） | macOS 11+（源码已写好，尚未实机编译验证） |
| **命令行版** | `cli/main.cpp` | 自写终端 UI / 纯参数模式 | Windows、Linux、macOS、Termux |
| **核心自检** | `tools/selftest.cpp` | 无界面 | 跨平台 |
| 旧 Windows WebView GUI（存档） | `legacy/webview/main.cpp`、`app/webview.*`、`app/bridge_win.*` | WebView2 + 旧 HTML/CSS/JS | 仅存档，不参与任何当前构建 |

所有形态共用 `voxel-core`（`core/`、`net/`、`launch/`、`platform/`）。原生界面和 CLI 不各自实现下载/安装/登录，只调用核心函数或命令表。

## 2. 目录总览

```text
Voxel-MC-Launcher2/
├── main_native.cpp                 原生 GUI 入口：WinMain、单实例互斥、崩溃 dump、UiProc 窗口消息、--debug
├── resources.rc                    图标/内嵌 PNG（ID 101..125）
├── CMakeLists.txt                  voxel-core / voxel-selftest / voxel-cli / voxel-launcher-native /
│                                   voxel-launcher（Linux GTK3）/ voxel-launcher-macos（.app）
├── build-native.cmd                Windows Direct2D 桌面版构建脚本
├── build-linux-gtk.sh              Linux GTK3 + WebKit2GTK 桌面版构建脚本
├── build-macos.sh                  macOS Cocoa + WKWebView .app 构建脚本
├── build-cli.cmd / build-cli.sh    CLI 构建脚本
├── build-selftest.cmd              自检构建脚本
├── build.cmd                       兼容入口 → build-native.cmd
│
├── app/                            桌面宿主与进程内命令层
│   ├── commands.{h,cpp}            平台无关命令表（同步 Register / 异步 RegisterAsync）
│   ├── bridge.{h,cpp}              Bridge 消息分发、Reply 信封、Event emit；异步 worker 上限 32
│   ├── window.{h,cpp}              无边框窗口基类；WM_GETMINMAXINFO/WM_NCCALCSIZE 等
│   └── native/                     ★ Windows 原生界面
│       ├── nui.{h,cpp}             Gfx：D2D 绘制、图像/图标解码、文字排版与字体缩放、UI 缩放变换、玻璃主题；
│       │                           Ui：立即模式控件（按钮/输入/下拉/Slider/Tab/Scroll/Skeleton…）
│       ├── glass_blur.h             H-1a 真模糊 CPU 核心：float 精度三次盒式滤波逼近高斯，供 nui.cpp 与回归测试共用
│       ├── shell.h / shell.cpp     Shell 状态与数据：版本、加载器、本地内容、账户、皮肤、设置、任务、日志；
│       │                           Refresh*（带请求去重/过期丢弃）、Launch/Install/Login 等动作、OnEvent/OnGameEvent
│       ├── shell_ui.cpp            主绘制 Paint、输入/DPI、首页、标题栏/侧栏、下载列表/已安装列表、VersionPanel、DrawScenery
│       ├── shell_ui2.cpp           内容/整合包/设置/日志/账户页、DrawModPicker/DrawLoaderVersionPicker/DrawIconPicker、
│       │                           DrawScenery 像素场景、DrawPlainBackground、ApplyGlassTheme
│       ├── api.h                   原生 Api::Call：字符串 id、pending 回调映射
│       ├── local_transport.h       进程内 Transport：Bridge → UI 线程任务队列 / WM_APP 唤醒
│       └── json_util.h             安全 Json 取值、DebugLog（%TEMP%\voxel-native.log）
│
├── core/                           业务核心（无界面）
│   ├── config.cpp / dirs.cpp       默认配置、加载/迁移/保存、目录解析（便携优先）
│   ├── versions.cpp                官方清单 + 本地实例列表、InferLoader/InferLoaderVersion/InferBaseVersion
│   ├── manifest.cpp / auth.cpp     Mojang 清单/资源；离线、微软 OAuth、外置 Yggdrasil 登录
│   ├── installer.cpp               版本解析/依赖合并、下载安装、FlattenInstance、EnsureInstance、校验修补
│   ├── loader.cpp                  Fabric/Quilt/Forge/NeoForge/LiteLoader 元数据、版本列表、安装；LoaderGetText 缓存+并行预取
│   ├── mods.cpp                    Modrinth 搜索/版本(含 dependencies 字段)/安装(递归必需前置)/Modrinth 整合包/本地文件管理
│   ├── modpack.cpp                 整合包导入、实例创建
│   ├── skin.cpp / oauth.cpp        皮肤/头像与设备码流程
│   ├── vmeta.cpp                   每版本 meta（displayName/icon/isolation，sha1 文件名）
│   ├── crypto*.cpp / fs.h / util.h / proc.* / platform/utf.h
│
├── net/                            http.{h,cpp}（WinHTTP / libcurl、连接池、分段下载、Text 缓存调用）+ mirror.h（镜像路由）
├── launch/                         launch.{h,cpp}：清单解析/参数构建、Java 探测与选择、子进程捕获、日志、会话/取消
├── platform/                       os.h、process_*.cpp、crypto_openssl.cpp、host.h、utf.h
├── cli/                            main.cpp / ui.* / term.* / i18n.h：TUI、参数解析、多语言
├── assets/                         icon.png/ico、logo.svg、skin-steve/alex.png、14 个 vi-*.png 方块图标、5 个加载器图标
├── tools/
│   ├── selftest.cpp                核心自测
│   ├── download_race_test.cpp      下载并发回归测试（本地回环 HTTP；CMake: voxel-download-race-test）
│   ├── glass_blur_test.cpp         真模糊 CPU 核心回归（对称/能量/强度单调/耗时；CMake: voxel-glass-blur-test）
│   ├── glass_gfx_test.cpp          Gfx 真模糊全链路离线回归（离屏→模糊→上传→填充→读回像素；CMake: voxel-glass-gfx-test）
│   └── promo/                      宣传片录制/生成脚本（成片与临时目录忽略）
├── legacy/webview/                共享 Web 前端 + Linux/macOS 桌面宿主（Windows WebView2 部分仅存档）
│   ├── src/                       旧版 HTML/CSS/JS 前端（嵌入两个桌面宿主）
│   ├── app/linux/                 ★ GTK3 宿主：main/window/webview/bridge/dialogs/assets_linux
│   ├── app/macos/                 ★ Cocoa 宿主：main_macos.mm、Info.plist.in
│   ├── app/assets.{h,cpp}         内嵌资源查表接口；third_party/webview2/ 旧 SDK
│   └── tools/gen_assets.cmake     生成 assets_data.cpp（app/linux/assets_data.h 定义）
├── docs/PROJECT_STRUCTURE.md       本文件
├── README.md                       面向使用者/贡献者的总览
└── third_party/nlohmann/json.hpp   单头 JSON 库
```

## 3. 原生界面调用链

```text
Win32 消息 → main_native.cpp UiProc（尺寸/DPI/鼠标/键盘/IME/绘制/定时器）
   → Shell::Mouse/Key/Characters/Ime/Tick
   → Shell::Paint:
        gfx_.Begin → ApplyGlassTheme() → DrawScenery()/DrawPlainBackground()
        → DrawTitlebar + DrawSidebar + 当前 Page（首页/下载/内容/设置/日志/账户）
        → 图标/版本/Mod 选择弹层 → DrawTasks → DrawToasts → gfx_.End
   → 控件点击：Shell::Xxx 动作 → api_->Call("cmd", args, callback)
        → LocalTransport → Bridge::Dispatch
            ├ 同步命令：直接执行 → SendJson(reply) → Api::OnMessage → 回调
            └ 异步命令：工作线程 handler → Reply::Ok/Fail → Post 回 UI → SendJson
   → 事件：Bridge::Emit("game:event") → LocalTransport PostToUi → Shell::OnEvent/OnGameEvent → 更新状态 → Invalidate
```

### 线程与性能约定

- 网络/安装等耗时操作在 Bridge worker；UI 仅在 Paint/回调更新数据。
- `RefreshVersions/RefreshLoaders/RefreshInstalled/RefreshModpacks` 有在途去重与序号防旧响应覆盖；界面高频点击不累积后台任务。
- `LoaderGetText` 按 URL+代理缓存 10 分钟；首次 `ListLoaders` 并行预取 5 个加载器端点。
- `Shell::Paint` 每帧同步字体比例（fontScale）、UI 缩放（uiScale，D2D 整体变换，不改窗口大小）与玻璃主题参数；动画时 UI 定时器 33ms，空闲 1s；失焦/系统减少动画/静态壁纸时停帧。
- 真模糊（H-1a）只在「`glassBlur`>0 + 方框透明度<100% + 非性能模式 + 前台且未最小化」时计算：`Gfx::BeginGlassCapture` 临时把 `DrawScenery` 重定向到 WIC 软件离屏目标（至少 1/6 取样，上限约 480×320），`Gfx::EndGlassCapture` 在 CPU 上做三次盒式高斯近似并上传 D2D 底图；随后主目标照常画清晰背景，`Gfx::Fill` 遇到与 `theme_.panel` 同 RGB 的染色时先画对应区域的模糊底图再叠染色。任何环节失败只回退并写日志一次。F12 的 `GLASS` 行与 `--debug` 日志给出真实耗时。

### 关键状态（app/native/shell.h）

- 数据：`versions_`、`loaders_`、`content_`、`search_`、`packs_`、`sessions_`、`tasks_`、`logs_`、`settings_`、`account_`、`appInfo_`。
- 下载/安装：`selectedLoader_`/`selectedLoaderVersion_`、`modVersions_`/`modSelectedVersion_`、`loaderInstallPendingId_`。
- 外观：配置键见 README；`ApplyGlassTheme` 在默认参数时不改原主题，用户调参后覆盖 panel/side/chrome 等 alpha/色值，并记录 `glassBlurPx_` / `glassTranslucent_` 供真模糊判定；`glassBackdropUsed_`/`glassBlurMs_`/`glassFallbackLogged_` 供 F12 与诊断日志。

## 4. 主要命令（app/commands.cpp）

- 引导配置：`app_bootstrap/settings_save/game_state/app_info/dialog_*`
- 版本：`versions_list/versions_install/versions_delete/versions_rename/versions_set_icon/versions_set_isolation/versions_open_folder`
- 加载器：`loaders_list/loader_versions/loader_install`（同一实例并发安装互斥）
- 游戏：`game_launch/game_verify/game_cancel/...`
- 模组内容：`mods_search/mods_versions/mods_install/mods_local_list/mods_remove/mods_set_enabled/mods_open_folder`
- 整合包：`modpack_list/modpack_import/modpack_select/...`
- 账户/皮肤：`auth_offline/auth_microsoft/auth_yggdrasil/auth_logout/skin_get/skin_face/...`

## 5. 跨平台现状

- `voxel-core` 在 Windows 用 WinHTTP/bcrypt/Win32 进程，在 Linux/macOS/Termux 用 libcurl/OpenSSL/POSIX；CLI 已有 Linux/macOS/Windows CI（`.github/workflows/cli.yml`）。
- **Windows UI** 仍完全依赖 Win32/Direct2D/DirectWrite/WIC；Linux GTK3 与 macOS Cocoa 是另外两套宿主，不是把 Direct2D 代码移植过去，而是共用 `app/bridge.cpp`、`app/commands.cpp` 与内嵌 Web 前端。
- **Linux GTK3 宿主**（已修到可用）：`main_linux.cpp` 用 `gtk_init + gtk_main` 避免 GtkApplication 在无会话桌面环境卡在 D-Bus 注册；`window_gtk*` 无边框窗口/最小尺寸/移动拖拽；`webview_webkit*` 注册 `voxel://` 安全协议与内嵌资源、外链用默认浏览器；`bridge_gtk*` 修正 WebKitGTK 2.50 的 `WebKitJavascriptResult*` ABI 与 `jsc_value_to_json` 对象序列化，先连信号再注册处理器；`dialogs_gtk.cpp` 走 `voxel::detail::SetFilePickerHook`。`VOXEL_GTK_TRACE=1` 可看启动/桥摘要。
- **macOS Cocoa 宿主**：`main_macos.mm` 一个 ARC Objective-C++ 文件包含 `VoxelSchemeHandler`（`WKURLSchemeHandler` 返回内嵌资源）、`MacTransport`（`WKScriptMessageHandler` 收 NSDictionary/NSString → JSON；`dispatch_async` 主队列 `evaluateJavaScript` 发 `window.__voxelReceive`）、`MacHost : voxel::app::Host`（缩放/最小化/缩放窗口/全屏/拖拽/NSWorkspace）、`NSOpenPanel` 文件选择钩子、`VoxelAppDelegate` 生命周期/菜单/导航外链；CMake `MACOSX_BUNDLE` + `Info.plist.in`。`platform/os.h` 用 `_NSGetExecutablePath` 实现 Apple 的 `ExePath`；`core/config.cpp`、`core/versions.cpp` 对 `.app/Contents/MacOS` 特判，数据写 `~/Library/Application Support/VoxelLauncher`。
- **未验证边界**：macOS 宿主还没有经过 clang 实编译与运行；Linux 只验证到 Xvfb 启动、WebKit 进程、桥命令往返和截图，未测物理桌面/GPU 性能。新原生外观（像素壁纸、液态玻璃、H-1a）未同步到旧 `src/` 前端。

## 6. 构建与验证要点

- Windows 原生：`build-native.cmd [x64|x86|debug]`；源码清单在脚本中显式列出，新增 .cpp 需同步加入脚本和 CMake。
- Linux GTK3：`./build-linux-gtk.sh`（等价 `cmake -B build/linux-gtk -DVOXEL_GUI=ON && cmake --build build/linux-gtk --target voxel-launcher`）；依赖 `libgtk-3-dev libwebkit2gtk-4.1-dev`（或 4.0）及 libcurl/OpenSSL 开发包。无头验证可 `xvfb-run -a ./build/linux-gtk/voxel-launcher`，配合 `VOXEL_GTK_TRACE=1` 与 `import -window root shot.png` 抓图。
- macOS：`./build-macos.sh`（目标 `voxel-launcher-macos`，产物 `voxel-launcher-macos.app`）；依赖 Xcode CLT、CMake、Homebrew curl/OpenSSL。CMake 在 APPLE 上启用 OBJCXX，.mm 使用 `-fobjc-arc`。
- 自检：`build-selftest.cmd` / `voxel-selftest`。
- CLI：`build-cli.cmd` 或 `bash build-cli.sh`；也可 `cmake -DVOXEL_GUI=OFF`。
- 修改资源需同步 `resources.rc`（Windows 原生嵌入 PNG/ICO 的资源 ID）；Web 前端资源由 `legacy/webview/tools/gen_assets.cmake` 自动 glob。

## 7. 已知技术债 / 后续方向

1. macOS Cocoa 宿主需要 Mac 真机首次编译/运行验证、修 SDK 签名差异并配置 Developer ID 签名/公证；GTK3 仅支持 Linux，未用于 macOS 成品。
2. Linux/macOS 目前是旧 Web 前端外观，未同步像素壁纸、液态玻璃、H-1a 真模糊；若要求三端一致需要进一步前端/渲染统一。Linux 打包（deb/AppImage）、输入法/GPU 物理桌面与多显示缩放测试仍待补。
3. 液态玻璃 H-1a 真模糊已完成（Windows 原生）；H-1b 折射（强度/样式/范围）及 Windows 其他审计项仍待做。
4. LiteLoader 上游下载源不稳定；旧版本 jar 在镜像可能缺失。
5. Release 发布流水线尚未覆盖 Linux/macOS 桌面版自动打包，Windows WebView2 旧宿主与宣传片脚本仅作资料归档。
