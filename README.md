# Voxel MC Launcher 2

一个用 **C++20** 编写的 Minecraft: Java Edition 启动器。**Windows 桌面版**采用自绘的 Direct2D / DirectWrite 原生界面；**Linux 桌面版**使用 GTK3 + WebKit2GTK；同时提供跨平台的 **voxel-cli**（Windows、Linux、macOS）。所有版本共用同一套 core / Bridge / Commands 内核与数据格式。

> 当前主线是「Windows 原生桌面版 + Linux GTK3 桌面版 + 全平台 CLI」。Windows 使用 Direct2D 原生 UI；Linux 复用仓库内嵌的 Web 前端（HTML/CSS/JS）与命令桥，不再使用 Windows WebView2。macOS 暂不提供桌面 GUI，仅保留 CLI。旧 WebView 资料与 Linux 宿主说明见 [legacy/webview](legacy/webview/README.md)。

---

## 目录

- [为什么用它](#为什么用它)
- [功能详解](#功能详解)
  - [Windows 原生桌面版](#windows-原生桌面版)
  - [Linux 桌面版（GTK3 + WebKit2GTK）](#linux-桌面版gtk3--webkit2gtk)
  - [壁纸与液态玻璃](#壁纸与液态玻璃)
  - [命令行版 voxel-cli](#命令行版-voxel-cli)
- [获取与构建](#获取与构建)
- [测试与诊断](#测试与诊断)
- [项目结构](#项目结构)
- [数据目录与配置](#数据目录与配置)
- [设计约定与已知限制](#设计约定与已知限制)
- [开源协议与作者承诺](#开源协议与作者承诺)
- [延伸阅读](#延伸阅读)

---

## 为什么用它

- **双平台桌面窗口**：Windows 单文件 exe，界面不依赖 WebView2 或浏览器内核，全部用 Direct2D 绘制；Linux 一个 GTK3 + WebKit2GTK 可执行文件。macOS 目前只提供同内核的 `voxel-cli`。
- **便携优先**：配置、账户、皮肤、版本元数据都放在 exe 同级的 `VOXEL\`；游戏文件在同级 `.minecraft\`，整个目录拷走即可迁移。
- **下载可靠**：同一目标路径并发下载会合并为一次真实下载，等待者复用结果；失败能自动接手，保存冲突会重试并说明原因。
- **内容与加载器齐全**：Vanilla、Fabric、Quilt、Forge、NeoForge、LiteLoader；支持 Modrinth 模组、资源包、光影包与整合包版本选择和依赖确认。
- **外观不再只是“调透明度”**：像素晨曦/黄昏/夜晚/雨天动态场景、三色标渐变背景，以及 **H-1a 真实背景模糊** 的液态玻璃方框；所有耗性能效果默认关闭。
- **桌面与终端同源**：同一套核心既服务 Windows / Linux 桌面 GUI，也服务支持 Windows、Linux、macOS 的 voxel-cli。

---

## 功能详解

### Windows 原生桌面版

> 以下表格与 H-1a 真模糊细节描述的是 **Windows Direct2D 原生版**。Linux 桌面窗口共享内核与命令，但界面是内嵌 Web 前端，详见下一节。

| 模块 | 能力 |
| --- | --- |
| **首页** | 启动面板、当前账户与版本、运行环境体检、最新正式版列表；「游戏大厅」已更名为「首页」。 |
| **下载** | 「下载 / 已安装 / 模组 / 资源包 / 光影包 / 整合包」统一标签；原版版本浏览、刷新清单、安装与校验；显示下载速度、进度与等待状态。 |
| **加载器** | Fabric、Quilt、Forge、NeoForge、LiteLoader 均可选择具体版本，默认最新；元数据并行预取并缓存；已安装实例显示实际加载器版本。 |
| **内容管理** | Modrinth 搜索与安装；安装前可选版本、查看依赖提示，必需前置在自动安装前二次确认；无关键词时推荐热门项目；资源包无加载器筛选，光影包区分原版 / Iris / OptiFine。本地模组可启用、禁用、删除。 |
| **版本设置** | 自定义显示名、18 个内置版本图标（含各加载器专属图标）、逐版本隔离、重命名、打开目录、重建实例、校验修补、删除。整合包实例单独管理。 |
| **账户与皮肤** | 离线账户、Microsoft 正版登录、Littleskin / 外置 Yggdrasil；支持自定义皮肤与默认皮肤头像。 |
| **显示** | 文字大小与显示大小（70%–150%，只缩放启动器内部元素/图片）；窗口保持 1240:800 比例；标题栏仅保留最小化 / 全屏 / 关闭。 |
| **运行与诊断** | 启动阶段可视化、运行日志、会话管理；`--debug` 提供 DEBUG 胶囊、F12 诊断叠层与 `%TEMP%\voxel-native.log`。 |

#### 稳定性与并发

- **H-2 下载单飞**：同一目标路径的第一个任务真正下载，其余等待并复用成功结果（成功结果保留 2 秒供晚到任务复用）；每个下载独占 `.part-<序号>-<线程哈希>` 临时文件，不再共用 `.part`。
- **失败接手**：负责人失败或取消时，等待者中的第一个接手重下；原负责人如实报错，上层安装器仍会自动重试。保存失败 `MoveFileEx` 重试 3 次（80/160/240 ms），错误包含原因（被占用 / 无权限 / 磁盘满 / 路径不存在）与错误码。
- **安装互斥**：安装加载器期间，`Launch / InstallSelected / VerifySelected` 会提示稍候并拦截，避免同时写同一实例；`ExtractNatives` 加互斥保护，校验缓存读写串行且保持原子写入。
- **界面请求去重**：版本、加载器、内容搜索等后台请求同键去重并丢弃过期响应；高频点击不会堆积后台任务。
- **其它修复**：Java 输出按本地代码页转 UTF-8 后写日志；Forge 并发安装冲突修复；版本隔离即时生效并持久化。

### 壁纸与液态玻璃

所有外观选项按浅色/深色主题分别保存，**默认关闭耗性能特效，不调整时保持原版不透明外观**。

| 设置 | 范围 / 默认 | 说明 |
| --- | --- | --- |
| 壁纸模式（浅/深各一份） | 关闭 / 静态 / 动态，默认关闭 | 动态场景包含云、分带落日、星点、萤火虫与三层山脊，雨天另有霓虹细雨。 |
| 壁纸场景 | 清晨 / 黄昏 / 夜晚 / 雨天 | 轻/深主题各有配色；动态速度 50%–200%。 |
| 背景颜色 | 6 组预设或自定义三色标 | 关闭壁纸时生效；支持十六进制输入与 HSV 三滑杆调第一色标。 |
| 方框透明度 | 20%–100%，默认 100% | 面板、侧栏、标题栏、卡片与弹层的玻璃底色透明度。 |
| 玻璃模糊 | 0–40 px，默认 0（关闭） | **H-1a 真模糊**，数值越大越糊；详见下文。 |
| 玻璃染色 | 0%–100%，默认 0% | 把玻璃底色向主题强调色混合。 |
| 折射强度 | 0%–100%，默认 0% | 目前仍为旧版乳白/染色观感；真实折射待 H-1b。 |
| 边缘高光 | 0%–100%，默认 60% | 控制玻璃边缘亮度。 |
| 折射样式 / 折射范围 | 规划中 | 属于 H-1b，尚未编码。 |
| 性能模式 | 默认关闭 | 关闭模糊/折射附加效果，只保留透明与简单描边；不计算真模糊。 |
| 恢复默认外观 | 按钮 | 一键恢复原版壁纸、渐变与玻璃默认值。 |

#### H-1a 真实背景模糊（已实现，提交 `8c79bbc`）

- **只糊背景，不糊内容**：玻璃方框内先铺一段真实模糊后的背景，再叠加原染色与透明度；文字、图标、按钮始终绘制在清晰层。
- **触发条件严格**：仅「窗口位于前台且未最小化 + 玻璃模糊 >0 + 方框透明度 <100% + 未开启性能模式」时计算。最小化、失焦、性能模式或模糊为 0 时完全走原路径，不产生额外开销。
- **透明度与模糊独立**：透明度拉满到 100% 时方框不透明，模糊再高也看不见；设置页已明确提示，建议先把「方框透明度」降到 45%–70% 再调模糊。
- **实现路径**：`Gfx::BeginGlassCapture` 把 `DrawScenery` 重定向到 WIC 软件离屏目标，至少每 6 个物理像素取样一次（1280×800 窗口为 214×134），大窗口按约 480×320 上限自动增大降采样；`glass_blur.h` 用 float 精度三次盒式滤波逼近高斯，最后双线性放大上传为 D2D 底图。`Gfx::Fill` 只对与 `theme_.panel` 同 RGB 的玻璃染色拦截铺底。
- **自动回退**：离屏创建、绘制、锁位图或创建底图任一环节失败，自动回退到原有半透明乳白玻璃，并只在 `%TEMP%\voxel-native.log` 写一次原因。
- **实测参考**（本机，非 750 Ti 实机）：1280×800、强度 24 px、深色动态壁纸 + 45% 透明度下，稳定帧 `paint` 多为 15–16 ms（偶有 31–32 ms），其中抓取+CPU 模糊+上传在合成基准中平均约 6 ms；CPU 模糊核心最大档约 3–4 ms。详见「测试与诊断」。

> H-1b（三种折射样式：边缘玻璃砖 / 整体放大 / 水波错位，默认边缘玻璃砖；折射范围 0%–100% 默认 50%）尚未开始。当前 `glassRefraction` 不是实际像素折射。

### Linux 桌面版（GTK3 + WebKit2GTK）

Linux 桌面版使用与 Windows 相同的一套 `app/bridge`、`app/commands`、`voxel-core`，界面则复用仓库内嵌的 Web 前端（`legacy/webview/src`，构建时生成进二进制）。因此安装、下载、加载器、账户、模组、启动能力与 Windows 版一致，宿主实现不同：

| 项目 | 说明 |
| --- | --- |
| 宿主技术 | GTK3 + WebKit2GTK 4.1（兼容 4.0），C++20；产物 `build/linux-gtk/voxel-2.6.1-linux-x64` 为单个可执行文件（动态链接系统 GTK/WebKit 运行库） |
| 入口 | `legacy/webview/app/linux/main_linux.cpp`；`window_gtk.*`、`webview_webkit.*`、`bridge_gtk.*`、`dialogs_gtk.*`、`assets_linux.cpp` |
| 资源加载 | 自定义 `voxel://app/` 协议提供内嵌 HTML/CSS/JS/图标；`VOXEL_DEV=1` 或 `--dev` 可读磁盘源码调试 |
| 窗口与接口 | 无边框 GTK 窗口（1240×800，最小 1020×680）、拖拽/最小化/最大化/全屏/关闭、GTK 文件选择器、默认浏览器打开网址与目录 |
| 页面 ↔ 宿主 | WebKitGTK 脚本消息 → `WebKitJavascriptResult*` → JSCValue JSON → Bridge；回程 `evaluateJavaScript("window.__voxelReceive(...)")` |
| 数据目录 | exe 同级 `VOXEL/`（便携）；不可写时 `$XDG_DATA_HOME/VoxelLauncher`；默认游戏目录为 exe 同级 `.minecraft/` |

**本次把旧 GTK 宿主修到真正可用：**

- `GtkMainWindow::Handle()` 补上 `GTK_WINDOW()` 转换；`dialogs_gtk.cpp` 使用 `voxel::platform::WindowHandle`。
- 放弃在某些无头/精简桌面环境中阻塞激活的 `GtkApplication` D-Bus 注册，改为直接 `gtk_init → gtk_main`，窗口创建/销毁更稳定。
- **修复 WebKit2GTK 2.50 传输层两处真实故障**：`script-message-received` 的参数仍是 `WebKitJavascriptResult*`（不是裸 `JSCValue*`）；页面传来的是 JS 对象，原先用 `jsc_value_to_string` 只会得到 `"[object Object]"`，导致 `app_bootstrap` 永远没有回复。现在先取 JSCValue，再按类型用 `jsc_value_to_json` 序列化；先连接信号再注册处理器消除竞态。
- `VOXEL_GTK_TRACE=1` 输出启动阶段与页面 ↔ 宿主 JSON 交换摘要，便于远程/无头环境排查。

**实测环境**：Debian 12 x86_64、g++、GTK 3.24.38、WebKit2GTK 4.1（WebKit 2.50.6）、Xvfb 1440×1000。窗口标题 `Voxel Launcher` 1240×800 正常映射，WebKitNetworkProcess / WebKitWebProcess 启动，页面依次发出 `app_bootstrap / ui_set_scale / skin_get / skin_face / versions_list / versions_make_independent` 并收到对应回复，截图确认为启动器首页（不是启动图）。未在带 GPU 的物理 Linux 桌面上做帧率/输入法实测。

**Linux 构建依赖与命令：**

```bash
# Debian / Ubuntu / Linux Mint
sudo apt-get install -y build-essential cmake pkg-config libgtk-3-dev libwebkit2gtk-4.1-dev libcurl4-openssl-dev libssl-dev
./build-linux-gtk.sh
./build/linux-gtk/voxel-2.6.1-linux-x64
```

- 仅支持 `webkit2gtk-4.0` 的系统由 CMake 自动探测；Fedora 等使用对应包名（gtk3-devel、webkit2gtk4.1-devel、libcurl-devel、openssl-devel）。
- 分发到其他机器时需目标发行版提供 GTK3/WebKitGTK 运行库；deb/AppImage 打包尚未配置。

**与 Windows 原生版的差异**：Linux 当前复用归档的旧版 Web 前端，是旧版界面风格，不是 Direct2D 原生外观的 1:1 复刻；**像素动态壁纸、液态玻璃与 H-1a 真模糊等后续原生外观只存在于 Windows 原生 UI，尚未同步到 Web 前端**。

> **macOS 暂不提供桌面版**：之前试写的 Cocoa/WKWebView 宿主未经 Mac 编译验证，已按决定移除；macOS 目前只有 `voxel-cli` 命令行版可用。GTK3 本身在 macOS 上可运行，但缺少可用的 WebKitGTK 发行包，不作为当前交付路线。
### 命令行版 voxel-cli

**交互模式**：不带参数进入终端菜单，支持符号 TUI 或纯文本模式，方向键选择、回车确认、Esc 返回，可切中文 / English。菜单覆盖启动游戏、版本管理、校验修补、离线/Microsoft/外置账户、皮肤、模组与资源包/光影包/整合包、会话与日志。

**非交互模式**：适合脚本与自动化，选项摘要如下（以 `voxel-cli --help` 为准）：

```text
voxel-cli [选项]
  --lang zh|en                         界面语言（默认中文）
  --plain / --tui                      纯文本 / 符号图形模式（非交互终端自动纯文本）
  --list / --installed                 列出全部版本 / 已安装版本后退出
  --install <版本>                     安装原版后退出
  --install-loader <mc>:<loader>[:<版本>]
  --verify <版本>                      校验并修补文件后退出
  --launch <版本>                      启动游戏
  --account <名字>                     使用离线账户
  --game-dir <路径>                    指定游戏目录
  --json                               与 --list/--installed 合用输出 JSON
  --version / --help                   版本号 / 帮助
```

模组/资源包/光影包/整合包安装、微软与外置账户登录、皮肤设置请在交互菜单中操作。CLI 与桌面版共用配置文件、版本隔离、下载与校验核心。

---

## 获取与构建

### 发布与源码

- GitHub 仓库：<https://github.com/zhl2010/Voxel-MC-Launcher2>
- GitHub Releases：<https://github.com/zhl2010/Voxel-MC-Launcher2/releases>
- 发行文件统一命名：桌面版 `voxel-<版本>-<系统>-<架构>`，命令行版 `voxel-cli-<版本>-<系统>-<架构>`。
  - Windows 桌面版：`voxel-2.6.1-windows-x64.exe` / `voxel-2.6.1-windows-x86.exe` / `voxel-2.6.1-windows-arm64.exe`
  - Linux 桌面版：`voxel-2.6.1-linux-x64` / `voxel-2.6.1-linux-arm64`
  - CLI：`voxel-cli-2.6.1-windows-x64.exe`、`voxel-cli-2.6.1-windows-x86.exe`、`voxel-cli-2.6.1-windows-arm64.exe`、`voxel-cli-2.6.1-linux-x64`、`voxel-cli-2.6.1-linux-x86`、`voxel-cli-2.6.1-linux-arm64`、`voxel-cli-2.6.1-macos-arm64`、`voxel-cli-2.6.1-macos-x64`
- Windows 原生桌面版：运行 `build-native.cmd`，x64 产物位于 `build/native-x64/voxel-2.6.1-windows-x64.exe`，并自动复制到 `%LOCALAPPDATA%\VoxelLauncher\voxel-2.6.1-windows-x64.exe`（x86 复制到 `%LOCALAPPDATA%\VoxelLauncher-x86\voxel-2.6.1-windows-x86.exe`，arm64 复制到 `%LOCALAPPDATA%\VoxelLauncher-arm64\voxel-2.6.1-windows-arm64.exe`）。
- Linux GTK3 桌面版：`./build-linux-gtk.sh` → `build/linux-gtk/voxel-2.6.1-linux-x64`。

### 环境要求

- **Windows 原生版 / CLI**：Visual Studio 2022 Build Tools（MSVC C++20，含 Windows SDK 10.0.22621.0）或等价 CMake + MSVC 环境。
- **Linux 桌面版 / CLI**：CMake ≥ 3.16、g++（C++20）、`libcurl4-openssl-dev`、`libssl-dev`；桌面宿主还需 `libgtk-3-dev` 与 `libwebkit2gtk-4.1-dev`（或 4.0）。
- **macOS CLI**：CMake、Homebrew 的 `curl` 与 `openssl@3`；macOS 桌面版暂不提供。

### Windows 原生桌面版

```bat
build-native.cmd              :: x64 Release，/O2 /GL /Gw /MD + /LTCG，约数分钟
build-native.cmd x86          :: x86 Release，产物复制到 %LOCALAPPDATA%\VoxelLauncher-x86
build-native.cmd arm64        :: Windows ARM64 交叉编译（需要 MSVC ARM64 工具与 ARM64 SDK 库），复制到 %LOCALAPPDATA%\VoxelLauncher-arm64
build-native.cmd debug        :: x64 Debug（/Od /Zi /RTC1，不做 LTCG）
build.cmd                     :: 兼容入口，转调 build-native.cmd
```

- 构建前先退出正在运行的旧版启动器（`voxel-<版本>-windows-<架构>.exe`），否则覆盖同名产物时链接阶段可能 `LNK1104`。
- 脚本默认使用 `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\...\14.44.35207` 工具链；其他安装位置请用 CMake 或调整脚本内 `MSVC / WINSDK` 路径。
- 原生界面源码清单同时维护在 `build-native.cmd` 与 `CMakeLists.txt`；**新增 .cpp 必须两处同步**。

### 通用 CMake

```bash
# 仅核心 / CLI（无需 GUI 依赖，适合 CI 或 Linux/macOS）
cmake -B build-cli -DVOXEL_GUI=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-cli --target voxel-cli voxel-selftest

# Windows 原生桌面及回归目标
cmake -S . -B build/cmake -DVOXEL_GUI=ON
cmake --build build/cmake --config Release --target voxel-launcher-native voxel-download-race-test voxel-glass-blur-test voxel-glass-gfx-test
```

也可使用封装脚本：`build-cli.cmd`、`build-cli.sh`、`build-selftest.cmd`、`build-linux-gtk.sh`。

- Linux 桌面：`cmake -S . -B build/linux-gtk -DVOXEL_GUI=ON && cmake --build build/linux-gtk --target voxel-launcher`。
- 排查 Linux GTK 宿主：`VOXEL_GTK_TRACE=1 ./build/linux-gtk/voxel-2.6.1-linux-x64` 把启动阶段与页面 ↔ 宿主 JSON 摘要写 stderr。

---

## 测试与诊断

### 回归测试一览

| 目标 / 文件 | 覆盖内容 |
| --- | --- |
| `tools/selftest.cpp`（`voxel-selftest`） | 无界面核心自检（配置、版本解析、校验等）。 |
| `tools/download_race_test.cpp`（`voxel-download-race-test`） | 本地回环 HTTP、不依赖外网：同目标 8 线程只发 1 次请求；4 个不同目标并行；负责人失败后等待者接手成功且无 `.part` 残留。 |
| `tools/glass_blur_test.cpp`（`voxel-glass-blur-test`） | 纯 CPU 模糊核心：sigma=0 字节不变、常量图保持、脉冲四向对称、亮块能量守恒（8bit 舍入 <2%）、强度越大峰值下降且扩散变宽；报告 214×134 生产取样耗时。 |
| `tools/glass_gfx_test.cpp`（`voxel-glass-gfx-test`） | 真实走 `BeginGlassCapture → 离屏绘制 → EndGlassCapture → EnableGlassBackdrop → Fill`，从测试窗口读回像素：方框外高频条纹保持清晰、框内对比度被抹平、框内后画的不透明图标/按钮保持原色；输出 `build\glass_gfx_test.bmp`。 |

参考结果（2026-12-26，本机 x64 Release）：

- 下载并发：`ALL TESTS PASSED`。
- 玻璃核心：`ALL GLASS BLUR TESTS PASSED`；214×134、sigma=6.7 最好约 3.4 ms。
- Gfx 全链路：`ALL GLASS GFX TESTS PASSED`；1280×800、强度 28 px 时抓取+模糊+上传平均约 6.2 ms（20 帧），方框外条纹亮度范围 115.4、框内约 0.1。

> `glass_gfx_test.cpp` 需要链接 `app/native/nui.cpp` 与 `d2d1 / dwrite / windowscodecs / ole32 / user32 / gdi32`；直接使用 `cl` 的完整命令见文件头部注释，CMake 目标已封装好。

### 诊断模式

```bat
voxel-2.6.1-windows-x64.exe --debug
:: 或 -D / 设置环境变量 VOXEL_DEBUG=1
```

- 界面显示 **DEBUG** 胶囊，按 **F12** 打开/关闭诊断叠层。
- 叠层字段：`FRAME paint/interval`、`GLASS blur on/off / 强度 / compute`、`CANVAS/DPI`、当前页签、数据条数、输入焦点与任务数。
- 运行日志：`%TEMP%\voxel-native.log`。玻璃相关记录包括：`glass state`（判定依据）、`glass blur active`（首次真正启用及取样比例）、`glass perf sample N`（`--debug` 下前 10 帧真实 `paint / interval / blurCompute`）、`glass blur unavailable`（自动回退原因）。
- 未捕获异常会写 `%TEMP%\voxel-native-crash.dmp`，可用 WinDbg / VS 打开。

---

## 项目结构

更详细的模块职责、调用链和状态说明见 [docs/PROJECT_STRUCTURE.md](docs/PROJECT_STRUCTURE.md)。

```text
.
├── main_native.cpp                 Windows 原生 GUI 入口：Win32 窗口、单实例、崩溃转储、--debug、F12 消息
├── build-linux-gtk.sh            Linux GTK3 + WebKit2GTK 桌面版构建脚本
├── app/
│   ├── commands.{h,cpp}            平台无关命令表（界面/CLI → core）
│   ├── bridge.{h,cpp}              Bridge：命令分发、响应/事件信封、异步 worker
│   ├── window.{h,cpp}              无边框窗口基类；比例锁、最小尺寸
│   └── native/                     ★ Direct2D 原生界面
│       ├── nui.{h,cpp}             Gfx 绘制原语、图片解码、文字排版、缩放；Ui 立即模式控件库
│       ├── glass_blur.h            H-1a CPU 高斯近似模糊核心（float 精度三次盒式滤波）
│       ├── shell.{h,cpp}           状态机、数据刷新、动作、事件、任务
│       ├── shell_ui.cpp            Paint、输入、标题栏/侧栏、首页、下载/已安装/版本面板、玻璃抓取调度
│       ├── shell_ui2.cpp           内容/整合包/设置/日志/账户页、弹层、DrawScenery 场景、ApplyGlassTheme
│       ├── local_transport.h       进程内 Transport：Bridge → UI 线程任务队列
│       └── api.h / json_util.h     Api::Call、JSON 取值、DebugLog
├── core/                           无界面业务核心
│   ├── config.cpp                  默认配置、外观版本迁移、加载/保存
│   ├── versions.cpp / manifest.cpp 官方清单、本地实例、资源索引
│   ├── installer.cpp / loader.cpp  安装、校验修补、natives 解压；加载器元数据/版本/安装
│   ├── mods.cpp / modpack.cpp      Modrinth 内容、依赖、本地内容管理、整合包导入
│   ├── auth.cpp / oauth.cpp / skin.cpp / vmeta.cpp / crypto*.cpp / proc.* / dirs.cpp / fs.h / util.h
├── net/                            http.{h,cpp} WinHTTP/libcurl、连接复用、分段下载、单飞协调；mirror.h 镜像路由
├── launch/                         启动参数构建、Java 探测、进程输出转发与会话
├── platform/                       os.h、Win32 进程/加密适配、POSIX 实现
├── cli/                            voxel-cli：TUI、非交互参数、i18n
├── assets/                         内置图标、默认皮肤、加载器图标
├── tools/
│   ├── selftest.cpp
│   ├── download_race_test.cpp
│   ├── glass_blur_test.cpp / glass_gfx_test.cpp
│   └── promo/                      宣传片录制/剪辑脚本（成片/临时目录被忽略）
├── legacy/webview/                 共享 Web 前端与桌面宿主（Windows WebView2 为旧存档）
│   ├── src/                        index.html / styles.css / app.js / voxel-api.js，嵌入 Linux 桌面版
│   ├── app/linux/                  ★ Linux GTK3 + WebKit2GTK 宿主：窗口、传输、内嵌协议、文件选择器
│   └── tools/gen_assets.cmake      把 src + assets 生成为 C++ 内嵌字节数组
├── docs/PROJECT_STRUCTURE.md
├── build-native.cmd / build-cli.cmd / build-cli.sh / build-selftest.cmd / build.cmd
├── CMakeLists.txt
└── resources.rc                    Windows 图标与内嵌 PNG 资源
```

**调用链简述**：原生入口创建窗口与 `Bridge` → `Shell::Start` 通过 `Api` 调 `Commands` → 业务核心同步/异步执行 → 结果回到 UI 线程更新 `Shell` 状态并 `Invalidate` → `WM_PAINT` 中 `Shell::Paint` 以立即模式重画整帧。

---

## 数据目录与配置

### 目录选择

1. **Windows / Linux 便携优先**：exe 同级 `VOXEL/`（Windows 也可写 `VOXEL\`）。可写时配置、账户会话、皮肤、版本元数据、日志都放这里；旧便携目录 `data/` 会自动迁移。
2. 若便携目录不可写：Windows 退回 `%APPDATA%\Voxel Launcher`；Linux 退回 `$XDG_DATA_HOME/VoxelLauncher`（默认 `~/.local/share/VoxelLauncher`）。
3. 默认游戏目录：Windows / Linux 沿用 exe 同级 `.minecraft`（Windows 安装目录即 `%LOCALAPPDATA%\VoxelLauncher\.minecraft\`）；可在设置或 CLI `--game-dir` 指定。
4. 每版本自定义名称、图标、隔离策略：`VOXEL/version-meta/<sha1>.json`。
5. **配置键通用，外观键只对 Windows 原生 UI 有意义**：Linux Web 前端读取主题/语言/账户等基础设置，但不会应用下表的像素壁纸与 H-1a 玻璃参数。

### `VOXEL\launcher-config.json`

```text
VOXEL\
├─ launcher-config.json        设置（本表）
├─ account-session.json        登录会话（请勿提交或分享）
├─ skins\ / skin-model.txt     自定义皮肤
├─ version-meta\               每版本显示名/图标/隔离
├─ logs\                       运行日志
└─ version-manifest-cache.json 版本清单缓存
```

与界面/外观相关的主要设置键：

| 键 | 默认 | 说明 |
| --- | --- | --- |
| `themeMode` | `light` | `light` / `dark`；`accentColor` 为主题强调色（十六进制，默认 `#eef0ea`）。 |
| `fontScale`, `uiScale` | `100` | 文字大小 %、内部元素/图片显示大小 %（70–150）。 |
| `wallpaperModeLight/Dark` | `off` | `off` / `static` / `dynamic`，浅/深主题各自保存。 |
| `wallpaperSceneLight/Dark` | `morning` / `dusk` | `morning` / `dusk` / `night` / `rain`。 |
| `animationSpeed` | `100` | 动态壁纸速度 50–200。 |
| `bgGradientLight/Dark` | 三个空串 | 关闭壁纸时的三段十六进制色标；空时保持原版背景。 |
| `bgFollowAccent` | `true` | 默认背景是否跟随强调色。 |
| `glassOpacityLight/Dark` | `100` | 方框透明度 20–100（%）。 |
| `glassBlur` | `0` | **H-1a 真模糊强度 0–40（逻辑像素）**；0=关闭，需透明度<100 且前台、非性能模式。 |
| `glassTint` | `0` | 玻璃染色 0–100（%）。 |
| `glassHighlight` | `60` | 边缘高光 0–100（%）。 |
| `glassRefraction` | `0` | 保留键；真实折射 H-1b 未实现，目前仅旧版乳白/染色近似。 |
| `glassPerformanceMode` | `false` | 关闭模糊/折射，仅保留透明与细线。 |
| `appearanceDefaultsVersion` | `2` | 外观迁移标记。**旧配置缺少此键时加载会把壁纸、渐变、玻璃参数重置为原版默认**；手写测试配置时请带上。 |
| `windowWidth`, `windowHeight` | `1280`, `720` | 窗口尺寸偏好；窗口比例锁 1240:800。 |
| `maxMemory`, `minMemory`, `javaMode`, `javaPath`, `jvmArgs` | — | Java 与内存设置。 |
| `mirrorMojang/Fabric/Forge/NeoForge`, `downloadSource`, `proxyUrl` | — | 下载镜像/代理；留空走默认。 |
| `isolationMode` | `all` | 版本隔离策略；逐版本 meta 可覆盖。 |

> `account-session.json` 含登录凭据，属于私密数据；提交 Issue、分享配置或截图前请移除。

---

## 设计约定与已知限制

- **平台范围**：Windows x64/x86/arm64 为 Direct2D 原生桌面版；Linux x64/arm64 为 GTK3 + WebKit2GTK 桌面版；macOS 目前只有 CLI，暂不提供 macOS 桌面 GUI。
- **桌面 UI 两套实现**：Windows 原生外观迭代（像素壁纸、液态玻璃、H-1a）不会自动进入 Linux 复用的旧 Web 前端；两端共享的是核心命令与数据格式。Linux 依赖需由发行版提供 GTK3/WebKitGTK 运行库，deb/AppImage 等打包尚未配置。
- **H-1a 已上线、H-1b 未开始**：真模糊已实现并有回归；折射的三种样式与折射范围仍是规划。老显卡（如 GTX 750 Ti）没有实机验证，目前只有统一失败回退，不会自动做 GPU 能力分档。
- **CPU 模糊成本**：走低分辨率软件离屏 + CPU 滤波，不是 D2D GPU Effect；对 2D 小窗设计足够，但超大窗口/低端机建议开启性能模式。实际帧耗时随机器、壁纸动画与 DPI 变化，请以 F12 叠层为准。
- **性能与背景**：真模糊只在满足条件的前台绘制中计算；失焦、最小化或性能模式自动不算。其余审计项（动态壁纸暂停时的精确时间冻结、HSV 在零饱和度/零明度下保持原始色相、静态层缓存、深色默认色标预览一致性、比例锁系统最大化等）不在本次 H-1a 范围内。
- **LiteLoader**：上游 `dl.liteloader.com` 不稳定，部分旧版 jar 可能下载失败或需镜像。
- **启动日志端到端**：启动 1.0 的 UTF-8 日志修复已编入原生 exe，但修复后尚未做真实启动游戏的端到端复测。
- **GitHub 推送**：本机依赖 Watt Toolkit 加速；推送失败先确认加速已开启。
- **Modrinth 依赖**：必需前置不再自动安装；版本弹窗按 jar 内真实 modId 标出缺失项并提供“跳转”，可选/不兼容/已内置依赖仅提示。
- **外观旧配置迁移**：没有 `appearanceDefaultsVersion` 的旧配置会被有意重置为原版外观，避免旧脏值污染；新配置正常保存。

---

## 开源协议与作者承诺

本项目采用 **GNU General Public License v3.0 或更新版本（GPL-3.0-or-later）**，SPDX 标识：`GPL-3.0-or-later`。

```text
Copyright (C) 2026 zhl2010
```

- 完整许可证文本见 [LICENSE](LICENSE)；
- 官方许可证说明：<https://www.gnu.org/licenses/gpl-3.0.html>。

### 你可以做什么

- 按 GPL 条款自由运行、研究、修改和分发本软件，**包括商业用途**；
- 商业使用不需要另行向作者购买授权，但分发软件或修改版时必须履行 GPL 义务；
- 分发时须提供对应源码（或 GPL 要求的源码获取方式）、保留版权与许可声明、标注修改，并保持衍生作品继续按 GPL 授权。

### 作者承诺

**Voxel Launcher 2 作者 zhl2010 承诺：官方主线源码持续公开。**

- **源码持续公开**：官方主线不会转为闭源或专有许可；
- **不设额外商业授权门槛**：任何人可按 GPL 条款使用、修改和分发，包括商业用途；
- **GPL 是 OSI 认可的开源许可证**：本软件按 GPL-3.0-or-later 发布，不再使用此前的非商业限制。

> 说明：GPL 允许商业使用和收费分发，但要求遵守源码提供、版权声明保留与相同方式共享等义务；详细权利义务以 [LICENSE](LICENSE) 原文为准。

更完整的版权说明、分发义务、第三方组件与 AI 辅助说明见 [NOTICE.md](NOTICE.md)；对第三方组件（如 `third_party/nlohmann/json.hpp` 的 MIT 许可）仍适用其各自原许可证。

---

## 延伸阅读

- [项目结构与模块说明](docs/PROJECT_STRUCTURE.md)
- [legacy/webview：共享 Web 前端与 Linux GTK3 宿主说明](legacy/webview/README.md)
- [下载并发回归测试源码](tools/download_race_test.cpp)
- [真模糊 CPU 回归](tools/glass_blur_test.cpp) / [Gfx 全链路回归](tools/glass_gfx_test.cpp)
- [GitHub 仓库](https://github.com/zhl2010/Voxel-MC-Launcher2) · [Releases](https://github.com/zhl2010/Voxel-MC-Launcher2/releases)

---

问题反馈请附上 `--debug` 日志与复现步骤，并记得隐去账户与服务器凭据信息。
