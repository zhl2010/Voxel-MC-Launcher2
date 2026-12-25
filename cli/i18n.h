// 命令行界面的中英文案。
//
// 用 X 宏集中定义：加一条文案只改一处，枚举与两张表自动同步，
// 不会出现"加了 key 忘了翻译"的空指针。
#pragma once

#include <string>

namespace voxel::cli {

enum class Lang { Zh, En };

#define VOXEL_CLI_STRINGS(X)                                                                    \
    X(AppTitle, "VOXEL 命令行启动器", "VOXEL CLI Launcher")                                     \
    X(AppTagline, "跨平台 Minecraft 启动器", "Cross-platform Minecraft launcher")               \
    X(MenuLaunch, "启动游戏", "Launch game")                                                    \
    X(MenuVersions, "版本管理", "Versions")                                                     \
    X(MenuVerify, "校验游戏文件", "Verify files")                                               \
    X(MenuAccount, "账户", "Account")                                                           \
    X(MenuContent, "模组与内容", "Content")                                                     \
    X(MenuSkin, "皮肤", "Skin")                                                                 \
    X(MenuSessions, "会话与日志", "Sessions & logs")                                            \
    X(MenuSettings, "设置", "Settings")                                                         \
    X(MenuAbout, "关于", "About")                                                               \
    X(MenuExit, "退出", "Exit")                                                                 \
    X(MenuBack, "返回", "Back")                                                                 \
    X(MenuHint, "↑↓ 选择   Enter 确认   Esc 返回   Q 退出", "↑↓ move   Enter select   Esc back   Q quit") \
    X(HintPager, "↑↓ 滚动   PgUp/PgDn 翻页   Esc 返回", "↑↓ scroll   PgUp/PgDn page   Esc back") \
    X(PressEnter, "按 Enter 继续", "Press Enter to continue")                                   \
    X(SelectPrompt, "请选择", "Select")                                                         \
    X(Yes, "是", "Yes")                                                                         \
    X(No, "否", "No")                                                                           \
    X(ConfirmTitle, "请确认", "Confirm")                                                        \
    X(InvalidChoice, "无效的选择", "Invalid choice")                                            \
    X(Cancelled, "已取消", "Cancelled")                                                         \
    X(DoneMark, "✔", "✔")                                                                       \
    X(FailMark, "✖", "✖")                                                                       \
    X(WarnMark, "⚠", "⚠")                                                                       \
    X(InfoMark, "ℹ", "ℹ")                                                                       \
    X(StatusReady, "就绪", "ready")                                                             \
    X(StatusRunning, "运行中", "running")                                                       \
    X(StatusLabel, "账户", "account")                                                           \
    X(LangLabel, "语言", "language")                                                            \
    X(ModeTui, "符号图形", "symbol UI")                                                         \
    X(ModePlain, "纯文本", "plain text")                                                        \
    X(LangZh, "中文", "Chinese")                                                                \
    X(LangEn, "English", "English")                                                             \
    X(TagInstalled, "已安装", "installed")                                                      \
    X(VersionsTitle, "版本列表", "Version list")                                                \
    X(VersionsLoading, "正在读取版本清单…", "Loading version list…")                            \
    X(VersionsEmpty, "没有可用的版本", "No versions available")                                  \
    X(VersionsInstalledEmpty, "还没有安装任何版本", "No installed versions")                     \
    X(InstalledTitle, "已安装版本", "Installed versions")                                       \
    X(OnlineTitle, "可安装的版本", "Available versions")                                        \
    X(InstallVanilla, "安装原版", "Install vanilla")                                            \
    X(InstallLoader, "安装模组加载器", "Install mod loader")                                     \
    X(DeleteVersion, "删除实例", "Delete instance")                                             \
    X(VersionSelect, "选择版本", "Choose a version")                                            \
    X(DeleteConfirm, "确认删除该实例？此操作不可撤销", "Delete this instance? This cannot be undone") \
    X(Deleted, "已删除", "Deleted")                                                             \
    X(DeleteFailed, "删除失败", "Delete failed")                                                \
    X(LoaderTitle, "选择加载器", "Choose a loader")                                             \
    X(LoaderUnavailable, "不可用", "unavailable")                                               \
    X(LoaderVersionTitle, "选择加载器版本", "Choose loader version")                             \
    X(LoaderLatest, "最新版本", "Latest")                                                       \
    X(LoaderInstalling, "正在安装加载器…", "Installing loader…")                                 \
    X(LoaderDone, "加载器安装完成", "Loader installed")                                          \
    X(LoaderAlready, "该加载器已经安装", "This loader is already installed")                      \
    X(LoaderVersionHint, "回车使用最新版本，或输入指定版本号", "Enter for latest, or type a version") \
    X(VerifyTitle, "校验游戏文件", "Verify game files")                                         \
    X(VerifyRunning, "正在校验…", "Verifying…")                                                 \
    X(VerifyOk, "文件完整，无需修补", "Files are complete")                                     \
    X(VerifyFail, "文件缺失或损坏", "Files missing or corrupt")                                 \
    X(VerifyMissing, "缺失", "missing")                                                         \
    X(VerifyCorrupt, "损坏", "corrupt")                                                         \
    X(VerifyRepaired, "已修补", "repaired")                                                     \
    X(VerifyRemaining, "未修复", "remaining")                                                   \
    X(LaunchTitle, "启动游戏", "Launch")                                                        \
    X(LaunchSelect, "选择要启动的实例", "Choose an instance")                                   \
    X(LaunchNoAccount, "当前没有账户，先创建一个离线账户", "No account yet; create an offline one") \
    X(OfflineNameLabel, "离线用户名（3-16 位字母、数字或下划线）", "Offline name (3-16 letters, digits, underscore)") \
    X(OfflineNameInvalid, "用户名不合法", "Invalid user name")                                   \
    X(LaunchPreparing, "正在准备启动…", "Preparing…")                                          \
    X(LaunchStarted, "游戏已启动", "Game started")                                              \
    X(LaunchFailed, "启动失败", "Launch failed")                                                \
    X(LaunchCancelled, "启动已取消", "Launch cancelled")                                        \
    X(LaunchBusy, "该实例已经在运行", "This instance is already running")                        \
    X(AccountTitle, "账户", "Account")                                                          \
    X(AccountCurrent, "当前账户", "Current account")                                            \
    X(AccountNone, "未登录", "Not signed in")                                                   \
    X(AccountLogin, "离线登录", "Offline sign-in")                                              \
    X(AccountLogout, "退出登录", "Sign out")                                                    \
    X(AccountLoggedOut, "已退出登录", "Signed out")                                             \
    X(AccountCreated, "离线账户已创建", "Offline account created")                              \
    X(SettingsTitle, "设置", "Settings")                                                        \
    X(SettingsGameDir, "游戏目录", "Game directory")                                            \
    X(SettingsMemory, "最大内存 (MB)", "Max memory (MB)")                                       \
    X(SettingsJava, "Java 设置", "Java")                                                        \
    X(SettingsMirror, "下载镜像", "Download mirrors")                                           \
    X(SettingsJavaMode, "选择 Java", "Java selection")                                          \
    X(SettingsJavaAuto, "自动检测", "Auto detect")                                              \
    X(SettingsJavaManual, "手动指定", "Manual path")                                            \
    X(SettingsJavaPath, "Java 路径", "Java path")                                               \
    X(SettingsMirrorHint, "回车切换，Esc 返回", "Enter toggles, Esc back")                       \
    X(SettingsSaved, "设置已保存", "Settings saved")                                            \
    X(SettingsMemoryInvalid, "内存需在 512-32768 MB 之间", "Memory must be 512-32768 MB")        \
    X(SettingsDefaultDir, "默认（exe 同级 .minecraft）", "default (exe-adjacent .minecraft)")     \
    X(SettingsSavedHint, "修改即时生效", "Changes apply immediately")                            \
    X(SessionsTitle, "会话", "Sessions")                                                        \
    X(SessionsEmpty, "当前没有运行中的游戏", "No running game")                                  \
    X(SessionKill, "结束游戏", "Kill game")                                                     \
    X(SessionKilled, "已发送结束指令", "Kill signal sent")                                      \
    X(SessionLogs, "查看运行日志", "View log")                                                   \
    X(LogsTitle, "运行日志", "Runtime log")                                                     \
    X(LogsEmpty, "暂无日志", "No log entries")                                                  \
    X(LogsPath, "完整日志目录", "Full log directory")                                           \
    X(AboutTitle, "关于", "About")                                                              \
    X(AboutPlatform, "平台", "Platform")                                                        \
    X(AboutGameDir, "游戏目录", "Game directory")                                               \
    X(AboutUserData, "用户数据", "User data")                                                   \
    X(AboutConfig, "配置文件", "Config file")                                                   \
    X(AboutJava, "Java", "Java")                                                                \
    X(AboutJavaNone, "未检测到 Java", "No Java detected")                                       \
    X(AboutMode, "界面", "Interface")                                                           \
    X(AboutArch, "架构", "Architecture")                                                        \
    X(AboutNoJavaHint, "请安装 Java 21 或以上版本后再启动游戏", "Install Java 21+ before launching") \
    X(Working, "处理中…", "Working…")                                                           \
    X(ProgressDownload, "下载", "Download")                                                     \
    X(ProgressExtract, "解压", "Extract")                                                       \
    X(ErrorGeneric, "操作失败", "Operation failed")                                             \
    X(ErrorNetwork, "网络请求失败，请检查代理或镜像设置", "Network failed; check proxy/mirror settings") \
    X(TaskDownload, "下载文件", "Downloading")                                                  \
    X(NoSelection, "没有可选项", "Nothing to choose")                                           \
    X(ContentMods, "安装模组", "Install mods")                                                  \
    X(LabelMods, "模组", "Mods")                                                                \
    X(LabelResourcePacks, "资源包", "Resource packs")                                           \
    X(LabelShaders, "光影包", "Shader packs")                                                   \
    X(ContentResourcePacks, "安装资源包", "Install resource packs")                             \
    X(ContentShaders, "安装光影包", "Install shader packs")                                     \
    X(ContentModpacks, "整合包", "Modpacks")                                                    \
    X(ContentManage, "管理已安装内容", "Manage installed content")                              \
    X(ContentTarget, "选择目标实例", "Choose target instance")                                  \
    X(SearchQuery, "搜索关键词（留空则列出热门）", "Search keyword (empty for popular)")        \
    X(SearchResults, "搜索结果", "Search results")                                              \
    X(SearchEmpty, "没有匹配的结果", "No matches")                                              \
    X(SearchFailed, "搜索失败", "Search failed")                                                \
    X(VersionPick, "选择文件版本", "Choose file version")                                       \
    X(ContentInstalled, "已安装", "Installed")                                                  \
    X(ModpackOnline, "在线安装整合包", "Install modpack online")                                \
    X(ModpackLocal, "本地导入整合包", "Import local modpack")                                   \
    X(ModpackZip, "整合包 zip 路径", "Modpack zip path")                                        \
    X(ModpackEmpty, "还没有安装整合包", "No modpacks installed")                                \
    X(ModpackDone, "整合包安装完成", "Modpack installed")                                       \
    X(ManageTitle, "已安装内容", "Installed content")                                           \
    X(ManageEmpty, "这个目录里还没有内容", "Nothing installed here yet")                        \
    X(Enable, "启用", "Enable")                                                                 \
    X(Disable, "禁用", "Disable")                                                               \
    X(Remove, "删除", "Remove")                                                                 \
    X(Removed, "已删除", "Removed")                                                             \
    X(Toggled, "状态已更新", "Status updated")                                                  \
    X(SharedScope, "公共", "shared")                                                            \
    X(InstanceScope, "实例", "instance")                                                        \
    X(AccountTypeTitle, "选择登录方式", "Choose sign-in method")                                \
    X(AccountMicrosoft, "微软正版登录", "Microsoft sign-in")                                    \
    X(AccountYggdrasil, "第三方登录（外置验证）", "Third-party sign-in (Yggdrasil)")             \
    X(MsTitle, "微软正版登录", "Microsoft sign-in")                                             \
    X(MsRequesting, "正在获取设备代码…", "Requesting device code…")                             \
    X(MsOpenUrl, "在浏览器打开", "Open in a browser")                                           \
    X(MsEnterCode, "输入下面的代码并同意授权", "Enter this code and approve")                   \
    X(MsWaitHint, "完成授权后回到这里按 Enter，等待登录结果", "After approving, press Enter here to wait for the result") \
    X(MsWaiting, "等待授权中，请勿关闭窗口…", "Waiting for authorization, keep this open…")     \
    X(MsFailed, "微软登录失败", "Microsoft sign-in failed")                                     \
    X(MsDone, "微软账户已登录", "Signed in with Microsoft")                                     \
    X(YggServer, "认证服务器地址", "Auth server URL")                                           \
    X(YggServerDefault, "https://littleskin.cn/api/yggdrasil", "https://littleskin.cn/api/yggdrasil") \
    X(YggUser, "邮箱 / 用户名", "Email / username")                                             \
    X(YggPass, "密码（输入时不回显）", "Password (hidden)")                                     \
    X(YggLogging, "正在登录外置账户…", "Signing in…")                                           \
    X(YggFailed, "外置登录失败", "Third-party sign-in failed")                                   \
    X(YggDone, "外置账户已登录", "Signed in")                                                   \
    X(YggMissing, "账号或密码为空", "Account or password is empty")                              \
    X(SkinTitle, "皮肤", "Skin")                                                                \
    X(SkinAccount, "当前账户", "Current account")                                               \
    X(SkinModel, "皮肤模型", "Skin model")                                                      \
    X(SkinModelSteve, "Steve（经典 4px 手臂）", "Steve (classic, 4px arms)")                    \
    X(SkinModelAlex, "Alex（纤细 3px 手臂）", "Alex (slim, 3px arms)")                          \
    X(SkinCustom, "自定义皮肤", "Custom skin")                                                  \
    X(SkinCustomYes, "已设置", "set")                                                           \
    X(SkinCustomNo, "未设置（使用内置默认皮肤）", "not set (built-in default)")                 \
    X(SkinPickFile, "选择皮肤文件（浏览目录）", "Choose skin file (browse)")                     \
    X(SkinInputPath, "输入皮肤文件路径", "Enter skin file path")                                \
    X(SkinRemove, "移除自定义皮肤", "Remove custom skin")                                       \
    X(SkinApplied, "皮肤已应用", "Skin applied")                                                \
    X(SkinRemoved, "已移除自定义皮肤", "Custom skin removed")                                   \
    X(SkinModelSet, "皮肤模型已切换", "Skin model updated")                                     \
    X(SkinHint, "需要 64×64 或 64×32 的 PNG，只在装了本启动器皮肤补丁的客户端里生效", "Needs a 64×64 or 64×32 PNG; visible on clients using this launcher's skin pack") \
    X(SkinNeedLogin, "请先在「账户」里登录", "Sign in from the Account page first")             \
    X(SkinInvalid, "皮肤文件无效", "Invalid skin file")                                         \
    X(PickerTitle, "选择文件", "Choose a file")                                                 \
    X(PickerParent, ".. 上级目录", ".. parent folder")                                          \
    X(PickerManual, "手动输入完整路径…", "Type a full path…")                                   \
    X(PickerHint, "Enter 进入目录 / 选中文件　Esc 取消", "Enter opens or selects　Esc cancels")  \
    X(Bye, "再见", "Bye")                                                                       \
    X(HelpTitle, "用法", "Usage")                                                               \
    X(HelpBody,                                                                                 \
      "voxel-cli [选项]\n"                                                                      \
      "  --lang zh|en          界面语言（默认中文）\n"                                          \
      "  --plain              纯文本模式（默认在非交互终端下自动启用）\n"                        \
      "  --tui                符号图形模式\n"                                                   \
      "  --list               列出全部版本后退出\n"                                             \
      "  --installed          列出已安装版本后退出\n"                                           \
      "  --install <版本>     安装原版后退出\n"                                                 \
      "  --install-loader <mc>:<loader>[:<版本>]\n"                                             \
      "  --verify <版本>      校验并修补文件后退出\n"                                           \
      "  --launch <版本>      启动游戏\n"                                                       \
      "  --account <名字>     使用离线账户\n"                                                   \
      "  --game-dir <路径>    指定游戏目录\n"                                                   \
      "  --json               与 --list/--installed 合用，输出 JSON\n"                          \
      "  --version            打印版本号\n"                                                     \
      "  --help               显示本帮助\n"                                                     \
      "  模组 / 资源包 / 光影包 / 整合包：在交互菜单的「模组与内容」里安装与管理\n"            \
      "  账户（离线 / 微软 / 外置验证）与皮肤：在交互菜单的「账户」「皮肤」里操作",           \
      "voxel-cli [options]\n"                                                                   \
      "  --lang zh|en          UI language (default Chinese)\n"                                  \
      "  --plain              plain text mode (auto when not a TTY)\n"                          \
      "  --tui                symbol UI mode\n"                                                 \
      "  --list               list all versions and exit\n"                                     \
      "  --installed          list installed versions and exit\n"                               \
      "  --install <ver>      install vanilla version and exit\n"                               \
      "  --install-loader <mc>:<loader>[:<ver>]\n"                                              \
      "  --verify <ver>       verify and repair files, then exit\n"                             \
      "  --launch <ver>       launch the game\n"                                                \
      "  --account <name>     use an offline account\n"                                         \
      "  --game-dir <path>    override game directory\n"                                        \
      "  --json               with --list/--installed, print JSON\n"                            \
      "  --version            print version\n"                                                  \
      "  --help               show this help\n"                                                 \
      "  Mods / resource packs / shaders / modpacks: use the \"Content\" entry in the menu\n"   \
      "  Accounts (offline / Microsoft / Yggdrasil) and skins: use the \"Account\" and \"Skin\" entries") \
    X(UnknownArg, "未知参数", "Unknown option")

enum class Str {
#define X(id, zh, en) id,
    VOXEL_CLI_STRINGS(X)
#undef X
    Count
};

struct StrEntry {
    const char* zh;
    const char* en;
};

inline const StrEntry* StrTable() {
    static const StrEntry table[] = {
#define X(id, zh, en) {zh, en},
        VOXEL_CLI_STRINGS(X)
#undef X
    };
    return table;
}

inline Lang& LangRef() {
    static Lang lang = Lang::Zh;  // 默认中文
    return lang;
}

inline void SetLang(Lang lang) { LangRef() = lang; }
inline Lang GetLang() { return LangRef(); }

inline const char* Tr(Str key) {
    const StrEntry& entry = StrTable()[static_cast<size_t>(key)];
    return GetLang() == Lang::Zh ? entry.zh : entry.en;
}

inline std::string Trs(Str key) { return Tr(key); }

// 把核心层（core/）里固定的中文类型标签转成当前语言。
// core 只输出这四种类型，映射表跟着 BuildPlan 的 type 字段走。
inline std::string LocalizeTypeLabel(const std::string& label) {
    if (GetLang() == Lang::Zh) return label;
    if (label == "游戏本体") return "Game core";
    if (label == "运行库") return "Libraries";
    if (label == "资源文件") return "Assets";
    if (label == "配置文件") return "Config";
    if (label == "游戏组件") return "Game files";
    return label;
}

}  // namespace voxel::cli
