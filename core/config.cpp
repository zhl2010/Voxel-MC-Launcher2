#include "config.h"

#include "fs.h"
#include "installer.h"
#include "platform/host.h"
#include "platform/os.h"
#include "vmeta.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#else
#include <cstdlib>
#endif

namespace voxel {
namespace {

#ifdef _WIN32
std::wstring KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &p)) || !p) {
        if (p) CoTaskMemFree(p);
        return std::wstring();
    }
    std::wstring s = p;
    CoTaskMemFree(p);
    return s;
}
#else
// POSIX 没有“已知文件夹”，用 XDG 规范；都取不到时退回 $HOME。
std::wstring EnvDir(const char* env, const char* fallbackSuffix) {
    if (const char* value = std::getenv(env); value && *value) {
        return Utf8ToWide(value);
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::Join(Utf8ToWide(home), Utf8ToWide(fallbackSuffix));
    }
    return std::wstring();
}
#endif

// 读整个文件（二进制），剥掉 UTF-8 BOM —— 旧版写文件时可能带 BOM，
// nlohmann 遇到 BOM 会直接抛 parse_error。
std::string ReadTextFile(const std::wstring& path) {
    // fs::ReadText 已经是一次性批量读取（按文件大小预留），比 istreambuf_iterator 快得多
    return fs::ReadText(path);
}

bool WriteTextFile(const std::wstring& path, const std::string& text) {
    std::ofstream out(fs::ToPath(path), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

// 递归复制目录（迁移旧数据用）。失败返回 false，调用方忽略即可。
bool CopyTreeShallow(const std::wstring& source, const std::wstring& target) {
    if (!fs::EnsureDir(target)) return false;
    bool ok = true;

    std::error_code ec;
    for (std::filesystem::directory_iterator it(fs::ToPath(source), ec), end; !ec && it != end;
         it.increment(ec)) {
        const std::wstring from = fs::FromPath(it->path());
        const std::wstring to = fs::Join(target, fs::FromPath(it->path().filename()));
        std::error_code entryEc;
        if (it->is_directory(entryEc)) {
            if (!CopyTreeShallow(from, to)) ok = false;
        } else if (it->is_regular_file(entryEc)) {
            if (!fs::CopyFile(from, to, true)) ok = false;
        }
    }
    return ok;
}

}  // namespace

// exe 所在目录（便携模式的根）。取不到时返回空串。
std::wstring ExeDir() {
    const std::wstring path = platform::ExePath();
    if (path.empty()) return std::wstring();
    return fs::ParentDir(path);
}

// 便携模式的用户数据目录：exe 同目录下的 "VOXEL"。
std::wstring PortableDataDir() {
    const std::wstring dir = ExeDir();
    if (dir.empty()) return std::wstring();
#if defined(__APPLE__)
    // macOS .app 是可签名只读包：不要把配置/账户/缓存写进 Resources 同级的 MacOS 目录
    if (dir.find(L".app/Contents/MacOS") != std::wstring::npos) return std::wstring();
#endif
    return fs::Join(dir, L"VOXEL");
}

// 旧便携目录叫 data；升级后整体改名为 VOXEL，避免账号和设置丢失。
static void MigrateOldPortableDir(const std::wstring& portable) {
    const std::wstring exeDir = ExeDir();
    if (exeDir.empty() || portable.empty()) return;
    const std::wstring old = fs::Join(exeDir, L"data");
    if (!fs::IsDirectory(old) || fs::Exists(portable)) return;
    fs::MoveFile(old, portable, false);
}

// 旧版把用户数据放在 %APPDATA%\Voxel Launcher；POSIX 上不存在这种旧数据，
// 这里返回 XDG 数据目录作为“exe 目录不可写”时的兜底落点。
static std::wstring LegacyUserDataDir() {
#ifdef _WIN32
    std::wstring roaming = KnownFolder(FOLDERID_RoamingAppData);
    if (roaming.empty()) return std::wstring();
    return fs::Join(roaming, L"Voxel Launcher");
#else
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::Join(Utf8ToWide(home), L"Library/Application Support/VoxelLauncher");
    }
    return std::wstring();
#else
    const std::wstring data = EnvDir("XDG_DATA_HOME", ".local/share");
    if (data.empty()) return std::wstring();
    return fs::Join(data, L"VoxelLauncher");
#endif
#endif
}

std::wstring UserDataDir() {
    // Termux / 安卓：程序装在 $PREFIX/bin，便携目录会变成 bin/VOXEL。
    // 那里虽然可写，但混在系统命令目录里既难找也会被 pkg upgrade 牵连，改用 XDG 数据目录。
    if (platform::IsTermux()) {
        const std::wstring xdg = LegacyUserDataDir();
        if (!xdg.empty() && fs::EnsureDir(xdg)) return xdg;
    }

    // 便携优先：数据跟着 exe 走，整个文件夹拷到别处就是完整的一套环境。
    //
    // 但如果 exe 目录不可写（装在 Program Files 之类），硬用会到处报错，
    // 这种情况退回 %APPDATA%，保证至少能跑起来。
    const std::wstring portable = PortableDataDir();
    if (!portable.empty()) {
        MigrateOldPortableDir(portable);
        if (fs::EnsureDir(portable)) return portable;
    }

    const std::wstring legacy = LegacyUserDataDir();
    return legacy.empty() ? L"." : legacy;
}

// 把旧 %APPDATA% 下的数据搬到便携目录。只在便携目录还没有配置文件时做一次，
// 避免每次启动都覆盖用户的新数据。
void MigrateLegacyDataIfNeeded() {
    const std::wstring portable = PortableDataDir();
    const std::wstring legacy = LegacyUserDataDir();
    if (portable.empty() || legacy.empty()) return;
    // 先把旧便携目录 data 改名，避免下面的 EnsureDir 先建出空的 VOXEL
    MigrateOldPortableDir(portable);
    if (portable == legacy) return;

    // 已经迁移过（或本来就是全新的便携环境）就跳过
    if (fs::Exists(fs::Join(portable, L"launcher-config.json"))) return;
    if (!fs::IsDirectory(legacy)) return;

    // 只搬启动器自己的东西，不碰游戏目录
    fs::EnsureDir(portable);
    const wchar_t* items[] = {L"launcher-config.json", L"account-session.json",
                              L"version-meta", L"skins", L"skin-model.txt", L"logs"};
    for (const wchar_t* item : items) {
        const std::wstring source = fs::Join(legacy, item);
        if (!fs::Exists(source)) continue;
        const std::wstring target = fs::Join(portable, item);
        if (fs::Exists(target)) continue;
        // 目录用递归复制，文件直接复制；失败就跳过该项，不影响启动
        if (fs::IsDirectory(source)) {
            CopyTreeShallow(source, target);
        } else {
            fs::CopyFile(source, target, true);
        }
    }
}

std::wstring ConfigFile() {
    return fs::Join(UserDataDir(), L"launcher-config.json");
}

nlohmann::json DefaultSettings() {
    return nlohmann::json{
        {"username", ""},
        {"version", ""},
        {"loader", "vanilla"},
        {"loaderVersion", ""},
        {"minMemory", 1024},
        {"maxMemory", 4096},
        {"windowWidth", 1280},
        {"windowHeight", 720},
        {"fullscreen", false},
        {"collapseDelay", 3},
        {"gameChinese", true},
        {"javaMode", "auto"},
        {"javaPath", ""},
        {"jvmArgs", ""},
        {"uiScale", 100},
        {"fontScale", 100},
        // ---- 壁纸 / 液态玻璃外观（浅色、深色分别保存壁纸模式、场景、背景渐变、玻璃透明度）
        {"appearanceDefaultsVersion", 2},
        {"wallpaperModeLight", "off"},
        {"wallpaperModeDark", "off"},
        {"wallpaperSceneLight", "morning"},
        {"wallpaperSceneDark", "dusk"},
        {"animationSpeed", 100},
        {"bgGradientLight", nlohmann::json::array({"", "", ""})},
        {"bgGradientDark", nlohmann::json::array({"", "", ""})},
        {"bgFollowAccent", true},
        {"glassBlur", 0},
        {"glassTint", 0},
        {"glassRefraction", 0},
        {"glassHighlight", 60},
        {"glassOpacityLight", 100},
        {"glassOpacityDark", 100},
        {"glassPerformanceMode", false},
        {"accentColor", "#eef0ea"},
        {"themeMode", "light"},
        {"gameDir", ""},
        {"proxyUrl", ""},
        {"mirrorMojang", true},
        {"mirrorFabric", true},
        {"mirrorForge", true},
        {"mirrorNeoForge", true},
        {"forceLocal", false},
        // 默认每个版本都单独隔离：mods、存档等各自独立管理
        {"isolationMode", "all"},
        {"downloadSource", ""},
        {"lastPlayed", ""}};
}

nlohmann::json MergeAllowed(const nlohmann::json& patch, const nlohmann::json& base) {
    nlohmann::json next = base;
    if (!patch.is_object()) return next;
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        // 只认默认配置里出现过的键，未知字段一律丢弃（避免老版本脏字段污染）
        if (!next.contains(it.key())) continue;
        if (it.value().is_null()) continue;
        next[it.key()] = it.value();
    }
    return next;
}

// MergeAllowed 只挡未知键和 null，挡不住"该是数字的字段被写成字符串"这类脏数据。
// 后面 get<int>() 遇到非数字会抛异常，而 LoadSettings 在启动路径上，先把类型归一化。
void CoerceTypes(nlohmann::json& settings) {
    const nlohmann::json defaults = DefaultSettings();
    for (auto it = defaults.begin(); it != defaults.end(); ++it) {
        if (!settings.contains(it.key())) continue;
        const nlohmann::json& value = settings[it.key()];
        const bool typeOk = it.value().is_number()
                                ? value.is_number()
                                : it.value().is_boolean() ? value.is_boolean()
                                : it.value().is_array() ? value.is_array()
                                                        : value.is_string();
        if (!typeOk) settings[it.key()] = it.value();
    }
}

nlohmann::json LoadSettings() {
    nlohmann::json defaults = DefaultSettings();
    const std::string raw = ReadTextFile(ConfigFile());
    if (raw.empty()) return defaults;

    nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) return defaults;

    if (!parsed.contains("settings") || !parsed["settings"].is_object()) return defaults;

    // 老配置只有布尔 versionIsolation：开过就继续全隔离，没开过就不隔离。
    // 直接丢弃会让人"升级完存档换位置"，所以先映射再合并。
    if (parsed["settings"].contains("versionIsolation") &&
        !parsed["settings"].contains("isolationMode")) {
        const bool legacy = parsed["settings"]["versionIsolation"].is_boolean()
                                ? parsed["settings"]["versionIsolation"].get<bool>()
                                : true;
        parsed["settings"]["isolationMode"] = legacy ? "all" : "off";
    }

    nlohmann::json merged = MergeAllowed(parsed["settings"], defaults);
    CoerceTypes(merged);

    // 外观迁移：旧版本没有外观版本标记时，壁纸/液态玻璃/背景色全部恢复原版默认外观
    if (!parsed["settings"].contains("appearanceDefaultsVersion")) {
        for (const char* key : {"wallpaperModeLight", "wallpaperModeDark", "wallpaperSceneLight",
                                "wallpaperSceneDark", "animationSpeed", "bgGradientLight",
                                "bgGradientDark", "bgFollowAccent", "glassBlur", "glassTint",
                                "glassRefraction", "glassHighlight", "glassOpacityLight",
                                "glassOpacityDark", "glassPerformanceMode"}) {
            merged[key] = defaults[key];
        }
        merged["appearanceDefaultsVersion"] = defaults["appearanceDefaultsVersion"];
    }

    // 与旧版一致：minMemory 必须小于 maxMemory
    if (merged["minMemory"].get<int>() >= merged["maxMemory"].get<int>()) {
        int maxMem = merged["maxMemory"].get<int>();
        merged["minMemory"] = std::max(512, maxMem - 512);
    }
    return merged;
}

// ---- PCL 风格版本隔离 ----

// 这个版本的文件夹里是不是已经有"玩家数据"了。
// 判断依据是各启动器放隔离数据的那些目录，任一命中就认为它是隔离实例。
// 刻意不认 options.txt：我们自己在隔离目录里也会写这个文件，
// 那样"先隔离跑过一次"就会把版本永久钉死成隔离，和全局设置打架。
bool VersionFolderHasData(const std::wstring& gameDir, const std::string& versionId) {
    if (versionId.empty() || !SafeVersionId(versionId)) return false;
    const std::wstring dir =
        fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(versionId));

    for (const wchar_t* name : {L"mods", L"saves", L"resourcepacks", L"shaderpacks", L"config",
                                L"logs", L"crash-reports", L"texturepacks", L"schematics"}) {
        if (fs::Exists(fs::Join(dir, name))) return true;
    }
    return false;
}

bool VersionLooksModded(const std::wstring& gameDir, const std::string& versionId) {
    if (versionId.empty() || !SafeVersionId(versionId)) return false;

    // 1) id 里带加载器关键字，够快也够准（PCL 也是先看名字）
    std::string lower = versionId;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(::tolower(c)); });
    for (const char* marker : {"fabric", "forge", "neoforge", "quilt", "optifine", "liteloader"}) {
        if (lower.find(marker) != std::string::npos) return true;
    }

    // 2) 看版本 json：带 inheritsFrom 的一定是加载器/派生实例，原版不会继承
    const std::wstring path = fs::Join(
        fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(versionId)),
        Utf8ToWide(versionId) + L".json");
    const nlohmann::json doc = nlohmann::json::parse(fs::ReadText(path), nullptr, false);
    if (!doc.is_object()) return false;
    if (!doc.value("inheritsFrom", std::string()).empty()) return true;

    // 3) mainClass / 库名里的加载器痕迹（独立化过的实例没有 inheritsFrom）
    const std::string mainClass = doc.value("mainClass", std::string());
    for (const char* marker : {"launchwrapper", "fabric", "forge", "knot", "bootstraplauncher",
                               "optifine", "quilt"}) {
        if (mainClass.find(marker) != std::string::npos) return true;
    }
    if (doc.contains("libraries") && doc["libraries"].is_array()) {
        for (const auto& library : doc["libraries"]) {
            if (!library.is_object()) continue;
            const std::string name = library.value("name", std::string());
            for (const char* marker : {"fabric-loader", "quilt-loader", "forge", "neoforge",
                                       "optifine", "liteloader"}) {
                if (name.find(marker) != std::string::npos) return true;
            }
        }
    }
    return false;
}

bool InstanceIsolated(const nlohmann::json& settings, const std::wstring& gameDir,
                      const std::string& versionId) {
    // 单版本覆盖优先（PCL 的「单独版本隔离」）
    const std::string override = vmeta::Load(versionId).isolation;
    if (override == "on") return true;
    if (override == "off") return false;

    // 外来实例（PCL / HMCL 隔离过的）目录里已经有 mods、saves、options.txt：
    // 直接按隔离算，不然后进来的存档和模组会"消失"。这条优先于全局策略。
    if (VersionFolderHasData(gameDir, versionId)) return true;

    const std::string mode = settings.value("isolationMode", std::string("modded"));
    if (mode == "off") return false;
    if (mode == "all") return true;
    return VersionLooksModded(gameDir, versionId);
}

std::wstring RuntimeDirFor(const nlohmann::json& settings, const std::wstring& gameDir,
                           const std::string& versionId) {
    if (versionId.empty() || !InstanceIsolated(settings, gameDir, versionId)) return gameDir;
    return fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(versionId));
}

bool SaveSettings(const nlohmann::json& settings) {
    const std::wstring dir = UserDataDir();
    fs::EnsureDir(dir);

    nlohmann::json root = nlohmann::json::object();
    // 保留原文件的 createdAt，避免每次保存都刷新创建时间
    const std::string raw = ReadTextFile(ConfigFile());
    if (!raw.empty()) {
        nlohmann::json old = nlohmann::json::parse(raw, nullptr, false);
        if (!old.is_discarded() && old.is_object() && old.contains("createdAt")) {
            root["createdAt"] = old["createdAt"];
        }
    }
    if (!root.contains("createdAt")) root["createdAt"] = "";  // 由前端忽略，仅为结构对齐

    root["settings"] = MergeAllowed(settings, DefaultSettings());

    const std::wstring file = ConfigFile();
    const std::wstring temp = file + L".tmp";
    if (!WriteTextFile(temp, root.dump(2))) return false;
    return fs::MoveFile(temp, file, true);
}

}  // namespace voxel
