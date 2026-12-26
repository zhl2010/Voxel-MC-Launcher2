# Voxel MC Launcher 2

C++20 编写的 Minecraft Java 版启动器：Windows 上使用自绘 **Direct2D / DirectWrite 原生界面**，并内置跨平台命令行版。核心、下载、登录、启动逻辑由桌面版与 CLI 共用。

> 当前主线：**Windows 原生桌面版 + 全平台 CLI**。旧 WebView GUI 已停止 Windows 构建，源码归档在 [legacy/webview/](legacy/webview/README.md)。

## 目录

- [下载与发布](#下载与发布)
- [功能概览](#功能概览)
- [从源码构建](#从源码构建)
- [项目结构](#项目结构)
- [数据目录与配置](#数据目录与配置)
- [已知限制](#已知限制)

## 下载与发布

- GitHub Releases：<https://github.com/zhl2010/Voxel-MC-Launcher2/releases>
- 线上介绍页：`http://192.168.31.185/voxel.html`（由服务器维护，不在本仓库内）

Releases 中已有跨平台 CLI（Windows x64/x86、Linux x64/x86/arm64、macOS arm64）。

Windows 最新原生桌面版请使用 `build-native.cmd` 从本仓库源码构建；构建产物同时复制到 `%LOCALAPPDATA%\VoxelLauncher\voxel-launcher-native.exe`。

## 功能概览

### 桌面端（Windows 原生界面）

- **首页**：启动面板、当前账户/版本、运行环境与最新正式版列表。
- **下载页**：统一标签「下载 / 已安装 / 模组 / 资源包 / 光影包 / 整合包」；原版版本浏览、刷新清单、已安装实例管理。
- **加载器**：Fabric、Forge、NeoForge、Quilt、LiteLoader；可选具体加载器版本，默认最新；元数据并行预取并内存缓存；已安装列表显示加载器实际版本。
- **内容管理**：本地模组/资源包/光影启用、禁用、删除；安装 Modrinth 内容前可选版本并查看依赖，必需前置自动安装前二次确认；不输入关键词时自动显示下载量最高项目；资源包无加载器筛选，光影包支持原版可用 / Iris / OptiFine。
- **版本设置**：自定义显示名、版本图标选择（18 个内置图标，加载器有专属默认图标）、已安装实例的版本隔离、重命名、图标、打开目录、重建实例、校验修补、删除等。
- **外观**：
  - 壁纸模式按浅色/深色分别保存：关闭 / 静态 / 动态；默认关闭以保持原版观感；
  - 场景：清晨、黄昏、夜晚、雨天；动态效果包括云、分带落日、星点、萤火虫、霓虹雨；速度 50%～200%；
  - 关闭壁纸后可使用三色标渐变背景、预设配色、十六进制颜色与 HSV 调节；
  - 方框（卡片/侧栏/标题栏/弹层）半透明、染色、真实背景模糊、边缘高光、性能模式等可调；默认不透明、无额外效果；
  - **玻璃模糊（H-1a，真模糊）**：强度 0～40px，默认 0 关闭；只模糊方框背后的背景，文字、图标、按钮始终清晰。强度与方框透明度独立，需同时把「方框透明度」调到 100% 以下才能透出模糊背景（建议 45%～70%）。仅当前台窗口、模糊 >0、方框可透背景且未开性能模式时计算；最小化、失焦或性能模式自动跳过并回退为原有半透明乳白玻璃。实现为低分辨率离屏渲染 + CPU 三次盒式高斯近似 + 双线性放大，失败会自动回退并写入日志；
  - 主题强调色支持预设色块和十六进制代码输入。
- **显示**：显示文字大小、显示大小（只缩放启动器内部元素和图片）；标题栏仅保留最小化 / 全屏 / 关闭；窗口拖拽锁定 1240:800 比例。
- **稳定性**：后台请求同键去重、过期响应丢弃；旧版 Java 输出按本地代码页转到 UTF-8 后写日志；同一加载器实例的并发安装互斥，安装期间 Launch/重下/校验会被友好拦截；所有下载按目标路径单飞复用、独占临时文件、保存失败三次重试并给出系统原因；校验缓存读写与 natives 解压串行保护；版本隔离点击即时生效并持久化。

### 命令行版（voxel-cli）

不带参数进入终端菜单；带参数可用于脚本/自动化。支持版本安装与校验、加载器安装、账户登录/离线启动、皮肤、模组内容管理等。详见 `cli/` 与原有 CLI 文档/帮助输出。

## 从源码构建

### 环境

- Windows：Visual Studio 2022 Build Tools（MSVC C++20）与 Windows 10/11 SDK。
- CLI Linux：CMake ≥ 3.16、g++、`libcurl4-openssl-dev`、`libssl-dev`。
- CLI macOS：CMake、Homebrew 的 `curl` 与 `openssl@3`，可用 `build-cli.sh`。

### Windows 原生桌面版

```bat
build-native.cmd            :: x64 Release，约 3 分钟（/LTCG）
build-native.cmd x86        :: x86，产物复制到 %LOCALAPPDATA%\VoxelLauncher-x86
build-native.cmd debug      :: x64 Debug（/Od /Zi，不做 LTCG）
```

- 链接前先结束正在运行的 `voxel-launcher-native.exe`，否则可能 `LNK1104`。
- `build.cmd` 是兼容入口，直接转调 `build-native.cmd`。
- 诊断：`voxel-launcher-native.exe --debug`（或 `-D` / `VOXEL_DEBUG=1`），开启 DEBUG 胶囊与 F12 调试叠层；原生日志写入 `%TEMP%\voxel-native.log`。

### 下载并发回归测试

Windows 上可构建并运行 `tools/download_race_test.cpp`（CMake 目标 `voxel-download-race-test`）：本地回环 HTTP 服务器、不依赖外网，验证「同一目标 8 线程并发只真正下载一次」「不同目标互不阻塞」「负责人失败后等待者接手且无临时文件残留」。

### 液态玻璃真模糊回归测试

- `tools/glass_blur_test.cpp`（CMake 目标 `voxel-glass-blur-test`，纯 CPU、不依赖 GUI）：验证模糊核心的常量保持、对称性、亮块能量守恒（8bit 输出舍入内）、强度越大峰值越低/扩散越宽，并报告生产取样尺寸下的耗时。
- `tools/glass_gfx_test.cpp`：真实走 `Gfx::BeginGlassCapture → 离屏绘制 → EndGlassCapture → EnableGlassBackdrop → Fill` 全链路，从测试窗口读回像素对比：方框内高频背景对比度大幅下降、方框外保持清晰、后画的不透明图标/按钮保持原色，并统计抓取+模糊+上传耗时；输出 `build\glass_gfx_test.bmp` 供目视检查。构建命令见该文件头部注释（链接 `app/native/nui.cpp` 与 d2d1/dwrite/windowscodecs）。
- `voxel-launcher-native.exe --debug` 启动后按 F12：诊断叠层 `GLASS` 行实时显示 blur on/off、当前强度与计算耗时；日志 `%TEMP%\voxel-native.log` 记录首次启用、前 10 帧真实耗时及回退原因。

### 命令行版与自检

```bat
build-cli.cmd               :: Windows CLI 构建（详见脚本）
build-selftest.cmd          :: Windows 无界面自检
```

```bash
bash build-cli.sh           # Linux / macOS CLI
```

通用 CMake（仅核心/CLI 可关闭 GUI）：

```bash
cmake -B build-cli -DVOXEL_GUI=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cli --target voxel-cli
```

> 旧 Linux GTK/WebKit GUI 分支仍挂在 CMake 的 `VOXEL_GUI=ON`（非 Apple UNIX）下，源在 `legacy/webview/`，未随新功能维护；macOS GUI 尚未实现。它们不是当前桌面主线。

## 项目结构

详细的模块职责、调用链与文件说明见 [docs/PROJECT_STRUCTURE.md](docs/PROJECT_STRUCTURE.md)。

```text
.
├── main_native.cpp           Windows 原生 GUI 入口（Win32 窗口、单实例、崩溃转储、--debug）
├── app/
│   ├── commands.{h,cpp}      平台无关命令表（界面/CLI → core）
│   ├── bridge.{h,cpp}        命令注册、分发、响应/事件信封
│   ├── window.{h,cpp}        无边框主窗口基类（原生版复用）
│   └── native/               ★ Direct2D 原生界面
│       ├── nui.{h,cpp}       绘制原语与立即模式控件库
│       ├── shell.{h,cpp}     状态机、数据刷新、动作、事件、任务
│       ├── shell_ui.cpp      主绘制、标题栏/侧栏、首页、下载/已安装/版本面板
│       ├── shell_ui2.cpp     内容/整合包/设置/日志/账户、弹层、壁纸场景与玻璃主题
│       ├── local_transport.h 进程内命令传输
│       ├── api.h / json_util.h
├── core/                     业务核心：配置、版本、清单、安装、校验、加载器、模组、整合包、账户、皮肤、元数据
├── net/                      HTTP（Windows WinHTTP / 其他 libcurl）、镜像路由
├── launch/                   启动参数构建、Java 选择、进程输出转发与会话
├── platform/                 平台适配（路径/编码、进程、加密）
├── cli/                      跨平台终端界面与非交互命令行
├── assets/                   内置 PNG 图标/皮肤及 logo
├── tools/
│   ├── selftest.cpp          核心自检
│   └── promo/                宣传片录制与剪辑脚本（成片/临时文件被忽略）
├── legacy/webview/           旧 WebView GUI 源码存档（不参与 Windows 构建）
├── docs/PROJECT_STRUCTURE.md 架构与调用链说明
├── build-native.cmd / build-cli.cmd / build-cli.sh / build-selftest.cmd
├── CMakeLists.txt            voxel-core、voxel-cli、voxel-selftest、voxel-launcher-native
└── resources.rc              Windows 图标与内嵌资源
```

## 数据目录与配置

- 程序优先使用便携目录：exe 同级 `VOXEL\`（配置、账户、皮肤、版本元数据、日志）；不可写时退回系统用户目录。
- 默认游戏目录：原生版 exe 同级的 `.minecraft\`（即 `%LOCALAPPDATA%\VoxelLauncher\.minecraft\`）；可在设置里指定自定义目录。
- 版本自定义名称/图标/隔离策略：`VOXEL\version-meta\<sha1>.json`。
- 配置：`VOXEL\launcher-config.json`。与外观相关的主要键：

| 键 | 说明 |
| --- | --- |
| `themeMode`, `accentColor` | 浅色/深色主题、强调色（十六进制） |
| `fontScale`, `uiScale` | 文字大小 %、内部元素/图片显示大小 %（70–150） |
| `wallpaperModeLight/Dark` | `off` / `static` / `dynamic`，默认 `off` |
| `wallpaperSceneLight/Dark` | `morning` / `dusk` / `night` / `rain` |
| `animationSpeed` | 动态壁纸速度 50–200（默认 100） |
| `bgGradientLight/Dark`, `bgFollowAccent` | 关闭壁纸时的三段渐变色标；空数组时保持原版背景 |
| `glassOpacityLight/Dark`, `glassTint`, `glassBlur`, `glassRefraction`, `glassHighlight`, `glassPerformanceMode` | 方框液态玻璃参数；默认 100 / 0 / 0 / 0 / 60 / false 时保持原版不透明外观。`glassBlur` 为真模糊强度 0～40（逻辑像素，0=关闭），需 `glassOpacity*` <100 且非性能模式、窗口在前台才生效；`glassRefraction` 仍为旧版外观近似，真实折射待 H-1b |
| `appearanceDefaultsVersion` | 外观默认值迁移标记（旧配置加载时自动重置为原版默认外观） |

## 已知限制

- 原生桌面版仅支持 Windows x64/x86；Linux/macOS 当前只有 CLI，跨平台桌面 GUI 尚未实现。
- 液态玻璃的真模糊（H-1a）已实现；折射样式/折射范围（H-1b）尚未实现，`glassRefraction` 目前仍只影响旧版乳白/染色观感。模糊走 CPU 低分辨率路径，未在 750 Ti 等老显卡实机验证，只保留统一回退。
- LiteLoader 官方下载源不稳定且较老构建可能缺失；元数据、实例 JSON、依赖与启动参数已接入，但本体 jar 下载依赖可用镜像。
- Modrinth 安装的必需前置由后端递归自动安装，仅对 `required` 生效；可选/不兼容/已内置依赖只展示提示。
- 旧 WebView 源码仅存档参考，与新原生功能不同步。
