# Voxel MC Launcher 2

一个用 **C++20 + WebView2** 实现的 Minecraft Java 版启动器，是旧 Electron 版 [Voxel-MC-Launcher](https://github.com/zhl2010/Voxel-MC-Launcher) 的原生重写。

- **当前版本**：2.6.0
- **发布形态**：单个 `voxel-launcher.exe`，前端资源编译进 PE，运行时从内存应答
- **支持架构**：x64 / x86
- **运行环境**：Windows 10 1803+ / Windows 11 + Microsoft Edge WebView2 Runtime

前端沿用旧版界面（`src/index.html`、`styles.css`、`app.js`、`voxel-api.js`），没有 npm、没有打包器。开发模式下直接读磁盘 `src/`，保存即刷新，无需每次重新编译 exe。

## 目录

- [项目简介](#项目简介)
- [功能特性](#功能特性)
- [系统要求](#系统要求)
- [快速开始](#快速开始)
- [从源码构建](#从源码构建)
- [开发模式](#开发模式)
- [配置说明](#配置说明)
- [项目结构](#项目结构)
- [常见问题](#常见问题)
- [已知问题与限制](#已知问题与限制)
- [开发约定](#开发约定)
- [第三方组件](#第三方组件)

## 项目简介

Voxel MC Launcher 2 把旧 Electron 版的界面原样保留，后端换成 C++：

- 窗口与界面由 WebView2 承载，前端仍是普通 HTML/CSS/JS；
- 版本解析、账户、下载、安装、启动全部由原生代码完成；
- 前端资源通过 `resources.rc` 以 `RT_RCDATA` 编进 exe，发布时只需一个文件；
- 后端分三层：`app/`（窗口、WebView2、IPC 桥）、`core/`（配置、清单、账户、安装器）、`launch/`（进程管理）。

## 功能特性

| 模块 | 能力 |
| --- | --- |
| 版本管理 | 浏览正式版 / 快照 / 远古版本，支持搜索；Vanilla、Fabric、Forge、NeoForge |
| 版本实例 | 自定义显示名称与图标；PCL 风格版本隔离（不隔离 / 只隔离装得下模组的版本 / 全部隔离，单版本可覆盖） |
| 内容下载 | 通过 Modrinth 下载模组 / 资源包 / 光影包，按游戏版本与加载器筛选，安装到指定实例 |
| 账户 | 离线登录、Microsoft 正版登录、Yggdrasil（LittleSkin 等外置登录） |
| 皮肤 | 上传 / 清除皮肤，切换 Steve / Alex 模型，头像预览 |
| Java | 自动检测本机 Java（PATH / 注册表 / 常见安装目录 / 游戏目录 runtime）并选择匹配版本，也可手动指定 `java.exe` |
| 启动参数 | 内存分配、窗口尺寸、全屏、默认中文界面、自定义 JVM 参数 |
| 网络 | HTTP/HTTPS 代理；BMCLAPI 镜像（Mojang / Fabric / Forge / NeoForge），镜像失败自动回退官方源 |
| 界面 | 深色 / 亮色主题、页面缩放、字体缩放、强调色 |
| 运行维护 | 运行日志页、文件哈希缓存、单实例保护、WebView2 异常引导 |

## 系统要求

### 普通用户

- Windows 10 1803（build 17134）及以上，或 Windows 11
- x64 或 x86 系统
- Microsoft Edge WebView2 Runtime（Win10 1803+ 多数已自带；缺失时启动器会弹窗引导安装）
- 建议至少 4 GB 内存

### 开发环境

- Visual Studio 2022 Build Tools，安装「使用 C++ 的桌面开发」工作负载
- Windows SDK **10.0.22621.0**
- MSVC **14.44.35207**（`build.cmd` 中写死的默认路径，版本不同请改文件头）
- Git（可选，用于拉取源码）

## 快速开始

1. **获取程序**：从 [Releases](https://github.com/zhl2010/Voxel-MC-Launcher2/releases) 下载，或按[从源码构建](#从源码构建)自行编译。
2. **放到可写目录**：例如 `D:\Games\VoxelLauncher\`。不要放在 `Program Files`：目录不可写时数据会退回 `%APPDATA%`，失去便携性。
3. **双击运行** `voxel-launcher.exe`。
4. **首次使用**：
   - 进入「版本下载」，选择游戏版本与加载器，点击「下载此版本」；
   - 回到首页，点击账户卡片完成登录（离线 / Microsoft / Yggdrasil）；
   - 点击「开始游戏」。首次启动会自动补齐游戏文件；Java 需要本机已安装，启动器会自动检测，找不到时会提示手动指定。
5. **数据位置**：配置在 exe 同级的 `data\`，游戏文件在 exe 同级的 `.minecraft\`。整个文件夹拷走即可带走全部配置与游戏。

## 从源码构建

### 构建命令

```powershell
git clone https://github.com/zhl2010/Voxel-MC-Launcher2.git
cd Voxel-MC-Launcher2

.\build.cmd          # 编译 64 位 → build\x64\voxel-launcher.exe
.\build.cmd x86      # 编译 32 位 → build\x86\voxel-launcher.exe
```

`build.cmd` 会依次完成：

1. 用 `rc.exe` 编译 `resources.rc`，把 `src/` 下的前端文件与 `assets/` 图标、皮肤编进资源；
2. 用 `cl.exe` 编译全部 C++ 源文件（`/std:c++20 /O2 /GL /Gw`）；
3. 链接为单文件 exe（`/LTCG /OPT:REF /OPT/ICF`）；
4. 把同一份 exe 复制到交付目录：
   - x64 → `%LOCALAPPDATA%\VoxelLauncher\voxel-launcher.exe`
   - x86 → `%LOCALAPPDATA%\VoxelLauncher-x86\voxel-launcher.exe`

两个架构的交付目录分开，互不覆盖。

### 换机器时修改路径

`build.cmd` 与 `build-selftest.cmd` 头部写死了 MSVC 与 SDK 路径：

```bat
set "MSVC=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207"
set "WINSDK=C:\Program Files (x86)\Windows Kits\10"
set "SDKVER=10.0.22621.0"
```

按本机实际安装版本修改后即可。

### 无界面自检

自检不经过 WebView2，但会走真实的清单联网、账户、Java 探测、文件校验与启动链路：

```powershell
.\build-selftest.cmd

.\build\selftest.exe                    # 默认检查并启动 1.21.1-fabric-0.20.1
.\build\selftest.exe 1.20.1             # 指定版本
.\build\selftest.exe 1.20.1 0           # 第二个参数为启动后观察秒数，0 表示只检查不启动
```

自检会备份并在结束后还原账户文件，避免覆盖你的登录态。

### 关于「必须以管理员身份运行」

如果 exe 所在目录带有**低完整性标签**（`Mandatory Label\Low Mandatory Level`），编译出的 exe 会继承该标签。低完整性 exe 以普通用户启动时，WebView2 的浏览器进程会在 `msedge_elf.dll` 中崩溃（异常码 `0x80000003`），表现为「只有管理员能打开」。

DSH 沙箱会给工作区目录打这个标签，所以在工作区里直接运行的产物会中招。两种解法：

- 使用 `build.cmd` 产出的交付副本（`%LOCALAPPDATA%\VoxelLauncher\voxel-launcher.exe`）；
- 或对工作区内的 exe 执行一次（需管理员）：

```powershell
icacls build\x64\voxel-launcher.exe /setintegritylevel Medium
```

重新编译会覆盖 exe 并重新继承目录标签，所以每次构建后都需要重新复制或重设。

## 开发模式

开发模式解决一个核心问题：**改前端不用重新编译 exe，保存即可看到效果**。

开启后：

1. 前端从磁盘 `src/` 直接加载，不再使用 exe 内嵌资源；
2. `src/` 内文件保存后自动刷新页面（热重载）；
3. 允许 F12 / 右键「检查」打开 DevTools；
4. 关闭 WebView2 的 HTTP 缓存，刷新后拿到的一定是最新文件；
5. 发布版行为完全不变。

### 启动方式

先关闭已运行的启动器（单实例互斥，开着旧窗口会导致新进程直接退出），然后任选一种：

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

> 上面写进 `$env:` 的变量只在当前窗口有效。如果希望长期生效，可写入用户环境变量，测完记得删除：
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

- 从 `build\x64\voxel-launcher.exe` 启动时，命中第 3 项 `build\x64\..\..\src`，即仓库根目录的 `src\`。
- 从交付副本 `%LOCALAPPDATA%\VoxelLauncher\` 启动时，附近没有 `src\`，即使加了 `--dev` 也会自动退回内嵌资源（界面可用，但**不会热重载**；除非手动把仓库的 `src\` 复制到副本旁边）。
- 如果 `src\index.html` 不存在，同样退回内嵌资源，避免 `--dev` 误开导致白屏。

因此：**开发时请运行 `build\x64\voxel-launcher.exe`（32 位为 `build\x86\voxel-launcher.exe`），而不是交付副本。**

### 热重载机制

- 使用 `ReadDirectoryChangesW` 递归监听 `src/`，关注文件写入、大小变化与重命名；
- 一次保存往往触发多条事件，监听线程会等待 **250 ms** 防抖后再刷新；
- 刷新请求通过自定义窗口消息投递回 UI 线程，再调用 `Reload()`，避免跨线程直接操作 WebView2；
- 开发模式启动时调用 CDP `Network.setCacheDisabled`，杜绝「刷新后还是旧 CSS/JS」；
- 关闭窗口时停止监听线程并释放句柄。

限制：

- `Reload` 会重建整个页面，**未提交的表单内容、滚动位置和前端 state 会丢失**；
- 只监听前端文件。修改 `core/`、`launch/`、`app/` 等后端 C++ 代码不会触发热重载，需要重新执行 `build.cmd` 再启动。

### DevTools 与远程调试

**本机调试**：开发模式成功命中磁盘 `src\` 后，按 `F12` 或右键选择「检查」即可打开 DevTools。发布版（以及 `--dev` 但未找到 `src\` 的回退情况）出于安全考虑关闭了 DevTools。

**远程调试 / 自动化**：设置 WebView2 的浏览器参数后再启动：

```powershell
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = '--remote-debugging-port=9222'
.\build\x64\voxel-launcher.exe --dev
```

启动后：

- 浏览器打开 `http://127.0.0.1:9222/json/list`，可看到页面 target 列表与 `webSocketDebuggerUrl`；
- 或使用任意支持 CDP 的客户端连接 `webSocketDebuggerUrl`；
- 页面地址是 `https://voxel.local/index.html`。

端口被占用时换一个数字即可。测试完成后关闭该环境变量或结束进程。

### 常见开发场景

**1. 调整样式**

```text
修改 src/styles.css → 保存 → 页面自动刷新
```

**2. 调整交互逻辑**

```text
修改 src/app.js → 保存 → 页面自动刷新
```

打开 DevTools 的 Console 查看报错，无需重新编译。

**3. 调整页面结构**

```text
修改 src/index.html → 保存 → 页面自动刷新
```

**4. 调试前后端 IPC**

前端调用写在 `src/voxel-api.js`，后端命令表在 `main.cpp` 的 `bridge->Register(...)` / `RegisterAsync(...)`。只改前端可直接刷新；涉及后端时重新构建：

```powershell
Get-Process -Name 'voxel-launcher' -ErrorAction SilentlyContinue | Stop-Process -Force
.\build.cmd
.\build\x64\voxel-launcher.exe --dev
```

**5. 自动化验收 / 截图**

配合远程调试端口，用 CDP 脚本设置标记、读取样式、模拟点击，再根据结果判断改动是否生效：

```powershell
$env:WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS = '--remote-debugging-port=9222'
.\build\x64\voxel-launcher.exe --dev
# 另开终端访问 http://127.0.0.1:9222/json/list
```

**6. 新增前端文件**

开发模式可以直接从磁盘加载新文件；但发布版要求资源内嵌，新增文件时必须同步修改：

- `resources.rc`：增加 `RCDATA` 条目；
- `app/assets.cpp`：在资源表中登记 ID、文件名与 MIME 类型。

两边编号必须一致，否则发布版会 404。

### 开发模式注意事项

- 单实例：启动前先关闭旧进程，否则新进程会直接退出。
- 必须从 `build\` 输出运行，交付副本找不到 `src\`。
- 文件必须位于 `src/` 下才会触发刷新；`assets/` 中的图标/皮肤仍需重新编译才能内嵌生效。
- 测发布行为时，先确认没有设置 `VOXEL_DEV`，再用不带 `--dev` 的方式启动。
- 热重载只刷新页面，不会重启游戏进程，也不会重新加载后端配置。

## 配置说明

### 配置文件位置

| 文件 | 位置 | 说明 |
| --- | --- | --- |
| `launcher-config.json` | `<exe目录>\VOXEL\` | 便携模式主配置 |
| `launcher-config.json` | `%APPDATA%\Voxel Launcher\` | exe 目录不可写时的回退位置 |
| `account-session.json` | 与配置同目录 | 登录会话 |
| `logs\latest.log` | 与配置同目录 | 最近一次启动/下载日志，每次启动覆盖 |

配置文件的根对象固定为 `createdAt` + `settings`，实际设置都在 `settings` 下：

```json
{
  "createdAt": "",
  "settings": {
    "username": "Steve",
    "version": "1.21.1",
    "loader": "fabric",
    "maxMemory": 4096,
    "versionIsolation": true
  }
}
```

配置采用「先写临时文件再替换」的原子写入，避免断电留下半个文件。手工编辑时，未知字段会在下次保存时被丢弃，类型不正确的字段会回退为默认值。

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
| `gameChinese` | `true` | 默认中文界面并跳过首次引导 |
| `javaMode` | `"auto"` | `auto` 自动检测本机 Java / `manual` 手动指定 |
| `javaPath` | `""` | 手动模式下的 `java.exe` 路径 |
| `jvmArgs` | `""` | 自定义 JVM 参数，空格分隔 |
| `uiScale` | `100` | 启动器页面缩放（75–130） |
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
| `versionIsolation` | `true` | 每个版本独立 mods、存档与配置 |
| `downloadSource` | `""` | 自定义资源下载源配置项（当前版本仅保存，尚未接入下载链路） |
| `lastPlayed` | `""` | 最近启动的版本 |

镜像不可用时会自动回退官方源。`forceLocal` 适合 1.7.10 整合包等本地 JSON 完整的场景。

### 便携模式与迁移

- 用户数据优先放在 exe 同级的 `VOXEL\`，整个文件夹可整体拷贝；旧版的 `data\` 目录会在首次启动时自动改名迁移；
- 如果 exe 目录不可写（如装在 `Program Files`），自动回退到 `%APPDATA%\Voxel Launcher`；
- 首次进入便携模式时，会把旧 `%APPDATA%\Voxel Launcher` 下的配置、账户、皮肤、日志迁移过来；
- 默认游戏目录是 exe 同级的 `.minecraft`，避免与正版启动器 / PCL / HMCL 共用目录互相干扰；需要共用时在设置里手动指定。

### 运行时目录结构

```text
<exe目录>\
├── voxel-launcher.exe
├── VOXEL\                         # 便携用户数据
│   ├── launcher-config.json
│   ├── account-session.json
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

WebView2 的浏览器缓存不在便携目录内，固定位于 `%LOCALAPPDATA%\Voxel-Launcher2\WebView2`。该目录损坏会导致 `0x800700AA`（ERROR_BUSY），宿主会自动把它改名重建后重试一次。

## 项目结构

```text
main.cpp              宿主入口：窗口、单实例、IPC 命令表、开发模式判定
app/                  窗口、WebView2 宿主、内嵌资源、IPC 桥
core/                 配置、清单、账户、目录、加密、安装器、进程、模组、皮肤
net/                  WinHTTP 封装（并发下载、镜像与代理）
launch/               版本解析、classpath、参数拼装、进程拉起
src/                  前端源码（index.html / styles.css / app.js / voxel-api.js）
assets/               图标与默认皮肤
resources.rc          把 src/ 与 assets/ 中的文件以 RCDATA / ICON 形式嵌入
tools/                无界面自检（不进发布产物）
third_party/          WebView2 SDK、nlohmann::json
build.cmd             构建脚本（x64 / x86）
build-selftest.cmd    构建自检脚本
```

## 常见问题

### 启动时提示缺少 WebView2 Runtime

Windows 10 1803+ 通常已自带。没有的话，安装微软官方的 **Standalone Installer（独立离线包）**：

<https://developer.microsoft.com/microsoft-edge/webview2/>

不要用 1.9 MB 的 Evergreen Bootstrapper：它只比对版本号，显示「已安装」就退出，不会修复损坏的运行时。

### 启动失败，错误码 `0x800700AA`

通常是 WebView2 的浏览器进程被占用，或用户数据目录损坏。先关闭其它启动器窗口；仍失败就删除：

```text
%LOCALAPPDATA%\Voxel-Launcher2\WebView2
```

然后重试。启动器也会自动尝试改名重建一次。

### 启动失败，错误码 `0x8000FFFF`

运行时「半损坏」：能读到版本号，但浏览器进程起不来。用上面的独立离线包做修复安装。

### 提示必须以管理员身份运行

目录带低完整性标签，见[关于「必须以管理员身份运行」](#关于必须以管理员身份运行)。优先使用 `%LOCALAPPDATA%` 下的交付副本。

### 改了前端，界面没变化

- 发布版：前端内嵌在 exe 里，必须重新执行 `build.cmd`；
- 开发模式：确认运行的是 `build\x64\voxel-launcher.exe --dev`（不是交付副本），并且 `src\index.html` 存在；
- 确认保存的是 `src/` 下的文件，而不是别处的副本。

### 下载速度慢

依次尝试：

1. 打开「网络与镜像」中的 Mojang / Fabric / Forge / NeoForge 镜像；
2. 配置 HTTP/HTTPS 代理；
3. 检查系统代理与 DNS，线路抖动时速度会明显波动。

### Java 版本不匹配

保持「Java 运行时」为「自动检测」：启动器会扫描 PATH、注册表、常见安装目录与游戏目录下的 runtime，选择满足游戏版本要求的最低 Java 版本。本机没有合适 Java 时，安装对应版本（如 1.20.5+ 通常需要 Java 21），或切到「手动指定」选择 `java.exe` 的实际路径。

### 配置损坏导致异常

配置解析失败会自动回退默认值，不会起不来。需要彻底重置时，退出启动器后删除 `data\launcher-config.json`（账户文件 `account-session.json` 可保留）。

### 32 位与 64 位会互相覆盖吗

不会。x64 交付到 `%LOCALAPPDATA%\VoxelLauncher\`，x86 交付到 `%LOCALAPPDATA%\VoxelLauncher-x86\`。

### 热重载没有触发

- 文件是否在 `src/` 目录内；
- 是否从 `build\` 输出启动并带了 `--dev` 或 `VOXEL_DEV=1`；
- 是否有旧实例占着单实例互斥体；
- 部分编辑器采用「写临时文件再替换」的保存方式，同样会触发重命名事件，通常无需额外处理。

## 已知问题与限制

- **Quilt 未接入**：当前加载器为 Vanilla / Fabric / Forge / NeoForge。Quilt 与 Fabric 同构，后续可复用 Fabric 安装链路。
- **热重载会丢失前端状态**：页面整体刷新，未提交的输入与滚动位置不会保留。
- **WebView2 半损坏**：需要独立离线包修复，启动器只能提示真实错误码。
- **便携目录不可写时**：数据回退到 `%APPDATA%\Voxel Launcher`，此时不再「整个文件夹带走」。
- **自检依赖网络**：清单、账户、Java 探测等检查项需要联网才能完整通过。
- **自定义资源下载源尚未生效**：设置页的 `downloadSource` 目前只保存配置，下载仍走镜像 / 官方源，待后续接入。

## 开发约定

- 库代码不使用异常做控制流，对外统一返回 `bool` + `std::string* error`。
- 启动命令超过 Windows 命令行长度上限时：Java 9+ 自动写入 `@argfile` 再启动；Java 8 不支持该方式，会提示减少模组数量或升级 Java。
- 文件校验结果缓存在游戏目录的 `.voxel-hashcache.json`，按文件大小与修改时间失效。
- 单实例通过命名互斥体实现，避免两个进程同时写配置。
- IPC 只信任 `https://voxel.local/` 与 `src` 目录内的 `file:///` 来源。
- 页面导航与 `window.open` 全部收紧：站内跳转放行，外部链接交给系统浏览器。
- 发布版关闭 DevTools；开发模式才放开。
- 构建开启 `/GL` + `/LTCG` 与 `/OPT:REF,ICF`，跨编译单元内联并合并相同代码。

## 第三方组件

- [Microsoft Edge WebView2 SDK](https://developer.microsoft.com/microsoft-edge/webview2/)
- [nlohmann/json](https://github.com/nlohmann/json)
