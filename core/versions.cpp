#include "versions.h"

#include "config.h"
#include "fs.h"
#include "manifest.h"
#include "platform/host.h"
#include "util.h"
#include "vmeta.h"

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace voxel {
namespace {

// exe 目录取不到时的兜底：用户主目录。
std::wstring HomeDir() {
#ifdef _WIN32
    if (const wchar_t* profile = _wgetenv(L"USERPROFILE")) return profile;
#else
    if (const char* home = std::getenv("HOME")) return Utf8ToWide(home);
#endif
    return std::wstring();
}

bool UnsafeVersionId(const std::wstring& id) {
    if (id.empty() || id == L"." || id == L"..") return true;
    for (wchar_t ch : id) {
        if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' ||
            ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|' ||
            ch == L'\r' || ch == L'\n') {
            return true;
        }
    }
    return false;
}

// 从版本 id 反推加载器，够用就好：真正权威的信息要解析 inheritsFrom
std::string InferLoader(const std::wstring& id) {
    std::string lower = WideToUtf8(id);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(::tolower(c)); });
    if (lower.find("neoforge") != std::string::npos) return "neoforge";
    if (lower.find("liteloader") != std::string::npos) return "liteloader";
    if (lower.find("forge") != std::string::npos) return "forge";
    if (lower.find("quilt") != std::string::npos) return "quilt";
    if (lower.find("fabric") != std::string::npos) return "fabric";
    return "vanilla";
}

// 解析实例实际使用的加载器版本：优先取实例合并清单里的加载器运行库坐标（自定义实例名也能准确拿到），
// 取不到时再从实例 id 的 -<loader>- 后缀兜底。
std::string InferLoaderVersion(const nlohmann::json& manifest, const std::string& loader,
                               const std::string& id, const std::string& baseVersion) {
    if (loader.empty() || loader == "vanilla") return std::string();
    for (const char* key : {"voxelLoaderVersion", "loaderVersion"}) {
        if (manifest.contains(key) && manifest[key].is_string()) {
            const std::string value = manifest[key].get<std::string>();
            if (!value.empty()) return value;
        }
    }
    auto versionAfterPrefix = [&](const std::string& name, const std::string& prefix) -> std::string {
        if (name.rfind(prefix, 0) != 0) return std::string();
        const std::string rest = name.substr(prefix.size());
        const size_t colon = rest.find(':');
        return colon == std::string::npos ? rest : rest.substr(0, colon);
    };
    const std::string fabricPrefix = "net.fabricmc:fabric-loader:";
    const std::string quiltPrefix = "org.quiltmc:quilt-loader:";
    const std::string neoPrefix = "net.neoforged:neoforge:";
    const std::string forgePrefix = "net.minecraftforge:forge:";
    const std::string litePrefix = "com.mumfrey:liteloader:";
    if (manifest.contains("libraries") && manifest["libraries"].is_array()) {
        for (const auto& library : manifest["libraries"]) {
            if (!library.is_object() || !library.contains("name") || !library["name"].is_string()) continue;
            const std::string name = library["name"].get<std::string>();
            std::string found;
            if (loader == "fabric") found = versionAfterPrefix(name, fabricPrefix);
            else if (loader == "quilt") found = versionAfterPrefix(name, quiltPrefix);
            else if (loader == "neoforge") found = versionAfterPrefix(name, neoPrefix);
            else if (loader == "forge") found = versionAfterPrefix(name, forgePrefix);
            else if (loader == "liteloader") found = versionAfterPrefix(name, litePrefix);
            if (found.empty()) continue;
            // Forge maven 坐标把原版前缀拼进版本里（1.21.1-52.1.0），展示时去掉原版前缀
            if (loader == "forge" && !baseVersion.empty()) {
                const std::string mcPrefix = baseVersion + "-";
                if (found.rfind(mcPrefix, 0) == 0 && found.size() > mcPrefix.size()) {
                    found = found.substr(mcPrefix.size());
                }
            }
            return found;
        }
    }
    const std::string lower = [&]() {
        std::string value = id;
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char c) { return static_cast<char>(::tolower(c)); });
        return value;
    }();
    const std::string marker = "-" + loader + "-";
    const size_t pos = lower.find(marker);
    if (pos != std::string::npos && pos + marker.size() < id.size()) {
        return id.substr(pos + marker.size());
    }
    return std::string();
}
// 从 id 里剥离加载器后缀拿原版号：1.21.1-fabric-0.20.1 → 1.21.1
std::string InferBaseVersion(const std::wstring& id) {
    std::string text = WideToUtf8(id);
    const char* markers[] = {"-fabric", "-quilt", "-neoforge", "-forge"};
    for (const char* m : markers) {
        size_t pos = text.find(m);
        if (pos != std::string::npos && pos > 0) return text.substr(0, pos);
    }
    return text;
}

nlohmann::json ScanLocalVersions(const std::wstring& gameDir, const nlohmann::json& settings) {
    nlohmann::json list = nlohmann::json::array();
    const std::wstring dir = fs::Join(gameDir, L"versions");

    for (const std::wstring& name : fs::ListDirs(dir)) {
        if (UnsafeVersionId(name)) continue;

        const std::wstring jsonPath = fs::Join(fs::Join(dir, name), name + L".json");
        if (!fs::Exists(jsonPath)) continue;

        nlohmann::json manifest =
            nlohmann::json::parse(fs::ReadText(jsonPath), nullptr, false);
        if (manifest.is_discarded() || !manifest.is_object()) continue;

        std::string type = "release";
        if (manifest.value("type", std::string()) == "snapshot") type = "snapshot";

        std::string releaseTime;
        if (manifest.contains("releaseTime") && manifest["releaseTime"].is_string()) {
            releaseTime = manifest["releaseTime"].get<std::string>();
        } else if (manifest.contains("time") && manifest["time"].is_string()) {
            releaseTime = manifest["time"].get<std::string>();
        }

        const std::string scannedId = WideToUtf8(name);
        const std::string scannedBase = InferBaseVersion(name);
        const std::string scannedLoader = InferLoader(name);
        nlohmann::json entry = {
            {"id", WideToUtf8(name)},
            {"type", type},
            {"releaseTime", releaseTime.empty() ? nlohmann::json(nullptr) : nlohmann::json(releaseTime)},
            {"installed", true},
            {"local", true},
            {"baseVersion", scannedBase},
            {"loader", scannedLoader},
            {"loaderVersion", InferLoaderVersion(manifest, scannedLoader, scannedId, scannedBase)},
            {"isolated", InstanceIsolated(settings, gameDir, WideToUtf8(name))},
            {"isolation", vmeta::Load(WideToUtf8(name)).isolation},
        };

        // inheritsFrom 存在时，官方父版本号就是最可靠的依据；
        // 独立化后的实例没有 inheritsFrom，来源版本记在 voxelBase
        if (manifest.contains("inheritsFrom") && manifest["inheritsFrom"].is_string()) {
            entry["baseVersion"] = manifest["inheritsFrom"].get<std::string>();
            entry["loader"] = InferLoader(name);
        } else if (manifest.contains("voxelBase") && manifest["voxelBase"].is_string()) {
            entry["baseVersion"] = manifest["voxelBase"].get<std::string>();
            entry["loader"] = InferLoader(name);
        }
        list.push_back(entry);
    }

    // 新版在前：旧版 UI 的版本库页就是这么排的。
    // 实例的版本 json 可能只有 id/inheritsFrom/type，releaseTime 是 null，
    // 直接 value() 取字符串会抛 type_error 把整份清单带崩，这里统一兜成空串。
    auto releaseStamp = [](const nlohmann::json& entry) {
        if (!entry.contains("releaseTime") || !entry["releaseTime"].is_string()) return std::string();
        return entry["releaseTime"].get<std::string>();
    };
    std::sort(list.begin(), list.end(), [&releaseStamp](const nlohmann::json& a, const nlohmann::json& b) {
        return releaseStamp(a) > releaseStamp(b);
    });
    return list;
}

}  // namespace

std::wstring ResolveGameDir(const nlohmann::json& settings) {
    const std::string custom = settings.value("gameDir", std::string());
    if (!custom.empty()) {
        // 相对路径的效果取决于当前工作目录（双击启动与命令行启动会落在不同位置），
        // 统一转成绝对路径，行为才可预期。
        const std::wstring raw = Utf8ToWide(custom);
        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(fs::ToPath(raw), ec);
        if (!ec) return fs::FromPath(absolute);
        return raw;
    }
    // Termux 上 exe 在 $PREFIX/bin，默认目录会落进 bin/.minecraft，
    // 既不该写系统目录，也不方便备份；安卓上一律用 $HOME/.minecraft。
    if (platform::IsTermux()) {
        const std::wstring termuxHome = HomeDir();
        if (!termuxHome.empty()) return fs::Join(termuxHome, L".minecraft");
    }

    // 默认游戏目录同样是便携的：exe 同目录\.minecraft。
    //
    // 注意这里没有沿用 %APPDATA%\.minecraft：那个目录是正版启动器 / PCL / HMCL
    // 共用的，别人也在往里写，混在一起既容易互相破坏，也不方便整体备份。
    // 想用回共享目录，在设置里手动指过去即可。
    const std::wstring exeDir = ExeDir();
#if defined(__APPLE__)
    // macOS .app 包内不写游戏文件：与配置一起放 ~/Library/Application Support/VoxelLauncher/.minecraft
    if (!exeDir.empty() && exeDir.find(L".app/Contents/MacOS") != std::wstring::npos) {
        const std::wstring data = UserDataDir();
        if (!data.empty()) return fs::Join(data, L".minecraft");
    }
#endif
    if (!exeDir.empty()) return fs::Join(exeDir, L".minecraft");

    const std::wstring home = HomeDir();
    if (home.empty()) return L".minecraft";
    return fs::Join(home, L".minecraft");
}

nlohmann::json ListVersions(const nlohmann::json& settings, bool force) {
    const std::wstring gameDir = ResolveGameDir(settings);
    nlohmann::json local = ScanLocalVersions(gameDir, settings);

    std::unordered_set<std::string> installedIds;
    std::unordered_map<std::string, nlohmann::json> localById;
    for (const auto& entry : local) {
        const std::string id = entry.value("id", std::string());
        installedIds.insert(id);
        localById[id] = entry;
    }

    const GameManifest manifest = FetchGameManifest(settings, force);

    nlohmann::json official = nlohmann::json::array();
    std::unordered_set<std::string> officialIds;
    for (const auto& version : manifest.versions) {
        if (version.id.empty()) continue;
        officialIds.insert(version.id);
        nlohmann::json entry = {
            {"id", version.id},
            {"type", version.type.empty() ? "release" : version.type},
            {"releaseTime", version.releaseTime.empty() ? nlohmann::json(nullptr)
                                                        : nlohmann::json(version.releaseTime)},
            {"installed", installedIds.count(version.id) > 0},
            {"local", false},
        };
        // 已装的同名官方版本：隔离状态与自定义覆盖要从本地那份带过来，
        // 否则「已安装」列表会把它当成未隔离
        const auto hit = localById.find(version.id);
        if (hit != localById.end()) {
            entry["isolated"] = hit->second.value("isolated", false);
            entry["isolation"] = hit->second.value("isolation", std::string());
            entry["loaderVersion"] = hit->second.value("loaderVersion", std::string());
        }
        official.push_back(entry);
    }

    // 加载器实例（1.21.1-fabric-…）不会出现在官方清单里，单独排在前面；
    // 与官方同名的本地版本交给官方条目 + installed 标记，避免列表里出现两份
    nlohmann::json localOnly = nlohmann::json::array();
    for (const auto& entry : local) {
        if (officialIds.count(entry.value("id", std::string())) == 0) localOnly.push_back(entry);
    }

    nlohmann::json all = nlohmann::json::array();
    for (const auto& entry : localOnly) all.push_back(entry);
    for (const auto& entry : official) all.push_back(entry);

    return nlohmann::json{
        {"latest", {{"release", manifest.latestRelease}, {"snapshot", manifest.latestSnapshot}}},
        {"versions", all},
        {"source", manifest.source},
        {"error", manifest.error.empty() ? nlohmann::json(nullptr) : nlohmann::json(manifest.error)},
    };
}

}  // namespace voxel
