# Voxel MC Launcher 2

[![build-cli](https://github.com/zhl2010/Voxel-MC-Launcher2/actions/workflows/cli.yml/badge.svg)](https://github.com/zhl2010/Voxel-MC-Launcher2/actions/workflows/cli.yml)
[![release](https://img.shields.io/github/v/release/zhl2010/Voxel-MC-Launcher2?label=release)](https://github.com/zhl2010/Voxel-MC-Launcher2/releases/latest)

用 **C++20** 写的 Minecraft Java 版启动器，是旧 Electron 版 [Voxel-MC-Launcher](https://github.com/zhl2010/Voxel-MC-Launcher) 的原生重写。仓库里有两个可执行形态，共用同一套 `core/`、`net/`、`launch/`：

| 形态 | 产物 | 界面 | 版本 |
| --- | --- | --- | --- |
| Windows GUI | `voxel-launcher.exe`（单文件，前端资源编进 PE） | WebView2 承载的 HTML/CSS/JS | 2.6.1 |
| 跨平台 CLI | `voxel-cli` | 终端交互界面（符号图形 / 纯文本）+ 非交互参数 | 1.0.0 |

GUI 只有 Windows 版；CLI 在 Windows / Linux / macOS 同源构建，覆盖 x64、x86、arm64。

前端没有 npm、没有打包器：就是 `src/` 下的 `index.html`、`styles.css`、`app.js`、`voxel-api.js`。开发模式下直接从磁盘读 `src/`，改完保存即刷新。

## 目录

- [下载](#下载)
- [项目简介](#项目简介)
- [功能特性](#功能特性)
- [系统要求](#系统要求)
- [快速开始（GUI）](#快速开始gui)
- [命令行版](#命令行版)
- [从源码构建 GUI](#从源码构建-gui)
- [开发模式](#开发模式)
- [配置说明](#配置说明)
- [运行时目录](#运行时目录)
- [项目结构](#项目结构)
- [常见问题](#常见问题)
- [已知问题与限制](#已知问题与限制)
- [开发约定](#开发约定)
- [第三方组件](#第三方组件)

## 下载

发行版都在 [Releases](https://github.com/zhl2010/Voxel-MC-Launcher2/releases/latest)，每个版本附 `SHA256SUMS.txt`（Windows 用 `certutil -hashfile <文件> SHA256`，Linux/macOS 用 `sha256sum -c SHA256SUMS.txt` 核对）。

| 文件 | 平台 | 说明 |
| --- | --- | --- |
| `VoxelLauncher-2.6.1-x64.exe` | Windows x64 | GUI，单文件，推荐 |
| `VoxelLauncher-2.6.1-x86.exe` | Windows x86 | GUI，32 位系统或旧环境 |
| `voxel-cli-windows-x64.exe` / `voxel-cli-windows-x86.exe` | Windows | 命令行版 |
| `voxel-cli-linux-x64` / `-x86` / `-arm64` | Linux | 命令行版，arm64 也用于 Termux |
| `voxel-cli-macos-arm64` | macOS Apple Silicon | 命令行版；Intel 版可在本机 `bash build-cli.sh` 构建 |

Windows 的两个 GUI exe 都是单文件，前端资源以 `RT_RCDATA` 编进 PE，不需要旁边放 `src`。

## 项目简介

界面层保持旧 Electron 版的样子，业务层全部换成原生代码：

- GUI 的窗口与界面由 WebView2 承载，前端仍是普通 HTML/CSS/JS，通过 IPC 桥调用后端命令；
- 版本解析、账户、下载、安装、启动由 `core/`、`net/`、`launch/` 完成，GUI 与 CLI 共用；
- GUI 的前端资源通过 `resources.rc` 以 `RT_RCDATA` 编进 exe，运行时从内存应答，发布时只有一个文件；
- CLI 不依赖 GUI 的任何东西，`-DVOXEL_GUI=OFF` 即可在 Linux/macOS 上只编核心与终端界面。

分层的意义很直接：新增一个下载或安装能力，只需要在 `core/` 里写一次，GUI 加一条命令表登记、CLI 加一个菜单项。

## 功能特性

### 两个形态共用的能力（`core/`）

| 模块 | 能力 |
| --- | --- |
| 版本管理 | 正式版 / 快照 / 远古版本清单，本地版本扫描；Vanilla、Fabric、Forge、NeoForge |
| 安装 | 并行下载运行库与资源，哈希校验，失败重试；加载器安装走官方 / BMCLAPI 元数据 |
| 版本隔离 | PCL 风格三档：不隔离 / 只隔离装得下模组的版本 / 全部隔离，单版本可覆盖 |
| 内容 | 经 Modrinth 安装模组 / 资源包 / 光影包 / 整合包；启用、禁用、删除；公共目录与实例目录两种作用域 |
| 账户 | 离线账户、Microsoft 正版登录（设备码）、Yggdrasil 外置登录；GUI 与 CLI 都能用 |
| Java | 扫描 PATH / 注册表 / 常见安装目录 / 游戏目录自带 runtime，按游戏版本选最低可用版本，也可手动指定 |
| 网络 | WinHTTP / libcurl 封装；BMCLAPI 镜像（Mojang / Fabric / Forge / NeoForge），失败自动回退官方源；HTTP(S) 代理 |
| 校验修补 | 按清单比对文件大小与哈希，缺失与损坏可修补，结果缓存到 `.voxel-hashcache.json` |
| 启动 | classpath 拼装、JVM 参数、`@argfile` 兜底、进程管理与日志 |

### GUI 专属

| 模块 | 能力 |
| --- | --- |
| 界面 | 深色 / 亮色主题、页面缩放、字体缩放、强调色 |
| 版本实例 | 自定义显示名称与图标（存 `version-meta`）；「已安装」页每个版本行可就地展开「内容」面板，管理该版本的模组 / 资源包 / 光影包 |
| 账户 | Microsoft 正版登录（设备码流程）、Yggdrasil、离线登录 |
| 皮肤 | 上传 / 清除皮肤，切换 Steve / Alex 模型，头像预览 |
| 启动体验 | 启动面板分阶段进度、进主菜单后自动收起并最小化（延迟可设）、运行日志页 |
| 维护 | 单实例保护、WebView2 异常引导、开发模式热重载 |

### CLI 专属

| 模块 | 能力 |
| --- | --- |
| 双模式 | 符号图形（ANSI + 原始按键）与纯文本，非交互终端自动降级 |
| 双语言 | 中文 / English，`--lang` 或配置文件切换 |
| 可脚本化 | `--list` / `--installed` / `--install` / `--install-loader` / `--verify` / `--launch`，配合 `--json` 与退出码 |
| 内容 | 交互菜单内搜索、安装、启用 / 禁用 / 删除模组、资源包、光影包，在线安装与本地导入整合包 |
| 账户 | 离线、微软正版（设备码流程）、第三方外置验证（Yggdrasil，默认 LittleSkin） |
| 皮肤 | 目录浏览或直接输入路径选择 PNG，切换 Steve / Alex 模型 |
| 会话 | 查看运行中的游戏、结束进程、读运行日志 |
| 安卓 | Termux 里可直接编译运行（版本、安装、校验、内容管理全可用）；aarch64 会自动换用 `natives-linux-arm64`，启动游戏需要 glibc 环境（proot）与 X11 |

## 系统要求

### 普通用户（GUI）

- Windows 10 1803（build 17134）及以上，或 Windows 11
- x64 或 x86 系统
- Microsoft Edge WebView2 Runtime（Win10 1803+ 多数已自带；缺失时启动器会弹窗引导安装）
- 建议至少 4 GB 内存

### 普通用户（CLI）

- Windows 10 及以上（需要支持 ANSI 转义的控制台，Windows Terminal 或新版 conhost 均可）
- 或 Linux（x64 / x86 / arm64）、macOS（arm64 / x64）
- 或 Android 上的 Termux（aarch64；见[在 Android / Termux 上运行](#在-android--termux-上运行)）
- 运行时依赖：Linux 需要 `libcurl` 与 `openssl` 3；macOS 自带 curl 与 LibreSSL 不够，需要 Homebrew 的 `curl` + `openssl@3`（`build-cli.sh` 会自动带上路径）
- 需要本机已安装 Java（启动器只检测与选择，不代装）

### 开发环境

- GUI：Visual Studio 2022 Build Tools（「使用 C++ 的桌面开发」工作负载）、Windows SDK **10.0.22621.0**、MSVC **14.44.35207**
- CLI：CMake 3.16+ 与任意 C++20 编译器；Linux 需 `g++`、`libcurl4-openssl-dev`、`libssl-dev`；macOS 需 `brew install cmake curl openssl@3`
- `build.cmd`、`build-cli.cmd`、`build-selftest.cmd` 头部写死了 MSVC 与 SDK 路径，版本不同请改文件头

## 快速开始（GUI）

1. **获取程序**：从 [Releases](https://github.com/zhl2010/Voxel-MC-Launcher2/releases) 下载，或按[从源码构建](#从源码构建-gui)自行编译。
2. **放到可写目录**：例如 `D:\Games\VoxelLauncher\`。不要放在 `Program Files`：目录不可写时数据会退回 `%APPDATA%`，失去便携性。
3. **双击运行** `voxel-launcher.exe`。
4. **首次使用**：
   - 进入「版本下载」，选游戏版本与加载器，点「下载此版本」；
   - 回首页点账户卡片完成登录（离线 / Microsoft / Yggdrasil）；
   - 点「开始游戏」。首次启动会自动补齐游戏文件；Java 需本机已装，启动器会自动检测，找不到时提示手动指定。
5. **数据位置**：配置在 exe 同级的 `VOXEL\`，游戏文件在 exe 同级的 `.minecraft\`。整个文件夹拷走即可带走全部配置与游戏。

装完版本后，「版本下载 → 已安装」里每个版本行都有一个「内容」按钮：点开就地展开该版本的模组 / 资源包 / 光影包，可以切换启用状态、删除文件，不用跳到「内容」标签页。光影包这里的「使用 / 取消」等价于切换当前 iris 光影。

## 命令行版

### 获取

三种方式，产物都是单个可执行文件：

```powershell
# Windows：直接编（产物 build\x64\voxel-cli.exe，并复制到 %LOCALAPPDATA%\VoxelLauncher）
.\build-cli.cmd
.\build-cli.cmd x86
```

```bash
# Linux / macOS：走 CMake + 脚本
bash build-cli.sh          # 产物 build/posix/voxel-cli
```

```bash
# 任意平台手动构建
cmake -S . -B build/cli -DVOXEL_GUI=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build/cli --target voxel-cli --parallel
./build/cli/voxel-cli --version
```

云端构建由 [`.github/workflows/cli.yml`](.github/workflows/cli.yml) 完成，矩阵是 Windows x64/x86、Linux x64/x86/arm64、macOS arm64/x64，每个组合都会跑 `--version` 与 `--lang en --help` 冒烟，产物以 `voxel-cli-<平台>-<架构>` 的 artifact 上传。

### 不带参数：交互界面

```powershell
.\voxel-cli.exe
```

主菜单：启动游戏、版本管理、模组与内容、皮肤、校验游戏文件、账户、会话与日志、设置、关于、退出。

- 按键：`↑↓` 选择，`Enter` 确认，`Esc` 返回，`Q` 退出；列表页 `PgUp/PgDn` 翻页。
- 「版本管理」里可安装原版、安装加载器（Fabric / Forge / NeoForge，可指定版本或直接用最新）、删除实例。
- 「模组与内容」里四类内容（模组 / 资源包 / 光影包 / 整合包）共用 Modrinth 搜索，先选目标实例再选文件版本；整合包支持在线安装与本地 zip 导入；已装内容可以启用 / 禁用 / 删除，并标注「实例」还是「公共」目录。
- 「账户」里三种登录方式：离线账户、微软正版（设备码流程，按提示去浏览器输入代码）、第三方外置验证（Yggdrasil，默认 LittleSkin，可填任意兼容站点）。
- 「皮肤」里切换 Steve / Alex 模型，选皮肤既可以用目录浏览（`Enter` 进目录、选中 PNG），也可以直接粘贴完整路径。
- 「设置」里改语言、游戏目录、最大内存、Java 选择与下载镜像，保存即生效。

### 带参数：非交互

```text
voxel-cli [选项]
  --lang zh|en          界面语言（默认中文）
  --plain              纯文本模式（默认在非交互终端下自动启用）
  --tui                符号图形模式
  --list               列出全部版本后退出
  --installed          列出已安装版本后退出
  --install <版本>     安装原版后退出
  --install-loader <mc>:<loader>[:<版本>]
  --verify <版本>      校验并修补文件后退出
  --launch <版本>      启动游戏
  --account <名字>     使用离线账户
  --game-dir <路径>    指定游戏目录
  --json               与 --list/--installed 合用，输出 JSON
  --version            打印版本号
  --help               显示本帮助
```

例子：

```bash
voxel-cli --list                        # 版本清单（id、类型、是否已装）
voxel-cli --installed --json            # 已安装版本，JSON 数组
voxel-cli --install 1.21.1              # 装原版
voxel-cli --install-loader 1.21.1:fabric
voxel-cli --install-loader 1.21.1:neoforge
voxel-cli --install-loader 1.21.1:fabric:0.16.9   # 第三段可指定加载器版本，省略即用最新
voxel-cli --verify 1.21.1               # 校验并修补
voxel-cli --account Steve --launch 1.21.1
voxel-cli --game-dir /data/mc --launch 1.21.1
```

约定：

- 参数优先级高于交互：带了 `--list`、`--install`、`--verify`、`--launch` 之类就不再进菜单。
- `--account` 会把这个离线账户写进账户文件，后续 `--launch` 直接用它。
- `--game-dir` 只对本次进程生效，不写回配置。
- `--json` 只影响 `--list` / `--installed` 的输出格式。
- 退出码：`0` 成功，`1` 执行失败（网络、安装、校验、启动失败），`2` 参数错误或前置条件不满足（未知选项、无账户、离线用户名不合法）。

### 语言与模式从哪来

优先级从高到低：

| 设置 | 来源 |
| --- | --- |
| 语言 | `--lang` > `cli-config.json` 的 `lang` > 中文 |
| 界面模式 | `--tui` / `--plain` > `cli-config.json` 的 `mode` > 符号图形 |

界面模式不在菜单里提供切换项：普通用户看到的永远是符号图形界面，需要脚本化/管道时才用 `--plain`（或直接重定向，自动降级）。

符号图形模式会打开 Windows 的虚拟终端处理（或 POSIX 的 raw 模式）并做光标控制；如果标准输入输出被重定向（管道、CI、`> out.txt`），自动降级为纯文本，不会输出 ANSI 控制序列。

### 数据与配置

CLI 与 GUI 共用同一份用户数据目录与主配置：

- 用户数据：优先 exe 同级的 `VOXEL\`，不可写时 Windows 退回 `%APPDATA%\Voxel Launcher`，Linux/macOS 退回 `$XDG_DATA_HOME/VoxelLauncher`（默认 `~/.local/share/VoxelLauncher`）
- 主配置：`VOXEL\launcher-config.json`（游戏目录、内存、Java、镜像、隔离方式等，和 GUI 完全一致）
- CLI 自己的偏好：`VOXEL\cli-config.json`，只有 `lang` 与 `mode` 两个键
- 游戏目录：默认同样是 exe 同级的 `.minecraft`，可用 `--game-dir` 或配置里的 `gameDir` 覆盖

所以同一台机器上 GUI 与 CLI 可以混用：CLI 装好的版本，GUI 的「已安装」页立刻能看到。

### 在 Android / Termux 上运行

分两件事：**管理和安装**可以直接在 Termux 里做；**启动进游戏**要转到 glibc 环境，且只支持 1.19 及以上。

**1. 在 Termux 里编译**

```bash
pkg install clang cmake make pkg-config libcurl openssl
git clone https://github.com/zhl2010/Voxel-MC-Launcher2.git
cd Voxel-MC-Launcher2
bash build-cli.sh
./build/posix/voxel-cli --version
```

`build-cli.sh` 检测到 `$PREFIX` 是 Termux 时会把前缀传给 CMake；CMake 在 `find_package(CURL)` 失败时退回 pkg-config，所以 Termux 的 `libcurl` / `openssl` 都能找到。

**2. 目录规则**

Termux 的可执行文件在 `$PREFIX/bin`，不能沿用「exe 同级」的便携规则，否则配置和游戏会塞进系统命令目录。程序检测到 Termux（`PREFIX` 含 `com.termux`）后：

| 用途 | 位置 |
| --- | --- |
| 用户数据（配置、账户、日志） | `~/.local/share/VoxelLauncher`（遵循 `XDG_DATA_HOME`） |
| 默认游戏目录 | `~/.minecraft` |

可以 `--game-dir ~/storage/shared/mc` 之类的路径改到共享存储。

**3. 为什么 Termux 原生环境启动不了游戏**

- Termux 是 **bionic libc**，LWJGL 的 `natives-linux-arm64` 是 **glibc** 构建，`System.loadLibrary` 会直接失败；
- Mojang 的清单只给 x64 的 `natives-linux`。本启动器在 aarch64 上会自动改下 `natives-linux-arm64`（Maven Central），但 LWJGL 从 3.3.0 才有这份原生库，对应 **Minecraft 1.19 及以上**；
- 游戏要 OpenGL 3.2+，安卓只有 GLES，需要 X11 + GL 转换层。

在 Termux 里运行时，安装计划会带上这条提示，不会假装能启动。

**4. 在 proot 的 Debian 里启动（可行路线）**

```bash
pkg install proot-distro x11-repo
pkg install termux-x11-nightly
proot-distro install debian
proot-distro login debian
```

proot 内部：

```bash
apt update
apt install -y cmake g++ git libcurl4-openssl-dev libssl-dev openjdk-17-jre
git clone https://github.com/zhl2010/Voxel-MC-Launcher2.git
cd Voxel-MC-Launcher2
bash build-cli.sh
```

显示：另开一个 Termux 窗口跑 `termux-x11 :0`，proot 里 `export DISPLAY=:0`，再执行 `./build/posix/voxel-cli`。若 X11 socket 不在 `/tmp/.X11-unix`，按 Termux:X11 的说明做软链。

proot 里 `PREFIX=/usr`，程序按普通 Linux 处理：数据在 exe 同级 `VOXEL/`、游戏在 `.minecraft/`，与桌面行为一致。

> 编译与目录逻辑我在 x86-64 Linux 上验证过；安卓真机的 GL 驱动与 X11 表现差异很大（virgl / zink / Turnip 各不相同），需要你实际试。

## 从源码构建 GUI

> **Windows WebView2 版已不再构建**：旧的 `voxel-launcher` 目标已从 CMake 移除，`main.cpp`、`app/webview*`、`app/linux/` 与 `src/` 前端源码仍保留在仓库仅作参考。
> Windows 请改用原生 Direct2D 界面版：
>
> ```powershell
> .\build-native.cmd        # 64 位 → build\native-x64\voxel-launcher-native.exe
> .\build-native.cmd x86    # 32 位 → build\native-x86\voxel-launcher-native.exe
> .\build-native.cmd debug  # 调试构建（/Od /Zi /RTC1 + pdb）
> ```
>
> 旧的 `build.cmd` 现仅作为兼容入口，会转去调用 `build-native.cmd`。原生版产物同步到 `%LOCALAPPDATA%\VoxelLauncher\voxel-launcher-native.exe`。

```powershell
git clone https://github.com/zhl2010/Voxel-MC-Launcher2.git
cd Voxel-MC-Launcher2
.\build-native.cmd
```

`build.cmd` 依次做四件事：

1. 用 `rc.exe` 编译 `resources.rc`，把 `src/` 前端与 `assets/` 图标、皮肤编进资源；
2. 用 `cl.exe` 编译全部 C++ 源文件（`/std:c++20 /O2 /GL /Gw`）；
3. 链接为单文件 exe（`/LTCG /OPT:REF /OPT:ICF`）；
4. 复制交付副本：

| 架构 | 交付位置 |
| --- | --- |
| x64 | `%LOCALAPPDATA%\VoxelLauncher\voxel-launcher.exe` |
| x86 | `%LOCALAPPDATA%\VoxelLauncher-x86\voxel-launcher.exe` |

两个架构的交付目录分开，互不覆盖。编译前请先关掉正在运行的启动器，否则链接会以 `LNK1104`（无法打开 exe）失败。

### 无界面自检

自检不经过 WebView2，但会走真实的清单联网、账户、Java 探测、文件校验与启动链路：

```powershell
.\build-selftest.cmd

.\build\selftest.exe                    # 默认检查并启动 1.21.1-fabric-0.20.1
.\build\selftest.exe 1.20.1             # 指定版本
.\build\selftest.exe 1.20.1 0           # 第二个参数为启动后观察秒数，0 表示只检查不启动
```

自检会备份并在结束后还原账户文件，不会覆盖你的登录态。

### 关于「必须以管理员身份运行」

如果 exe 所在目录带有**低完整性标签**（`Mandatory Label\Low Mandatory Level`），编出的 exe 会继承该标签。低完整性 exe 以普通用户启动时，WebView2 的浏览器进程会在 `msedge_elf.dll` 中崩溃（异常码 `0x80000003`），表现为「只有管理员能打开」。

DSH 沙箱会给工作区目录打这个标签，所以在工作区里直接运行的产物会中招。两种解法：

- 使用 `build.cmd` 产出的交付副本（`%LOCALAPPDATA%\VoxelLauncher\voxel-launcher.exe`）；
- 或对工作区内的 exe 执行一次（需管理员）：

```powershell
icacls build\x64\voxel-launcher.exe /setintegritylevel Medium
```

重新编译会覆盖 exe 并重新继承目录标签，所以每次构建后都要重新复制或重设。

## 开发模式

开发模式解决一个核心问题：**改前端不用重新编译 exe，保存即可看到效果**。

开启后：

1. 前端从磁盘 `src/` 直接加载，不再使用 exe 内嵌资源；
2. `src/` 内文件保存后自动刷新页面（热重载）；
3. 允许 F12 / 右键「检查」打开 DevTools；
4. 关闭 WebView2 的 HTTP 缓存，刷新后拿到的一定是最新文件；
5. 发布版行为完全不变。

### 启动方式

先关闭已运行的启动器（单实例互斥，开着旧窗口新进程会直接退出），然后任选一种：

```powershell
# 方式一：命令行参数
.\build\x64\voxel-launcher.exe --dev
```

```powershell
# 方式二：环境变量（当前 PowerShell 会话）
$env:VOXEL_DEV = '1'
.\build\x64\voxel-launcher.exe
```

```bat
:: 方式二：cmd
set VOXEL_DEV=1
build\x64\voxel-launcher.exe
```

| 开关 | 取值 | 说明 |
| --- | --- | --- |
| `--dev` | 无需取值 | 命令行参数，放在 exe 路径之后 |
| `VOXEL_DEV` | 以 `1` 开头 | 环境变量，`1` 即开启 |

> 写进 `$env:` 的变量只在当前窗口有效。需要长期生效可写用户环境变量，测完记得删除：
> `[Environment]::SetEnvironmentVariable('VOXEL_DEV', '1', 'User')` 开启，
> `[Environment]::SetEnvironmentVariable('VOXEL_DEV', $null, 'User')` 清除。

### 前端目录解析规则

启动器按以下顺序寻找 `src` 目录（以 exe 所在目录为基准，与当前工作目录无关）：

| 顺序 | 候选路径 |
| --- | --- |
| 1 | `<exe目录>\src` |
| 2 | `<exe目录>\..\src` |
| 3 | `<exe目录>\..\..\src` |
| 4 | `<exe目录>\..\..\..\src` |

- 从 `build\x64\voxel-launcher.exe` 启动时命中第 3 项，即仓库根目录的 `src\`；
- 从交付副本 `%LOCALAPPDATA%\VoxelLauncher\` 启动时附近没有 `src\`，即使加了 `--dev` 也会退回内嵌资源（界面可用，但**不会热重载**）；
- 如果 `src\index.html` 不存在，同样退回内嵌资源，避免 `--dev` 误开导致白屏。

因此：**开发时运行 `build\x64\voxel-launcher.exe`（32 位为 `build\x86\`），而不是交付副本。**

### 热重载机制

- 用 `ReadDirectoryChangesW` 递归监听 `src/`，关注写入、大小变化与重命名；
- 一次保存往往触发多条事件，监听线程等待 **250 ms** 防抖后再刷新；
- 刷新请求通过自定义窗口消息投递回 UI 线程，再调用 `Reload()`，避免跨线程直接操作 WebView2；
- 开发模式启动时调用 CDP `Network.setCacheDisabled`，杜绝「刷新后还是旧 CSS/JS」；
- 关窗时停止监听线程并释放句柄。

限制：

- `Reload` 会重建整个页面，**未提交的表单内容、滚动位置和前端 state 会丢失**；
- 只监听前端文件。改 `core/`、`launch/`、`app/` 里的 C++ 不会触发热重载，需要重新 `build.cmd`。

### DevTools 与远程调试

**本机调试**：开发模式成功命中磁盘 `src\` 后，按 `F12` 或右键「检查」即可打开 DevTools。发布版（以及 `--dev` 但未找到 `src\` 的回退情况）出于安全关闭了 DevTools。

**远程调试 / 自动化**：设置 WebView2 浏览器参数后再启动：

```powershell
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = '--remote-debugging-port=9222'
.\build\x64\voxel-launcher.exe --dev
```

启动后：

- 浏览器打开 `http://127.0.0.1:9222/json/list`，可以看到页面 target 与 `webSocketDebuggerUrl`；
- 或用任意支持 CDP 的客户端连接 `webSocketDebuggerUrl`；
- 页面地址是 `https://voxel.local/index.html`。

端口被占用时换个数字即可。测完关闭该环境变量或结束进程。

### 常见开发场景

**调整样式 / 交互 / 页面结构**

```text
修改 src/styles.css、src/app.js 或 src/index.html → 保存 → 页面自动刷新
```

**调试前后端 IPC**

前端调用写在 `src/voxel-api.js`，后端命令表在 `app/commands.cpp`（`Register` / `RegisterAsync`）。只改前端可直接刷新；涉及后端要重新构建：

```powershell
Get-Process -Name 'voxel-launcher' -ErrorAction SilentlyContinue | Stop-Process -Force
.\build.cmd
.\build\x64\voxel-launcher.exe --dev
```

**新增前端文件**

开发模式可直接从磁盘读新文件；发布版要求内嵌，新增文件时必须同步两处：

- `resources.rc`：增加 `RCDATA` 条目；
- `app/assets.cpp`：登记 ID、文件名与 MIME 类型。

两边编号必须一致，否则发布版 404。

### 开发模式注意事项

- 单实例：启动前先关旧进程，否则新进程直接退出。
- 必须从 `build\` 输出运行，交付副本找不到 `src\`。
- 文件必须在 `src/` 下才触发刷新；`assets/` 里的图标与皮肤仍需重新编译才会内嵌生效。
- 测发布行为时，确认没有 `VOXEL_DEV`，并且不带 `--dev` 启动。
- 热重载只刷新页面，不会重启游戏进程，也不会重载后端配置。

## 配置说明

### 文件位置

| 文件 | 位置 | 说明 |
| --- | --- | --- |
| `launcher-config.json` | `<exe目录>\VOXEL\` | 便携模式主配置（GUI 与 CLI 共用） |
| `launcher-config.json` | `%APPDATA%\Voxel Launcher\` | exe 目录不可写时的回退位置 |
| `account-session.json` | 与配置同目录 | 登录会话 |
| `cli-config.json` | 与配置同目录 | CLI 的语言与界面模式 |
| `logs\latest.log` | 与配置同目录 | 最近一次启动 / 下载日志，每次启动覆盖 |

配置根对象固定为 `createdAt` + `settings`，实际设置在 `settings` 下：

```json
{
  "createdAt": "",
  "settings": {
    "username": "Steve",
    "version": "1.21.1",
    "loader": "fabric",
    "maxMemory": 4096,
    "isolationMode": "modded"
  }
}
```

写入是「先写临时文件再替换」的原子操作，避免断电留下半个文件。手工编辑时未知字段会在下次保存时被丢弃，类型不对的字段会回退为默认值。

### 设置项

| 键 | 默认值 | 说明 |
| --- | --- | --- |
| `username` | `""` | 离线模式用户名 |
| `version` | `""` | 当前选择的游戏版本 |
| `loader` | `"vanilla"` | 加载器：`vanilla` / `fabric` / `forge` / `neoforge` |
| `loaderVersion` | `""` | 加载器版本 |
| `minMemory` | `1024` | 游戏最小内存（MB） |
| `maxMemory` | `4096` | 游戏最大内存（MB） |
| `windowWidth` | `1280` | 游戏窗口宽度 |
| `windowHeight` | `720` | 游戏窗口高度 |
| `fullscreen` | `false` | 是否全屏启动 |
| `collapseDelay` | `3` | 进主菜单后收起启动面板并最小化启动器的延迟（秒），`0` 表示不自动收起 |
| `gameChinese` | `true` | 默认中文界面并跳过首次引导 |
| `javaMode` | `"auto"` | `auto` 自动检测 / `manual` 手动指定 |
| `javaPath` | `""` | 手动模式下的 `java.exe` 路径 |
| `jvmArgs` | `""` | 自定义 JVM 参数，空格分隔 |
| `uiScale` | `100` | 界面缩放（75–130） |
| `fontScale` | `100` | 字体缩放（80–140） |
| `accentColor` | `"#eef0ea"` | 强调色 |
| `themeMode` | `"light"` | 主题：`light` / `dark` |
| `gameDir` | `""` | 自定义游戏目录，空则用 exe 同级 `.minecraft` |
| `proxyUrl` | `""` | HTTP/HTTPS 代理，如 `http://127.0.0.1:7890` |
| `mirrorMojang` | `true` | Mojang 清单 / 资源 / 运行库优先走 BMCLAPI |
| `mirrorFabric` | `true` | Fabric Meta 与 Maven 优先走 BMCLAPI |
| `mirrorForge` | `true` | Forge 元数据与 Maven 优先走 BMCLAPI |
| `mirrorNeoForge` | `true` | NeoForge Maven 优先走 BMCLAPI |
| `forceLocal` | `false` | 有本地版本 JSON 时跳过官方清单查询 |
| `isolationMode` | `"modded"` | 版本隔离：`off` 不隔离 / `modded` 只隔离装得下模组的版本 / `all` 全部隔离 |
| `downloadSource` | `""` | 自定义资源下载源（当前仅保存，尚未接入下载链路） |
| `lastPlayed` | `""` | 最近启动的版本 |

镜像不可用时会自动回退官方源。`forceLocal` 适合 1.7.10 整合包这类本地 JSON 完整的场景。

老配置里的布尔 `versionIsolation` 会在加载时自动映射成 `isolationMode`（`true` → `all`，`false` → `off`），不会因为升级把存档位置换掉。

单个版本的隔离方式、显示名与图标存在 `VOXEL\version-meta\` 里，会覆盖全局设置；从别的启动器搬来的版本，只要文件夹里已经有 `mods`、`saves`、`resourcepacks`，也会自动按隔离处理。

### 便携模式与迁移

- 用户数据优先放在 exe 同级的 `VOXEL\`，整个文件夹可整体拷贝；旧版的 `data\` 会在首次启动时自动改名迁移；
- exe 目录不可写（如装在 `Program Files`）时，Windows 回退 `%APPDATA%\Voxel Launcher`，Linux/macOS 回退 `$XDG_DATA_HOME/VoxelLauncher`；
- 首次进入便携模式时，会把旧 `%APPDATA%\Voxel Launcher` 下的配置、账户、皮肤、日志迁移过来；
- 默认游戏目录是 exe 同级的 `.minecraft`，避免与正版启动器 / PCL / HMCL 共用目录互相干扰；需要共用时在设置里手动指定。

## 运行时目录

```text
<exe目录>\
├── voxel-launcher.exe             # GUI
├── voxel-cli                      # CLI（Windows 上是 voxel-cli.exe）
├── VOXEL\                         # 便携用户数据（两个形态共用）
│   ├── launcher-config.json
│   ├── account-session.json
│   ├── cli-config.json
│   ├── version-meta\
│   ├── skins\
│   ├── skin-model.txt
│   └── logs\latest.log
└── .minecraft\                    # 默认游戏目录
    ├── versions\
    ├── libraries\
    ├── assets\
    ├── mods\
    ├── saves\
    ├── logs\
    └── .voxel-hashcache.json
```

隔离模式下，某个版本的 mods、saves、resourcepacks 与配置放在 `versions\<版本名>\` 里；不隔离时统一在 `.minecraft` 根目录。

WebView2 的浏览器缓存不在便携目录内，固定位于 `%LOCALAPPDATA%\Voxel-Launcher2\WebView2`。该目录损坏会导致 `0x800700AA`（ERROR_BUSY），宿主会自动改名重建后重试一次。

## 项目结构

```text
main.cpp              宿主入口：窗口、单实例、开发模式判定
app/                  GUI 后端：窗口、WebView2 宿主、内嵌资源、IPC 桥、命令表
cli/                  命令行版：i18n、终端控制、TUI 组件、主循环与参数解析
core/                 配置、清单、账户、目录、加密、安装器、加载器、模组、整合包、进程、皮肤
net/                  网络封装（Windows 走 WinHTTP，POSIX 走 libcurl）、镜像表
launch/               版本解析、classpath、参数拼装、进程拉起
platform/             平台适配（进程、加密、UTF-8 转换）
src/                  GUI 前端源码（index.html / styles.css / app.js / voxel-api.js）
assets/               图标与默认皮肤
resources.rc          把 src/ 与 assets/ 中的文件以 RCDATA / ICON 形式嵌入
tools/                无界面自检与资源生成脚本
third_party/          WebView2 SDK、nlohmann/json
build.cmd             GUI 构建脚本（x64 / x86）
build-cli.cmd         Windows 命令行版构建脚本（x64 / x86）
build-cli.sh          Linux / macOS 命令行版构建脚本
build-selftest.cmd    自检构建脚本
CMakeLists.txt        CMake 工程：voxel-core、voxel-cli、voxel-selftest（GUI 仅 Windows）
.github/workflows/    命令行版多架构构建工作流
```

## 常见问题

### 启动时提示缺少 WebView2 Runtime

Windows 10 1803+ 通常已自带。没有的话安装微软官方的 **Standalone Installer（独立离线包）**：

<https://developer.microsoft.com/microsoft-edge/webview2/>

不要用 1.9 MB 的 Evergreen Bootstrapper：它只比对版本号，显示「已安装」就退出，不会修复损坏的运行时。

### 启动失败，错误码 `0x800700AA`

通常是 WebView2 浏览器进程被占用，或用户数据目录损坏。先关闭其它启动器窗口；仍失败就删除：

```text
%LOCALAPPDATA%\Voxel-Launcher2\WebView2
```

然后重试。启动器也会自动尝试改名重建一次。

### 启动失败，错误码 `0x8000FFFF`

运行时「半损坏」：能读到版本号，但浏览器进程起不来。用上面的独立离线包做修复安装。

### 提示必须以管理员身份运行

目录带低完整性标签，见[关于「必须以管理员身份运行」](#关于必须以管理员身份运行)。优先使用 `%LOCALAPPDATA%` 下的交付副本。

### 编译时报 `LNK1104: 无法打开文件 voxel-launcher.exe`

启动器还在运行，exe 被占用。先结束进程再编译：

```powershell
Get-Process voxel-launcher -ErrorAction SilentlyContinue | Stop-Process -Force
.\build.cmd
```

### 改了前端，界面没变化

- 发布版：前端内嵌在 exe 里，必须重新执行 `build.cmd`；
- 开发模式：确认运行的是 `build\x64\voxel-launcher.exe --dev`（不是交付副本），且 `src\index.html` 存在；
- 确认改的是 `src/` 下的文件，而不是别处的副本。

### `voxel-cli` 在 Linux 上编译失败，提示找不到 curl / openssl

```bash
sudo apt-get install -y cmake g++ libcurl4-openssl-dev libssl-dev
```

macOS 自带的 LibreSSL 不满足 OpenSSL 3 接口，需要 `brew install curl openssl@3`；`build-cli.sh` 会自动把 brew 前缀传给 CMake。

### CLI 终端里出现方框、问号或界面错乱

- 确认终端是 UTF-8 代码页（Windows 上建议用 Windows Terminal，而不是旧 conhost 配 GBK 代码页）；
- 输出被重定向到文件或管道时程序会自动降级纯文本；也可以显式加 `--plain`；
- 终端过窄时列表会截断，把窗口拉宽或翻页查看。

### 在 CI 里用 CLI

```bash
voxel-cli --list --json > versions.json
voxel-cli --installed
voxel-cli --verify 1.21.1 || true
```

非交互环境请留意退出码：`1` 是执行失败，`2` 是参数或前置条件错误。

### 下载速度慢

依次尝试：

1. 打开「网络与镜像」中的 Mojang / Fabric / Forge / NeoForge 镜像；
2. 配置 HTTP/HTTPS 代理；
3. 检查系统代理与 DNS，线路抖动时速度会明显波动。

### Java 版本不匹配

保持「Java 运行时」为「自动检测」：会扫描 PATH、注册表、常见安装目录与游戏目录下的 runtime，选择满足游戏版本要求的最低 Java 版本。本机没有合适 Java 时装一个（如 1.20.5+ 通常需要 Java 21），或切「手动指定」选 `java.exe` 的实际路径。

### 配置损坏导致异常

配置解析失败会自动回退默认值，不会起不来。需要彻底重置时，退出启动器后删除 `VOXEL\launcher-config.json`（`account-session.json` 可保留）。

### 32 位与 64 位会互相覆盖吗

不会。x64 交付到 `%LOCALAPPDATA%\VoxelLauncher\`，x86 交付到 `%LOCALAPPDATA%\VoxelLauncher-x86\`；CLI 的复制目录与之一致。

### 热重载没有触发

- 文件是否在 `src/` 内；
- 是否从 `build\` 输出启动并带了 `--dev` 或 `VOXEL_DEV=1`；
- 是否有旧实例占着单实例互斥体；
- 部分编辑器「写临时文件再替换」的保存方式也会触发重命名事件，通常无需额外处理。

## 已知问题与限制

- **GUI 主要面向 Windows**：Linux 侧有 GTK3 + WebKit2GTK 的实现（`app/linux/`），需要系统装有 `gtk+-3.0` 与 `webkit2gtk-4.x` 开发包；macOS 的 GUI 壳尚未实现，那边只有 CLI。
- **aarch64 只支持 1.19 及以上**：arm64 原生库是 LWJGL 3.3.0 才引入的；1.18.x 及更早（3.2.x / LWJGL 2）在 aarch64 上装得出文件但起不来，安装时会给出提示。
- **Termux 原生环境不能启动游戏**：bionic 加载不了 glibc 版 LWJGL，需按[在 Android / Termux 上运行](#在-android--termux-上运行)转到 proot 的 Debian。
- **安卓上的图形栈未验证**：X11 + virgl / zink / Turnip 因设备差异很大，启动成功与否取决于驱动。
- **CLI 的皮肤只有本机效果**：和 GUI 一样走「资源包替换贴图」，联机时别人看到的仍是默认皮肤。
- **CLI 外置登录要求 HTTPS**：密码在请求体里是明文，`core` 会拒绝非本机的 `http://` 认证服务器。
- **Quilt 未接入**：加载器为 Vanilla / Fabric / Forge / NeoForge。Quilt 与 Fabric 同构，后续可复用 Fabric 安装链路。
- **热重载会丢前端状态**：页面整体刷新，未提交的输入与滚动位置不保留。
- **WebView2 半损坏**：需要独立离线包修复，启动器只能提示真实错误码。
- **便携目录不可写时**：数据回退到 `%APPDATA%\Voxel Launcher`（POSIX 为 XDG 目录），此时不再「整个文件夹带走」。
- **自检依赖网络**：清单、账户、Java 探测等检查项需要联网才能完整通过。
- **自定义资源下载源尚未生效**：`downloadSource` 目前只保存配置，下载仍走镜像 / 官方源。

## 开发约定

- 库代码不使用异常做控制流，对外统一返回 `bool` + `std::string* error`；只有少部分会抛 `std::exception` 的接口（如加载器安装）在 CLI 里用 try/catch 兜住。
- 启动命令超过 Windows 命令行长度上限时：Java 9+ 自动写入 `@argfile` 再启动；Java 8 不支持该方式，会提示减少模组数量或升级 Java。
- 文件校验结果缓存在游戏目录的 `.voxel-hashcache.json`，按文件大小与修改时间失效。
- 单实例通过命名互斥体实现，避免两个进程同时写配置。
- IPC 只信任 `https://voxel.local/` 与 `src` 目录内的 `file:///` 来源。
- 页面导航与 `window.open` 全部收紧：站内跳转放行，外部链接交给系统浏览器。
- 发布版关闭 DevTools；只有真正命中磁盘 `src\` 的开发模式才放开。
- GUI 构建开启 `/GL` + `/LTCG` 与 `/OPT:REF,ICF`，跨编译单元内联并合并相同代码。
- CLI 不引第三方 TUI 库：ANSI 转义 + Win32 控制台 API / termios 自己封装，保证零依赖可交叉编译。
- natives 分类器按宿主机架构选：aarch64 用 `natives-linux-arm64`，Mojang 清单里没有这份就按 maven 坐标补地址；LWJGL 3.2 及更早没有 arm64 构建，遇到时明确提示而不是静默跳过。
- 命令行脚本保持 ASCII，避免 cmd.exe 在 UTF-8 / GBK 代码页下误解析。
- 新增内容类型或后端能力时，GUI 与 CLI 共用 `core/`，不要在两边各写一份。

## 第三方组件

- [Microsoft Edge WebView2 SDK](https://developer.microsoft.com/microsoft-edge/webview2/)
- [nlohmann/json](https://github.com/nlohmann/json)
- CLI 在 POSIX 上依赖 [libcurl](https://curl.se/libcurl/) 与 [OpenSSL](https://www.openssl.org/)
