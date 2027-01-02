# Voxel Launcher 2 · Android 移植版

> 当前状态：**工程、Compose 主体界面、版本安装器、Modrinth 内容/整合包安装、账号登录与 C++ crypto 核心 JNI 复用已构建成功；尚未达到完整可玩状态。**

## 已完成

- Kotlin + Jetpack Compose 原生 Android 工程，`arm64-v8a`、`minSdk 26`（Android 8.0+）、`targetSdk 35`；调试构建同时包含 `x86_64`（用于 Android 模拟器验证），JRE/LWJGL/JNA/NDK 桥按设备 ABI 自动选择；
- **横屏 Windows 风格桌面布局**：启动器主界面与游戏窗口均锁定 `sensorLandscape`；宽度 ≥600dp 时采用左侧栏 + 顶栏 + 右侧工作区的 Windows 桌面布局，手机横屏侧栏自动收窄至 178dp、顶栏 54dp，首页左侧 Hero/统计与右侧“最新正式版 / 正在运行的实例”并排，矮屏自动隐藏侧栏底部信息卡；
- 深色液态玻璃风格首页、侧栏、版本与内容页、账户、设置、日志页；
- 首页右侧上下拆分为“最新正式版”和“正在运行的实例”，仅显示一个最新正式版；
- 通过 Mojang 官方版本清单实时加载版本，支持正式版/快照筛选、选择当前实例；
- **真实版本安装器**：版本 JSON、客户端 jar、依赖库、资源索引与资源对象下载，逐文件 SHA-1 校验，进度显示与取消；
- **Microsoft 正版登录（邮箱优先/浏览器登录）**：直接输入 Microsoft 邮箱并点击“用邮箱继续登录”，邮箱作为微软官方 `login_hint` 提交；也可点击“浏览器登录（不填邮箱）”直接唤起微软登录页。自动打开官方登录页并把设备码复制到剪贴板，用户完成验证后自动走 Xbox Live → XSTS → Minecraft 服务令牌 → 正版档案；密码只在微软官方页面输入，启动器不接触密码；支持取消登录、记住邮箱、本地保存访问/刷新令牌；
- **外置登录（Yggdrasil / LittleSkin 等）**：账户页新增认证服务器地址、邮箱/用户名与密码输入；仅允许 HTTPS（本机地址除外），密码不落盘；支持保存外置账户 UUID/accessToken 并按 Yggdrasil 类型生成启动参数；
- **离线登录**：输入 3–16 位用户名生成固定离线 UUID。
- **离线账户**：按 Minecraft 离线规则生成固定 UUID 并持久化；
- **Modrinth 内容搜索**：模组/资源包/光影包/整合包，每页 20 条服务端分页；
- **Modrinth 内容安装器**：
  - 选择项目版本后下载主文件并做 SHA-1 校验；
  - 读取已安装 jar 内的 `fabric.mod.json` / `quilt.mod.json` / `mods.toml` / `neoforge.mods.toml` 真实 modId，结合项目 slug、标题与项目 ID 判断必需前置是否已满足；
  - 缺失的必需前置只列出并提供“跳转 ›”按钮，不自动安装；跳转到前置后支持“‹ 返回”，安装成功也会自动返回上一个项目；
  - 可选/不兼容依赖分开展示；仍有缺失必需前置时禁用安装；
  - 已安装页列出本地模组、资源包、光影包，并支持删除；
- **Modrinth 整合包安装器**：
  - 下载并解析 `.mrpack`，读取 `index.json`；
  - 按整合包内 `overrides/` 与 `client-overrides/` 写入独立实例目录，防止 Zip Slip 路径穿越；
  - 按 `files` 下载客户端文件并校验 SHA-1，跳过 `client=unsupported` 的文件；
  - 记录整合包名称、版本 ID、Minecraft 版本与加载器信息；已安装页可查看并删除整合包实例；
- **Fabric / Quilt 加载器安装**：获取官方 meta 版本列表并选择最新稳定版，下载并重写官方 profile/json 为独立实例，解析 Maven 坐标并下载加载器依赖库，支持进度与取消；Forge / NeoForge 安装器待后续 JVM 运行时接入；
- **启动计划生成器**：合并 inheritsFrom 继承链（原版 + 加载器 profile），筛选 Android 平台参数、收集 classpath、展开参数占位符并记录缺失移动端图形库警告；当前只生成计划，不直接启动游戏；
- 首次启动 GPL-3.0-or-later 许可与使用须知弹层；
- **C++ 核心 JNI 复用**：将仓库 `core/crypto.cpp` 与 Android 自带的 SHA-1/MD5 摘要实现编入 `libvoxelbridge.so`，JNI 暴露 `OfflineUuid`、`Sha1FileHex`、`Sha1Hex`、`Md5Hex`；离线 UUID 与安装器/内容管理器的 SHA-1 校验优先调用现有 C++ 核心，纯 JVM 单元测试自动回退 Java 实现；

## 尚未完成（完整可玩版剩余工作）

0. **Android 运行层已接入**：已按 GPLv3 兼容方式集成 FCL 1.3.5.6 的 Android JRE 17/21/25 资产、修改版 LWJGL 3.3.3/3.4.1、GL4ES/EGL/OpenAL、libpojavexec/libfcl 原生启动库；设置页可解压 JRE，首页“开始游戏”会打开 `GameActivity` 并通过 `VMLauncher.launchJVM` 在应用进程内启动 OpenJDK。启动失败日志会显示在游戏窗口左上角并写入应用日志目录。**尚未在真机验证，因此不能确认已能进入游戏主菜单。**
   - 启动计划会识别原版使用的 LWJGL 代际：旧版使用 GLFW 的 Minecraft（如 1.21.x）走 LWJGL 3.3.3 + GL4ES，并自动注入 Caciocavallo AWT 兼容参数；
   - 最新 Minecraft 26.4.1 使用 **LWJGL SDL3 窗口层**：已集成 FCL 所基于的 zlib 许可 SDL3 Android Java 桥、libSDL3.so/libSDL2.so，并在 JVM 请求 SDL 时初始化 SDLSurface、触摸/按键转发与文本提交；SDL 渲染经 `SDL_OPENGL_LIBRARY` 指向 GL4ES。GameActivity 同时桥接 SDL 窗口焦点回调与 `messageboxShowMessageBox` 原生对话框回调，避免 SDL 错误/提示框通过 JNI 查找宿主方法失败；游戏宿主主题改为 Material3 Dark，保证 SDL 的 MaterialAlertDialog/MaterialButton 能正常加载。仍未经真机验证。
   - 版本下载页新增版本号搜索（例如输入 `1.21.4`），方便定位 Android GL4ES 推荐测试的 GLFW 版本；
   - 自动注入 Caciocavallo AWT/Swing 兼容参数，并根据原版 LWJGL 代际自动选择 3.3.3 / 3.4.1 资产。
1. **更多 C++ 核心复用**：当前已通过 NDK/JNI 复用 `core/crypto.cpp`；`core/`、`net/`、`launch/` 其余部分仍需适配 Android NDK，或继续用 Android 原生实现替换；
2. **整合包与加载器对接**：整合包实例目录、Fabric/Quilt profile 安装与启动计划生成已具备，但还需把整合包依赖的加载器/原版实例自动装配，并接入 Forge/NeoForge 安装器与隔离运行；
3. **ARM64 Java 运行时**：已内置并自动解压 JRE 17/21/25 资产（来自 FCL Android OpenJDK 构建），但尚未真机验证 JVM 25 在目标设备上的稳定性；
4. **移动端图形与输入层**：已接入 FCL 的 LWJGL 3.4.1、GL4ES、OpenAL、触摸映射鼠标、硬件键盘与软键盘字符输入；仍可能因设备 GPU/驱动、Minecraft 26.4.1 与 LWJGL 版本差异或 FCL 版本兼容性而失败；没有屏幕按键/手柄/陀螺仪等完整移动控制；
5. **实际启动游戏验证**：已接通启动计划 → JRE 解压 → JVM 参数适配 → `GameActivity` → `FCLBridge` → `VMLauncher.launchJVM`；需要真机日志验证能否完成加载进入主菜单，并补 natives 校验、多实例、令牌续期与崩溃恢复；
6. **开机皮肤、本地内容启停与更多设置项**：后续逐步对齐 Windows 最新版；
7. **真机验证**：当前环境无 Android 真机，只完成编译、APK 元数据与原生库打包检查；真实 Microsoft 登录、Modrinth/Fabric 下载和游戏启动需真机/模拟器验证。现有单元测试共 7 项（ContentManagerTest 3、LaunchPlannerTest 2、LaunchPlanSdlTest 2）全部通过。

## 构建

```bash
export JAVA_HOME='/c/Program Files/Java/jdk-17'
export ANDROID_HOME='D:/Android/sdk'
export ANDROID_SDK_ROOT='D:/Android/sdk'
export GRADLE_USER_HOME='D:/Android/.gradle'
cd android
./gradlew.bat --no-daemon assembleDebug
```

输出：`android/app/build/outputs/apk/debug/app-debug.apk`。

## 目录

- `app/src/main/java/com/voxel/launcher/`：Compose 界面、ViewModel、网络与安装器；
- `app/src/main/java/com/voxel/launcher/data/`：Mojang/Modrinth 网络层、Microsoft OAuth、Minecraft 版本安装器、内容管理器；
- `app/src/main/java/com/voxel/launcher/bridge/`：JNI 原生桥接声明；
- `app/src/main/cpp/`：NDK CMake 工程与 `libvoxelbridge.so` 骨架；
- 根目录 `LICENSE`：GNU GPL v3；本项目按 `GPL-3.0-or-later` 授权。
