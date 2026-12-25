# Voxel MC Launcher 2 · 项目结构分析

> 基于当前仓库快照（提交 `0dd3362`，分支 `main`，工作区干净）整理。本文档只做结构与分层分析，不在构建链路中引用。

## 1. 一句话定位

一个 **C++20 写的 Minecraft Java 版启动器**，共享一套跨平台业务核心（`core/`、`net/`、`launch/`、`platform/`），上面挂三种形态：

| 形态 | 入口 | 界面技术 | 平台 |
| --- | --- | --- | --- |
| **WebView GUI**（原有） | `main.cpp` + `app/linux/*` | WebView2（Windows）/ WebKitGTK（Linux）+ `src/` 前端（HTML/CSS/JS） | Windows、Linux |
| **原生 GUI**（新） | `main_native.cpp` | 自绘 Direct2D / DirectWrite / WIC，立即模式 UI（无 WebView2） | 仅 Windows |
| **命令行 CLI** | `cli/main.cpp` | 终端 TUI / 纯文本（自写，无第三方库） | Windows、Linux、macOS（含 Termux） |

两种 GUI 与 CLI **不重复实现业务**：都调用同一张命令表背后的 `core/` 函数。

## 2. 目录总览

```text
Voxel-MC-Launcher2/
├── main.cpp                     WebView GUI 入口：窗口、单实例、--dev(开发模式)、WebView2 探测
├── main_native.cpp              原生 GUI 入口：窗口、单实例、--debug(诊断模式)、崩溃 dump、子类化 WndProc
├── app/                         界面宿主与命令层
│   ├── commands.{h,cpp}         ★ 平台无关命令表（56 个命令），界面与 core 的唯一契约
│   ├── bridge.{h,cpp}           命令注册 / 分发 / 响应信封（与传输无关）
│   ├── bridge_win.{h,cpp}       Windows WebView2 传输层
│   ├── window.{h,cpp}           无边框主窗口（WS_POPUP + 自绘标题栏）
│   ├── webview.{h,cpp}          WebView2 宿主（虚拟主机映射、开发模式、热重载）
│   ├── assets.{h,cpp}           内嵌前端资源查表
│   ├── linux/                   Linux 版宿主（GTK + WebKit2GTK）
│   └── native/                  ★ 原生 UI（本次新增）
│       ├── api.h                命令客户端：{id,cmd,args} 封装 + 回调表
│       ├── local_transport.h    进程内传输层（替代 WebView2 消息通道）
│       ├── json_util.h          安全 JSON 取值 + 统一 DebugLog
│       ├── nui.{h,cpp}          立即模式控件库：Gfx 绘制原语 + Ui 控件（按钮/输入/滚动/动画/骨架）
│       ├── shell.{h,cpp}        ★ Shell 状态机：数据加载、动作、事件、任务、Toast
│       ├── shell_ui.cpp         主绘制 + 输入分发 + 标题栏/侧栏 + 首页 + 版本下载 + VersionPanel
│       └── shell_ui2.cpp        内容/整合包/设置/日志/账户页 + 任务与 Toast 浮层 + 调试叠层
├── core/                        跨平台业务核心（无界面依赖）
├── net/                         HTTP + 镜像路由
├── launch/                      启动链路
├── platform/                    平台抽象（进程、加密、UTF-8、主机识别）
├── cli/                         命令行启动器：i18n、终端控制、TUI、主循环
├── src/                         WebView 前端：index.html、styles.css、app.js、voxel-api.js
├── assets/                      图标、默认皮肤、版本方块图（vi-*.png）
├── third_party/                 nlohmann/json + WebView2 SDK（原生版不需要 WebView2）
├── tools/                       selftest.cpp（无界面自检 CLI）、gen_assets.cmake（Linux 资源生成）
├── resources.rc                 Windows 资源：内嵌前端/图标（108..120 为版本方块图标）
├── .github/workflows/cli.yml    CI：cli 多架构构建（Windows x64/x86、Linux x64/arm64/x86、macOS arm64/x64）
├── build.cmd / build-cli.cmd    Windows 手工构建（写死 MSVC 14.44.35207 + SDK 10.0.22621.0 路径）
├── build-native.cmd             原生 GUI 构建（可选 debug 配置）
├── build-cli.sh / build-selftest.cmd  POSIX CLI / 自检构建
├── CMakeLists.txt               CMake 工程（voxel-core / voxel-selftest / voxel-cli / voxel-launcher / voxel-launcher-native）
├── README.md                    用户与开发文档（构建、开发模式、配置、运行时目录、第三方）
└── promo/                       宣传片脚本与素材（成片不入库）
```

## 3. 分层架构与依赖方向

```text
   ┌──────────────────────────────┐   ┌──────────────────────────────┐
   │ WebView GUI                  │   │ 原生 GUI (仅 Windows)        │
   │ main.cpp                     │   │ main_native.cpp              │
   │ app/window + app/webview     │   │ app/native/{nui,shell*}.cpp  │
   │ src/ 前端 (JS/CSS/HTML)      │   │  └─ 立即模式控件库 nui       │
   │ app/bridge_win (WebView2 IPC)│   │ app/native/local_transport   │
   └──────────────┬───────────────┘   └──────────────┬───────────────┘
                  │ Bridge 信封                       │ Bridge 信封(进程内)
                  ▼                                  ▼
         ┌────────────────────────────────────────────────────┐
         │ app/commands.cpp —— 56 个命令（界面与 core 的契约） │
         │ Bridge::Register / RegisterAsync + Reply           │
         └────────────────────────┬───────────────────────────┘
                                  ▼
   ┌──────────────────────────────────────────────────────────────┐
   │ core/   net/   launch/   platform/  （纯 C++，不认界面）     │
   └────────────────────────────────────────┬─────────────────────┘
                                            ▼
                                      文件系统 / 进程 / WinHTTP|libcurl

   ┌─────────────────────────────┐
   │ CLI  cli/main.cpp + ui/term  │──► 直接调同一套 core/ 函数（不经命令表）
   └─────────────────────────────┘
```

**边界约定**

- `app/commands.cpp` 是 WebView 与原生 GUI 共用的命令层；原生界面**只复用、不修改**它（否则 WebView 行为会跟着变）。
- `core/` 等底层不包含 `windows.h`（除平台实现文件），通过 `platform/os.h` 的抽象类型隔离。
- `app/native/` 不引用任何 WebView2 / GTK / 浏览器组件，仅依赖 Win32 + Direct2D/DirectWrite/WIC + `Bridge`。

## 4. 各模块职责明细

### 4.1 core/（业务核心，约 7800 行）

| 文件 | 职责 |
| --- | --- |
| `config.{h,cpp}` | 配置默认值、加载与迁移；便携目录判定；版本隔离判定（`isolationMode`：off / modded / all，默认 all；旧布尔 `versionIsolation` 自动映射） |
| `versions.{h,cpp}` | 官方版本清单（网络/内存/磁盘缓存/内置兜底）+ 本机已安装实例合并 |
| `manifest.{h,cpp}` | 抓取 `version_manifest_v2.json`、磁盘缓存（兼容旧 Electron 版格式）、单版本 JSON 解析 |
| `installer.{h,cpp}` | 版本解析、文件计划、并行下载、natives 解压（按宿主机架构选分类器，aarch64 用 `natives-linux-arm64`） |
| `loader.{h,cpp}` | 模组加载器元数据查询与安装（vanilla / fabric / forge / neoforge） |
| `mods.{h,cpp}` | Modrinth 内容下载与本地管理（mod / resourcepack / shaderpack）；**指定 targetVersionId 时一律落 `versions/<id>/<类型>/`** |
| `modpack.{h,cpp}` | 整合包：本地 zip / `.mrpack` / Modrinth 在线安装 |
| `auth.{h,cpp}` | 离线登录、会话持久化（兼容旧 Electron 版 `account-session.json`） |
| `oauth.{h,cpp}` | Microsoft（设备码）与 Yggdrasil（外置登录，如 LittleSkin） |
| `skin.{h,cpp}` | 在线皮肤 / 头像获取（令牌直连 + Crafatar 兜底） |
| `dirs.{h,cpp}` | 目录选择、游戏目录切换、Java 探测 |
| `crypto.{h,cpp}` | SHA1 / MD5 / Base64；哈希实现走平台文件（`crypto_win.cpp` / `platform/crypto_openssl.cpp`） |
| `vmeta.{h,cpp}` | 版本显示名与图标（`version-meta/<sha1(id)>.json/.png`） |
| `proc.{h,cpp}` | 子进程命令行引号、同步执行捕获输出（natives 解压用） |
| `fs.h` | 基于 `std::filesystem` 的容错文件工具（任何目录不存在返回 false 不抛异常） |
| `util.h` | 编码转换薄封装（转发到 `platform/utf.h`） |

### 4.2 net/（约 1100 行）

- `http.{h,cpp}`：WinHTTP（Windows）/ libcurl（POSIX）封装，代理/重定向/TLS 复用系统能力。
- `mirror.h`：与传输无关的镜像路由（BMCLAPI 优先大文件、官方优先清单 JSON；连续失败换源、成功一次恢复）。

### 4.3 launch/（约 1100 行）

- `launch.{h,cpp}`：解析版本 → 补齐文件 → 按 rules 过滤并替换 jvm/game 参数 → 构建 classpath → 拉起 java → 转发输出与状态；`Launcher` 单例保存运行状态（`app_bootstrap` 的 `gameState` 即来自它）。

### 4.4 platform/（7 个文件）

- `os.h`：平台基础类型与时间工具（WindowHandle / ProcessHandle）。
- `host.h`：CPU 架构与 Termux 识别（影响默认目录与 natives 分类器）。
- `process.h` + `process_win.cpp` / `process_posix.cpp`：子进程启动并合并捕获 stdout/stderr。
- `utf.h`：宽字符串与 UTF-8 互转（Windows 用 Win32 API，POSIX 手写，不依赖 locale）。
- `crypto_openssl.cpp`：POSIX 摘要实现。

### 4.5 app/ —— WebView GUI

- `bridge.{h,cpp}`：协议 `页面→宿主 {id,cmd,args}`、`宿主→页面 {id,ok,data|error}`、`{type:"event",event,payload}`；同步/异步命令统一注册。
- `bridge_win.cpp`：WebView2 `PostWebMessageAsJson` / `webmessageReceived` 传输实现。
- `window.cpp`：WS_POPUP 无边框窗口（避免系统标题栏残影）。
- `webview.cpp`：用虚拟主机把 `src/` 映射为 `https://voxel.local/`；`--dev` 时改从磁盘加载并启用热重载、DevTools、禁用缓存。
- `commands.cpp`（56 个命令，分 8 组）：

| 分组 | 命令 |
| --- | --- |
| 引导与设置 | `app_bootstrap` `app_info` `settings_save` `ui_set_scale` `app_open_path` |
| 窗口 | `window_close` `window_drag` `window_minimize` `window_toggle_maximize` `window_toggle_fullscreen` |
| 版本 | `versions_list` `versions_install` `versions_delete` `versions_create_instance` `versions_make_independent` `versions_rename` `versions_set_icon` `versions_icon` `versions_meta` `versions_set_isolation` `versions_open_folder` |
| 加载器 | `loaders_list` `loaders_versions` `loader_install` |
| 内容（Modrinth） | `mods_search` `mods_versions` `mods_install` `mods_installed` `mods_local_list` `mods_set_enabled` `mods_remove` `mods_open_folder` `mods_choose_dir` `mods_icon` |
| 整合包 | `modpack_list` `modpack_pick` `modpack_import` `modpack_install` |
| 账户与皮肤 | `auth_offline` `auth_microsoft` `auth_yggdrasil` `auth_logout` `skin_get` `skin_face` `skin_upload` `skin_clear` `skin_set_model` |
| 游戏与目录 | `game_state` `game_launch` `game_verify` `game_close` `game_cancel` `download_cancel` `dialog_choose_java` `directories_choose_game` `directories_set_game_dir` |

### 4.6 app/native/ —— 原生 GUI（Windows 专有）

| 文件 | 行数 | 职责 |
| --- | --- | --- |
| `api.h` | ~95 | 对 `Bridge` 的最小封装：发 `{id,cmd,args}`，按 id 回填回调；事件走 `SetEventHandler` |
| `local_transport.h` | ~80 | 进程内传输：`PostToUi` 用 `PostMessage(WM_APP+71)` 唤醒界面线程，`Drain` 执行任务队列 |
| `json_util.h` | ~130 | `JStr/JBool/JArr` 安全取值；统一 `DebugLog`（文件 + 诊断模式镜像控制台/OutputDebugString） |
| `nui.{h,cpp}` | ~1550 | 自绘控件库：`Gfx`（文字/边框/圆角/图片/矢量图标/裁剪）、`Ui`（按钮/幽灵/文字按钮/输入框/滑杆/滚动区/复选框/骨架/动画）、`Theme` |
| `shell.{h,cpp}` | ~1220 | `Shell` 状态机：`Bootstrap`、`RefreshVersions/Installed/Modpacks/Skin/GameState`、`SelectVersion`、`Launch`、`InstallSelected/Loader`、`Verify`、`InstallProject`、`ToggleLocalItem/RemoveLocalItem`、`SaveSettings`、登录三式；`OnEvent/OnGameEvent` 处理进度与游戏事件；`AddLog` 存 400 条；`NativeHost` 实现 `Host` 接口 |
| `shell_ui.cpp` | ~1430 | 输入分发（`Mouse/Key/Characters/Ime`，F11 全屏、F12 调试叠层）；`input_{pressed,released,wheel,keys,chars}` 逐帧消费模型；`Paint` 一帧布局；标题栏、侧栏、任务/Toast、启动蒙版；首页内存三色饼图 + 滑杆；版本下载/已安装列表；`VersionPanel` 共用详情面板 |
| `shell_ui2.cpp` | ~1360 | 内容页（Modrinth 搜索/已安装/三个下拉筛选）、整合包、设置（单列整页滚动）、日志、账户/皮肤；`DrawDebugOverlay` |

**原生 UI 的数据流**（与 WebView 版一一对应）：

```text
Shell::Bootstrap ──api_->Call("app_bootstrap")──► LocalTransport::SendJson ──► Bridge::Dispatch
        ▲                                                                          │
        │ 回调修改成员变量 (settings_/versions_/account_/gameState_/…)              ▼
        └──────── PostToUi → PostMessage(kWakeMessage) → Drain → Api::OnMessage ◄── Commands::Register 的 handler
                                                                                   │
                                                      core/net/launch 实际工作（同步或后台线程）
        OnEvent("game:event"/"download:event"/…) ──► UpdateTask/ShowToast/AddLog
```

**立即模式约定（交接文档第 8 节）**

1. 列表里的行内动作只记索引，滚动区 `EndScroll` 之后再执行，避免容器被清空后引用失效。
2. `BeginScroll` 与 `EndScroll` 必须用同一个布尔判断配对。
3. 版本删除成功后若 `installedSelected_ == versionId` 要清空，否则面板显示空态。
4. `nui::Gfx::FormatKey` 每档字号 64 槽位，新增文字样式标志时注意不重叠。
5. 滑杆松手才落盘（`SaveSetting`）；数字输入框聚焦时不要被外部值覆盖。
6. 新增版本图标需同时改 `resources.rc`、`assets/` 与 `IconResOf`。
7. 窗口默认 1240×800、最小 1020×680；更小尺寸下设置页/详情面板自动退回滚动。

### 4.7 cli/（命令行形态，约 2900 行）

- `main.cpp`（约 1600 行）：参数解析、交互主循环与命令（版本、加载器、模组/资源包/光影、整合包、登录与皮肤），直接调用 `core/` 函数（不经过 `app/commands.cpp`）。
- `i18n.h`：X-macro 中英文案表。
- `term.{h,cpp}`：ANSI 转义 + 跨平台原始按键（Win32 控制台 / termios），零第三方 TUI 依赖。
- `ui.{h,cpp}`：纯文本与符号图形两种呈现，绘制加锁（进度来自工作线程）。

### 4.8 src/ 与 assets/

- `src/`：WebView 版前端（`app.js` 约 5400 行、`styles.css` 约 9900 行、`index.html`、`voxel-api.js` 通过 `window.voxel.*` 暴露命令）。**原生 UI 不加载这些文件**，只对齐视觉与文案。
- `assets/`：图标、默认皮肤、13 个版本方块图标（`vi-*.png`，对应 RC 资源 108..120）；Windows 编进 exe（`resources.rc`），Linux 由 CMake 生成 `assets_data.cpp`。

## 5. 构建系统矩阵

| 目标 | CMake target | 手工脚本 | 产物 |
| --- | --- | --- | --- |
| 核心库 | `voxel-core`（静态库） | — | 供以上全部链接 |
| 自检 | `voxel-selftest` | `build-selftest.cmd` | `build/selftest.exe` |
| CLI | `voxel-cli` | `build-cli.cmd`（Win）/ `build-cli.sh`（POSIX） | `voxel-cli[.exe]` |
| WebView GUI（Win） | `voxel-launcher` | `build.cmd [x64\|x86]` | `build/<arch>/voxel-launcher.exe` |
| WebView GUI（Linux） | `voxel-launcher` | CMake + GTK3 + WebKit2GTK（4.1 优先，回退 4.0） | `build/posix/voxel-launcher` |
| macOS GUI | 未实现（CMake 只构建 core/selftest/cli） | — | — |
| **原生 GUI（Win）** | `voxel-launcher-native` | `build-native.cmd [x64\|x86] [debug]` | `build/native-<arch>/voxel-launcher-native.exe`，同步到 `%LOCALAPPDATA%\VoxelLauncher\` |

- 依赖：Windows 用系统库（WinHTTP、BCrypt、D2D1、DWrite、WIC、IMM32、DbgHelp 等）；POSIX 用 libcurl + OpenSSL（CMake 找不到时回退 pkg-config，Termux/Homebrew 特判）。
- `VOXEL_GUI=OFF` 可只编核心 / CLI，不依赖 GTK/WebKit（CI 就是这样做的）。
- 手工 Windows 脚本（`build.cmd`、`build-cli.cmd`、`build-selftest.cmd`、`build-native.cmd`）直接调用 `cl.exe`/`rc.exe` 并写死本机 MSVC 与 SDK 版本，换机器需改文件头。
- CI（`.github/workflows/cli.yml`）：push/PR/dispatch 触发，仅构建 `voxel-cli`（Windows x64/x86、Linux x64/arm64/x86、macOS arm64/x64），**不覆盖 GUI 与原生版**。

## 6. 运行时数据与接口速查

| 路径 | 内容 |
| --- | --- |
| `<exe目录>\VOXEL\launcher-config.json` | 便携配置（不可写时回退 `%APPDATA%\Voxel Launcher\`） |
| 同目录 `account-session.json` / `cli-config.json` / `version-meta\` / `skins\` / `logs\latest.log` | 会话、CLI 配置、版本显示名/图标、皮肤、最近日志 |
| `<exe目录>\.minecraft\` | 默认游戏目录（`versions/ libraries/ assets/ mods/ saves/ …`） |
| `versions/<id>/mods\|resourcepacks\|shaderpacks` | 版本隔离后的实例内容（原生版指定实例时一律落这里） |
| `%TEMP%\voxel-native.log` | 原生宿主诊断日志（崩溃也会写入） |
| `%TEMP%\voxel-native-crash.dmp` | 未处理异常 minidump（WinDbg / VS 可打开） |
| `%LOCALAPPDATA%\Voxel-Launcher2\WebView2` | WebView2 缓存（仅 WebView 版） |

## 7. 当前缺口与注意点（本次分析发现）

1. **README 未同步原生版**：README 的「项目结构」仍是 WebView 时代的列表，没有提 `main_native.cpp`、`app/native/`、`build-native.cmd` 和 `voxel-launcher-native` 目标；其说明“GUI 仅 Windows/CLI 跨平台”没有反映原生 UI 也是 Windows 专有。
2. **构建配置互相独立**：`build-native.cmd`、`build-cli.cmd`、`build.cmd` 各自维护源文件清单；新增 .cpp 需同时改 CMake 对应 target 与相应 `.cmd`。
3. **原生命令层只读**：`app/commands.cpp` 同时被 WebView2 与原生版链接，任何改动都会两边生效；原生侧差异统一放在 `app/native/`（如 `NativeHost` 对 `ApplyZoom` 为空实现、全屏由自身处理）。
4. **两个“调试入口”不同**：WebView 版是 `--dev`（`VOXEL_DEV`，热重载，见 README 开发模式）；原生版是 `--debug` / `VOXEL_DEBUG=1`（DEBUG 胶囊 + F12 叠层 + 日志镜像 + minidump，见桌面交接文档第 7 节）。
5. **未入库内容**：根目录的 `*.obj`、`build/`、`promo/_seg` 等已被 `.gitignore` 忽略，不要手工提交。
6. **交接文档没有入库**：`C:\Users\zhl2010\Desktop\交接文档.md` 只在桌面，Git 仓库内没有对应副本。
7. **自检依赖网络**：`voxel-selftest` 会走真实清单联网与启动链路（需要 Java），不是纯离线单元测试。
8. **Termux / aarch64**：只能编 CLI；aarch64 自动换用 `natives-linux-arm64`，仅支持 1.19+，实际启动需 glibc 环境（proot）。
9. **Linux/macOS 无原生 UI**，macOS 无 GUI 宿主。
10. **测试与文档的“单点”**：`CMakeLists.txt` 已有 `voxel-launcher-native` target，但 `README.md` 未写它的构建步骤（目前只在桌面交接文档里有）；`build-native.cmd debug` 也只在交接文档里说明。

## 8. 推荐阅读顺序（新人上手）

1. `README.md` 的用户/功能章节
2. `app/commands.cpp` 的 `Commands::Register`（了解有哪些能力）
3. `core/` 各头文件顶部注释（每个文件开头都写了设计取舍）
4. `main.cpp` → `app/window.cpp` → `app/webview.cpp`（WebView 链路）
5. `main_native.cpp` → `app/native/shell.cpp` → `shell_ui.cpp` / `shell_ui2.cpp`（原生链路）
6. `cli/main.cpp`（命令行形态）
7. 交接文档的已知坑（立即模式引用生命周期、BeginScroll/EndScroll 配对等）

## 9. 仓库规模速览

| 部分 | 行数（约） | 说明 |
| --- | --- | --- |
| `core/` | 7800 | 业务核心（含头文件） |
| `net/` | 1100 | 传输与镜像 |
| `launch/` | 1100 | 启动链路 |
| `cli/` | 2900 | 命令行形态 |
| `app/`（Win 宿主 + 命令层 + native） | 8900 | 含 `app/native/` 约 4600 行 |
| `src/` 前端 | 约 16500 | 仅 WebView 版使用 |
| `tools/selftest.cpp` | 290 | 自检入口 |
