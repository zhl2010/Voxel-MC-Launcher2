#include "installer.h"

#include "config.h"
#include "crypto.h"
#include "fs.h"
#include "manifest.h"
#include "proc.h"
#include "util.h"

#include "../net/http.h"

#include "platform/host.h"
#include "platform/os.h"

#ifdef _WIN32
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <unordered_map>
#include <thread>
#include <unordered_set>

namespace voxel {
namespace {

// 并发下载数。资源文件大多很小（几 KB～几十 KB），瓶颈在往返延迟而不是带宽；
// 连接复用之后单个请求约 30–50ms，32 并发能把这部分开销摊平。
constexpr int PARALLEL_DOWNLOADS = 32;

bool UnsafeIdChar(char ch) {
    return ch == '\\' || ch == '/' || ch == ':' || ch == '*' || ch == '?' || ch == '"' ||
           ch == '<' || ch == '>' || ch == '|' || ch == '\r' || ch == '\n';
}

std::wstring LowerKey(const std::wstring& text) {
    std::wstring out = text;
    for (auto& ch : out) ch = static_cast<wchar_t>(::towlower(ch));
    return out;
}

// 哈希校验缓存。
//
// 之前每次启动都把全部库 jar 按字节读一遍算 SHA-1：一个 100+ 库的实例，
// 每次启动固定多读几百 MB 磁盘，冷缓存下是秒级停顿，而这一步就在启动线程上。
//
// 这里按「路径 + 大小 + 最后修改时间」做 key 缓存校验结果：文件没动过就不再重算。
// 文件被改写后 mtime/size 必然变化，缓存自动失效，不会漏检。
std::mutex g_hashCacheMutex;      // 保护内存表 g_hashCache
std::mutex g_hashCacheDiskMutex;  // 串行化首次加载与落盘，避免多线程同时读写/覆盖记录文件
std::unordered_map<std::wstring, std::pair<uint64_t, uint64_t>> g_hashCache;  // path -> (stamp, ok)
bool g_hashCacheLoaded = false;
std::wstring g_hashCacheFile;

// 校验缓存的落盘位置。存在游戏目录下，跟着实例走。
std::wstring HashCachePath(const std::wstring& gameDir) {
    return fs::Join(gameDir, L".voxel-hashcache.json");
}

// 首次使用时从磁盘载入缓存，后续 BuildPlan 直接命中，不必重算 SHA-1。
void LoadHashCacheOnce(const std::wstring& gameDir) {
    std::lock_guard<std::mutex> diskLock(g_hashCacheDiskMutex);
    if (g_hashCacheLoaded) return;
    g_hashCacheFile = HashCachePath(gameDir);

    std::unordered_map<std::wstring, std::pair<uint64_t, uint64_t>> loaded;
    nlohmann::json doc = nlohmann::json::parse(fs::ReadText(g_hashCacheFile), nullptr, false);
    if (!doc.is_discarded() && doc.is_object()) {
        for (auto it = doc.begin(); it != doc.end(); ++it) {
            if (!it.value().is_array() || it.value().size() != 2) continue;
            const uint64_t stamp = it.value().at(0).get<uint64_t>();
            const uint64_t okv = it.value().at(1).get<uint64_t>();
            loaded[LowerKey(Utf8ToWide(it.key()))] = {stamp, okv};
        }
    }
    {
        std::lock_guard<std::mutex> dataLock(g_hashCacheMutex);
        g_hashCache.swap(loaded);
    }
    g_hashCacheLoaded = true;
}

// 把内存缓存写回磁盘。失败不影响功能，只是下次要重算。
void SaveHashCache() {
    // 先锁磁盘再锁内存，和 LoadHashCacheOnce 保持同一顺序；只写自己的 .tmp 文件并原子替换。
    std::lock_guard<std::mutex> diskLock(g_hashCacheDiskMutex);
    if (g_hashCacheFile.empty()) return;
    nlohmann::json doc = nlohmann::json::object();
    {
        std::lock_guard<std::mutex> lock(g_hashCacheMutex);
        for (const auto& entry : g_hashCache) {
            doc[WideToUtf8(entry.first)] = nlohmann::json::array({entry.second.first, entry.second.second});
        }
    }
    const std::string text = doc.dump();
    fs::WriteTextAtomic(g_hashCacheFile, text);
}

uint64_t FileStamp(const std::wstring& path, uint64_t size) {
    std::error_code ec;
    const auto written = std::filesystem::last_write_time(fs::ToPath(path), ec);
    if (ec) return 0;
    // 简单混合：size 与写入时间都参与，任一变化都会换 stamp
    return static_cast<uint64_t>(written.time_since_epoch().count()) ^ (size * 1099511628211ull);
}

bool HashMatchesCached(const std::wstring& dest, const std::string& expected) {
    // key 必须同时包含"文件路径 + 期望哈希"。
    // 只按路径缓存会把"某个哈希匹配过"误当成"任何哈希都匹配"——
    // 实测第 3 个用例（错误哈希）就是因为这个误报 true 的。
    const std::wstring key = LowerKey(dest) + L"|" + Utf8ToWide(expected);
    const uint64_t size = fs::FileSize(dest);
    const uint64_t stamp = FileStamp(dest, size);

    // 缓存里记的是"expected 与 stamp 组合下是否匹配"。stamp 相同即文件未变。
    {
        std::lock_guard<std::mutex> lock(g_hashCacheMutex);
        auto it = g_hashCache.find(key);
        if (it != g_hashCache.end() && it->second.first == stamp) {
            return it->second.second != 0;
        }
    }

    const bool ok = crypto::Sha1FileHex(dest) == expected;
    {

        std::lock_guard<std::mutex> lock(g_hashCacheMutex);
        g_hashCache[key] = {stamp, ok ? 1 : 0};
    }
    return ok;
}

// manifest 是外部输入：artifact 的 path 一旦带上 ".." 或盘符，就能把文件写到
// 游戏目录之外，形成任意位置写入。所以逐段校验，任何可疑分段整体拒绝。
bool SafeRelativeSegment(const std::string& part) {
    if (part.empty()) return false;
    if (part == "." || part == "..") return false;
    for (char ch : part) {
        if (ch == ':' || ch == '\\' || ch == '\0') return false;
        if (static_cast<unsigned char>(ch) < 0x20) return false;
    }
    return true;
}

// 返回空串表示路径非法（绝对路径、盘符、穿越），调用方必须跳过该条目。
std::wstring FromSlashPath(const std::wstring& base, const std::string& relative) {
    if (relative.empty()) return std::wstring();
    if (relative[0] == '/' || relative[0] == '\\') return std::wstring();       // 绝对路径
    if (relative.size() >= 2 && relative[1] == ':') return std::wstring();      // 盘符

    std::wstring current = base;
    size_t index = 0;
    while (index < relative.size()) {
        const size_t next = relative.find_first_of("/\\", index);
        const size_t end = next == std::string::npos ? relative.size() : next;
        const std::string part = relative.substr(index, end - index);
        if (!part.empty()) {
            if (!SafeRelativeSegment(part)) return std::wstring();
            current = fs::Join(current, Utf8ToWide(part));
        }
        if (next == std::string::npos) break;
        index = next + 1;
    }
    return current;
}

bool RuleMatches(const nlohmann::json& rule) {
    if (!rule.is_object()) return false;
    // features 是启动器声明「我开了哪些功能」。官方清单里 "--demo" 就挂在
    // is_demo_user 规则下，以前完全忽略 features，等于每次启动都带上 --demo，
    // 游戏会直接进试玩模式（主菜单只剩「开始试玩世界」）。
    // 本启动器不开启任何 feature，所以只认「要求 feature 为 false」的规则。
    if (rule.contains("features") && rule["features"].is_object()) {
        for (const auto& item : rule["features"].items()) {
            if (item.value().is_boolean() && item.value().get<bool>()) return false;
        }
    }
    if (!rule.contains("os") || !rule["os"].is_object()) return true;
    const nlohmann::json& os = rule["os"];
    const std::string name = os.value("name", std::string());
    if (!name.empty() && name != "windows") return false;
    const std::string arch = os.value("arch", std::string());
    if (!arch.empty() && arch != "x64") return false;
    if (os.contains("version") && os["version"].is_string()) {
        // "^10." 这类规则：只比较主版本号，Win10/11 都算满足
        const std::string version = os["version"].get<std::string>();
        size_t index = 0;
        while (index < version.size() && !isdigit(static_cast<unsigned char>(version[index]))) ++index;
        int required = 0;
        while (index < version.size() && isdigit(static_cast<unsigned char>(version[index]))) {
            required = required * 10 + (version[index] - '0');
            ++index;
        }
        if (required > 0 && required > 10) return false;
    }
    return true;
}

bool RulesAllow(const nlohmann::json& rules) {
    if (!rules.is_array() || rules.empty()) return true;
    bool allowed = false;
    for (const auto& rule : rules) {
        if (!RuleMatches(rule)) continue;
        allowed = rule.value("action", std::string("allow")) == "allow";
    }
    return allowed;
}

struct ArtifactRef {
    std::string path;
    std::string url;
    std::string sha1;
    uint64_t size = 0;
    bool valid = false;
};

ArtifactRef ReadArtifact(const nlohmann::json& node) {
    ArtifactRef artifact;
    if (!node.is_object()) return artifact;
    // path 只对 libraries 有意义；downloads.client 不带 path，不能因此判 invalid，
    // 否则客户端 jar 永远不会被下载，启动时直接崩（javaw 还会把错误吞掉）。
    if (node.contains("path") && node["path"].is_string()) {
        artifact.path = node["path"].get<std::string>();
    }
    artifact.url = node.value("url", std::string());
    artifact.sha1 = node.value("sha1", std::string());
    artifact.size = node.value("size", static_cast<uint64_t>(0));
    artifact.valid = !artifact.url.empty();
    return artifact;
}

ArtifactRef GuessArtifact(const std::string& name) {
    // group:artifact:version[:classifier] → libraries/group/path/artifact/version/...
    ArtifactRef artifact;
    std::vector<std::string> parts;
    std::string token;
    for (char ch : name) {
        if (ch == ':') {
            parts.push_back(token);
            token.clear();
        } else {
            token.push_back(ch);
        }
    }
    parts.push_back(token);
    if (parts.size() < 3) return artifact;

    std::string relative;
    for (size_t i = 0; i < parts[0].size(); ++i) {
        char ch = parts[0][i];
        relative.push_back(ch == '.' ? '/' : ch);
    }
    const std::string file = parts[1] + "-" + parts[2] +
                             (parts.size() > 3 ? "-" + parts[3] : "") + ".jar";
    artifact.path = relative + "/" + parts[1] + "/" + parts[2] + "/" + file;
    artifact.valid = true;  // 没有 URL，只能检查本地是否存在
    return artifact;
}

// aarch64 要把 natives 换成 *-arm64（natives-linux-arm64 / natives-windows-arm64），
// 但只有 LWJGL 3.3.0 起才发布这份原生库。更早的（1.18.x 及以前是 3.2.x，再早是 LWJGL 2）
// 在 arm64 上没有可用实现，只能明确报出来。
bool LwjglProvidesArm64(const std::string& name) {
    if (name.rfind("org.lwjgl:", 0) != 0) return false;
    std::vector<std::string> parts;
    std::string token;
    for (char ch : name) {
        if (ch == ':') {
            parts.push_back(token);
            token.clear();
        } else {
            token.push_back(ch);
        }
    }
    parts.push_back(token);
    if (parts.size() < 3) return false;

    int major = 0;
    int minor = 0;
    int field = 0;
    for (char ch : parts[2]) {
        if (ch == '.') {
            ++field;
            continue;
        }
        if (ch < '0' || ch > '9') break;
        if (field == 0) {
            major = major * 10 + (ch - '0');
        } else if (field == 1) {
            minor = minor * 10 + (ch - '0');
        } else {
            break;
        }
    }
    return major > 3 || (major == 3 && minor >= 3);
}

class PlanBuilder {
  public:
    PlanBuilder(VersionPlan& plan) : plan_(plan) {}

    void AddFile(const std::string& type, const std::wstring& dest, const std::string& url,
                 const std::string& sha1, uint64_t size, bool checkHash) {
        const std::wstring key = LowerKey(dest);
        if (!seen_.insert(key).second) return;

        PlanItem item;
        item.dest = dest;
        item.url = Utf8ToWide(url);
        item.sha1 = sha1;
        item.size = size;
        item.type = type;
        item.checkHash = checkHash;

        // 每个启动都要检查几千个资源对象：用一次 FileSize 同时判断是否存在与尺寸，
        // 避免 Exists + FileSize 两次磁盘元数据往返（机械盘/杀软扫描下差距很明显）。
        const uint64_t actualSize = fs::FileSize(dest);
        const bool exists = actualSize > 0 || (size == 0 && fs::Exists(dest));
        if (exists) {
            const bool sizeOk = size == 0 || actualSize == size;
            bool hashOk = true;
            if (checkHash && !sha1.empty() && sizeOk) {
                hashOk = HashMatchesCached(dest, sha1);
            }
            if (sizeOk && hashOk) {
                ++plan_.present;
                return;
            }
            // 尺寸/哈希不符的文件在磁盘上留着只会让下次启动继续跳过，直接重下
            ++plan_.corrupt;
        } else {
            ++plan_.missing;
        }

        if (item.url.empty()) {
            // 没有下载地址：只能报缺失，不能凭空生成
            plan_.notes.push_back(L"缺少下载地址，无法修复：" + dest);
            return;
        }
        plan_.downloads.push_back(item);
        plan_.totalBytes += size;
    }

  private:
    VersionPlan& plan_;
    std::unordered_set<std::wstring> seen_;
};

// group:artifact:version[:classifier] → group:artifact[:classifier]
// 用于判断父版本与加载器是否在抢同一个 artifact（只差版本号）。
std::string LibraryArtifactKey(const std::string& name) {
    std::vector<std::string> parts;
    std::string token;
    for (char ch : name) {
        if (ch == ':') {
            parts.push_back(token);
            token.clear();
        } else {
            token.push_back(ch);
        }
    }
    parts.push_back(token);
    if (parts.size() < 3) return std::string();
    std::string key = parts[0] + ":" + parts[1];
    if (parts.size() > 3) key += ":" + parts[3];
    return key;
}

nlohmann::json MergeVersionJson(const nlohmann::json& parent, const nlohmann::json& child) {
    nlohmann::json merged = parent;
    for (auto it = child.begin(); it != child.end(); ++it) {
        merged[it.key()] = it.value();
    }
    merged["id"] = child.value("id", parent.value("id", std::string()));

    nlohmann::json libraries = nlohmann::json::array();
    // 子版本（加载器）对同一 artifact 的要求更新：例如 1.7.10 自带 guava 15.0，
    // Forge 要求 17.0。类路径先到先得，留着旧版本会让 Forge 抛
    // NoSuchMethodError（CharSource.readLines），所以父版本里被 child 覆盖的条目要丢掉。
    std::unordered_set<std::string> childKeys;
    if (child.contains("libraries") && child["libraries"].is_array()) {
        for (const auto& entry : child["libraries"]) {
            if (!entry.is_object()) continue;
            const std::string key = LibraryArtifactKey(entry.value("name", std::string()));
            if (!key.empty()) childKeys.insert(key);
        }
    }
    if (parent.contains("libraries") && parent["libraries"].is_array()) {
        for (const auto& entry : parent["libraries"]) {
            if (entry.is_object()) {
                const std::string key = LibraryArtifactKey(entry.value("name", std::string()));
                if (!key.empty() && childKeys.count(key)) continue;
            }
            libraries.push_back(entry);
        }
    }
    if (child.contains("libraries") && child["libraries"].is_array()) {
        for (const auto& entry : child["libraries"]) libraries.push_back(entry);
    }
    merged["libraries"] = libraries;

    if (parent.contains("arguments") && child.contains("arguments")) {
        nlohmann::json arguments = child["arguments"];
        for (const char* key : {"game", "jvm"}) {
            nlohmann::json list = nlohmann::json::array();
            if (parent["arguments"].contains(key) && parent["arguments"][key].is_array()) {
                for (const auto& entry : parent["arguments"][key]) list.push_back(entry);
            }
            if (child["arguments"].contains(key) && child["arguments"][key].is_array()) {
                for (const auto& entry : child["arguments"][key]) list.push_back(entry);
            }
            arguments[key] = list;
        }
        merged["arguments"] = arguments;
    }
    if (!child.contains("minecraftArguments") && parent.contains("minecraftArguments")) {
        merged["minecraftArguments"] = parent["minecraftArguments"];
    }
    if (!child.contains("assetIndex") && parent.contains("assetIndex")) {
        merged["assetIndex"] = parent["assetIndex"];
    }
    if (!child.contains("assets") && parent.contains("assets")) merged["assets"] = parent["assets"];
    if (!child.contains("javaVersion") && parent.contains("javaVersion")) {
        merged["javaVersion"] = parent["javaVersion"];
    }
    if (!child.contains("downloads") && parent.contains("downloads")) {
        merged["downloads"] = parent["downloads"];
    } else if (child.contains("downloads") && parent.contains("downloads") &&
               child["downloads"].is_object() && parent["downloads"].is_object()) {
        nlohmann::json downloads = parent["downloads"];
        for (auto it = child["downloads"].begin(); it != child["downloads"].end(); ++it) {
            downloads[it.key()] = it.value();
        }
        merged["downloads"] = downloads;
    }
    merged.erase("inheritsFrom");
    return merged;
}

bool LoadVersionJsonFromDisk(const std::wstring& gameDir, const std::string& id,
                             nlohmann::json& out) {
    const std::wstring path =
        fs::Join(fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(id)), Utf8ToWide(id) + L".json");
    const std::string raw = fs::ReadText(path);
    if (raw.empty()) return false;
    out = nlohmann::json::parse(raw, nullptr, false);
    return !out.is_discarded() && out.is_object();
}

// 找资产索引文件；assetIndex.id 是索引文件名（如 35），不是版本号
bool ReadAssetIndex(const ResolvedVersion& version, const std::wstring& gameDir, nlohmann::json& out) {
    const nlohmann::json& manifest = version.manifest;
    if (!manifest.contains("assetIndex") || !manifest["assetIndex"].is_object()) return false;
    const nlohmann::json& index = manifest["assetIndex"];
    const std::string id = index.value("id", std::string());
    if (id.empty()) return false;
    const std::wstring path = fs::Join(fs::Join(gameDir, L"assets"), fs::Join(L"indexes", Utf8ToWide(id) + L".json"));
    const std::string raw = fs::ReadText(path);
    if (raw.empty()) return false;
    out = nlohmann::json::parse(raw, nullptr, false);
    return !out.is_discarded() && out.is_object();
}

std::wstring NativesDir(const std::wstring& gameDir, const std::string& id) {
    return fs::Join(fs::Join(gameDir, L"bin"), Utf8ToWide(id));
}

bool CopyFlat(const std::wstring& sourceDir, const std::wstring& targetDir) {
    bool ok = true;
    for (const std::wstring& file : fs::ListFiles(sourceDir, true)) {
        const std::wstring lower = LowerKey(file);
        if (lower.find(L"\\meta-inf\\") != std::wstring::npos ||
            lower.find(L"/meta-inf/") != std::wstring::npos) {
            continue;
        }
        const std::wstring name = fs::BaseName(file);
        if (name.rfind(L".natives-", 0) == 0) continue;
        const std::wstring dest = fs::Join(targetDir, name);
        if (!fs::CopyFile(file, dest, true)) {
            // 已存在的同名 dll 直接覆盖（可能是旧版本残留）
            if (!fs::CopyFile(file, dest, false)) ok = false;
        }
    }
    return ok;
}

}  // namespace

// 系统自带 bsdtar 的完整路径（Windows）；POSIX 直接交给 PATH 里的 tar。
std::wstring TarExe() {
#ifdef _WIN32
    wchar_t systemDir[MAX_PATH]{};
    if (GetSystemDirectoryW(systemDir, MAX_PATH) > 0) {
        const std::wstring candidate = fs::Join(systemDir, L"tar.exe");
        if (fs::Exists(candidate)) return candidate;
    }
    return L"tar.exe";
#else
    return L"tar";
#endif
}

bool SafeVersionId(const std::string& id) {
    if (id.empty() || id == "." || id == "..") return false;
    for (char ch : id) {
        if (UnsafeIdChar(ch)) return false;
    }
    return true;
}

bool RulesAllowJson(const nlohmann::json& rules) { return RulesAllow(rules); }

ResolvedVersion ResolveVersion(const std::wstring& gameDir, const nlohmann::json& settings,
                               const std::string& id, std::wstring* error) {
    ResolvedVersion result;
    result.id = id;
    result.versionDir = fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(id));

    if (!SafeVersionId(id)) {
        if (error) *error = L"版本 id 非法：" + Utf8ToWide(id);
        return result;
    }

    std::vector<VersionLevel> chain;  // 叶子在前
    std::unordered_set<std::string> seen;
    std::string current = id;

    while (!current.empty()) {
        if (seen.count(current)) {
            if (error) *error = L"版本 " + Utf8ToWide(current) + L" 的 inheritsFrom 存在循环";
            return ResolvedVersion{};
        }
        seen.insert(current);

        nlohmann::json json;
        bool local = LoadVersionJsonFromDisk(gameDir, current, json);
        if (!local) {
            // 本地没有（典型是 Fabric/Forge 实例的原版父版本），按需联网取一份
            std::wstring netError;
            json = FetchVersionJson(settings, current, &netError);
            if (json.is_null() || json.empty()) {
                if (error) {
                    *error = L"无法解析版本 " + Utf8ToWide(id) + L"：缺少父版本 " +
                             Utf8ToWide(current) +
                             (netError.empty() ? L"" : L"（" + netError + L"）");
                }
                return ResolvedVersion{};
            }
            local = false;
        }

        VersionLevel level;
        level.id = current;
        level.json = json;
        level.local = local;
        chain.push_back(level);

        current = json.value("inheritsFrom", std::string());
    }

    // 父版本在前，逐层合并
    nlohmann::json merged;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        merged = merged.is_null() || merged.empty() ? it->json : MergeVersionJson(merged, it->json);
        result.levels.push_back(*it);
    }
    std::reverse(result.levels.begin(), result.levels.end());

    merged["id"] = id;
    result.manifest = merged;

    // 客户端 jar 属于"提供 downloads.client 的最底层"，也就是原版那一层
    result.jarId = id;
    for (const auto& level : result.levels) {
        if (level.json.contains("downloads") && level.json["downloads"].is_object() &&
            level.json["downloads"].contains("client")) {
            result.jarId = level.id;
            break;
        }
    }
    if (result.manifest.contains("jar") && result.manifest["jar"].is_string()) {
        result.jarId = result.manifest["jar"].get<std::string>();
    }

    result.javaMajor = 8;
    if (merged.contains("javaVersion") && merged["javaVersion"].is_object()) {
        result.javaMajor = merged["javaVersion"].value("majorVersion", 8);
    }
    return result;
}

VersionPlan BuildPlan(const ResolvedVersion& version, const nlohmann::json& settings,
                      const std::wstring& gameDir, bool verifyHashes, bool includeAssets) {
    (void)settings;
    // 首次进来时载入哈希缓存：命中就不必把库文件重新读一遍算 SHA-1
    LoadHashCacheOnce(gameDir);
    VersionPlan plan;
    PlanBuilder builder(plan);

    // 1. 各层版本的客户端 jar
    for (const auto& level : version.levels) {
        if (!level.json.contains("downloads") || !level.json["downloads"].is_object()) continue;
        if (!level.json["downloads"].contains("client")) continue;
        const ArtifactRef client = ReadArtifact(level.json["downloads"]["client"]);
        if (!client.valid) continue;
        const std::wstring dest =
            fs::Join(fs::Join(gameDir, L"versions"), fs::Join(Utf8ToWide(level.id),
                                                              Utf8ToWide(level.id) + L".jar"));
        builder.AddFile("游戏本体", dest, client.url, client.sha1, client.size, verifyHashes);
    }

    // 2. 运行库（规则过滤 + natives 分类器）
#ifdef _WIN32
    std::string nativeKey = "windows";
#elif defined(__APPLE__)
    std::string nativeKey = "osx";
#else
    std::string nativeKey = "linux";
#endif
    // aarch64（Windows ARM64 / Linux ARM64、树莓派等）不能装 x64 的 natives，
    // 否则启动就是 UnsatisfiedLinkError: no lwjgl in java.library.path。
    // Mojang 清单里只有 x64 分类器，所以要改成 natives-linux-arm64 / natives-windows-arm64
    // 并自己按 maven 坐标去仓库找。macOS 桌面版暂不提供，不参与该分支。
#if defined(__APPLE__)
    const bool nativeArm64 = false;
#else
    const bool nativeArm64 = platform::kHostArm64;
#endif
    if (version.manifest.contains("libraries") && version.manifest["libraries"].is_array()) {
        for (const auto& library : version.manifest["libraries"]) {
            if (!library.is_object()) continue;
            if (library.contains("rules") && !RulesAllow(library["rules"])) continue;

            const std::string name = library.value("name", std::string());
            const nlohmann::json downloads =
                library.contains("downloads") ? library["downloads"] : nlohmann::json::object();

            bool plannedArtifact = false;
            if (downloads.is_object() && downloads.contains("artifact")) {
                const ArtifactRef artifact = ReadArtifact(downloads["artifact"]);
                if (artifact.valid) {
                    const std::wstring dest =
                        FromSlashPath(fs::Join(gameDir, L"libraries"), artifact.path);
                    if (!dest.empty()) {
                        builder.AddFile("运行库", dest, artifact.url, artifact.sha1, artifact.size,
                                        verifyHashes);
                        plannedArtifact = true;
                    }
                }
            }

            if (library.contains("natives") && library["natives"].is_object() &&
                library["natives"].contains(nativeKey)) {
                std::string key = library["natives"][nativeKey].get<std::string>();
                const std::string archToken = "${arch}";
                const size_t pos = key.find(archToken);
                if (pos != std::string::npos) {
                    if (nativeArm64) {
                        // 带 ${arch} 的都是 LWJGL 2（1.12.2 及更早），从来没发布过 arm64 构建
                        plan.notes.push_back(L"该版本的 natives 只有 x86 构建，aarch64 上无法启动：" +
                                             Utf8ToWide(name));
                        key.clear();
                    } else {
                        key.replace(pos, archToken.size(), "64");
                    }
                }
                // aarch64：natives-linux / natives-windows → 追加 -arm64
                if (nativeArm64 && !key.empty()) {
                    if (LwjglProvidesArm64(name)) {
                        key += "-arm64";
                    } else {
                        plan.notes.push_back(L"该版本依赖的 " + Utf8ToWide(name) +
                                             L" 没有 aarch64 原生库，需要 1.19 及以上");
                        key.clear();
                    }
                }

                ArtifactRef native;
                if (!key.empty() && downloads.is_object() &&
                    downloads.contains("classifiers") &&
                    downloads["classifiers"].is_object() &&
                    downloads["classifiers"].contains(key)) {
                    native = ReadArtifact(downloads["classifiers"][key]);
                }
                // 清单里没有 arm64 分类器（Mojang 只发 x64 的），按 maven 坐标自己补下载地址。
                // LWJGL 从 3.3.0 起才发布 natives-*-arm64，更老的版本会下载失败，
                // 报错里能看到缺的是哪个包，不会静默跳过。
                if (!native.valid && nativeArm64 && !key.empty()) {
                    native = GuessArtifact(name + ":" + key);
                    if (native.valid) {
                        native.url = "https://repo1.maven.org/maven2/" + native.path;
                    }
                }
                if (native.valid) {
                    const std::wstring dest =
                        FromSlashPath(fs::Join(gameDir, L"libraries"), native.path);
                    if (!dest.empty()) {
                        builder.AddFile("运行库", dest, native.url, native.sha1, native.size,
                                        verifyHashes);
                        plan.nativeJars.push_back(dest);
                    }
                } else {
                    plan.notes.push_back(L"无法定位 native 包：" + Utf8ToWide(name));
                }
            }

            if (!plannedArtifact && !name.empty() && !library.contains("natives")) {
                // Fabric 的 profile JSON 不带 downloads 块，库条目只有 name + url（maven 根）
                // + 可选 sha1/size：按 maven 坐标布局拼出下载地址。
                // 老版本 Forge（≤1.12.2）的条目常常连 url 都不写，它们都在 Mojang 官方
                // maven 上；不补默认值就会退化成"只检查本地"，缺库时无法下载，启动即崩。
                const ArtifactRef guessed = GuessArtifact(name);
                if (guessed.valid) {
                    const std::wstring dest =
                        FromSlashPath(fs::Join(gameDir, L"libraries"), guessed.path);
                    if (!dest.empty()) {
                        std::string mavenRoot = library.value("url", std::string());
                        if (mavenRoot.empty()) mavenRoot = "https://libraries.minecraft.net/";
                        if (mavenRoot.back() != '/') mavenRoot.push_back('/');
                        builder.AddFile("运行库", dest, mavenRoot + guessed.path,
                                        library.value("sha1", std::string()),
                                        library.value("size", uint64_t{0}), verifyHashes);
                    }
                }
            }
        }
    }

    // 3. 资源索引本身
    if (version.manifest.contains("assetIndex") && version.manifest["assetIndex"].is_object()) {
        const nlohmann::json& index = version.manifest["assetIndex"];
        const std::string indexId = index.value("id", std::string());
        if (!indexId.empty()) {
            const std::wstring dest = fs::Join(fs::Join(gameDir, L"assets"),
                                               fs::Join(L"indexes", Utf8ToWide(indexId) + L".json"));
            builder.AddFile("配置文件", dest, index.value("url", std::string()),
                            index.value("sha1", std::string()), index.value("size", uint64_t{0}),
                            verifyHashes);
        }
    }

    // 4. 日志配置（log4j2.xml），没有它现代版本会刷红字警告
    if (version.manifest.contains("logging") && version.manifest["logging"].is_object() &&
        version.manifest["logging"].contains("client") &&
        version.manifest["logging"]["client"].is_object() &&
        version.manifest["logging"]["client"].contains("file")) {
        const nlohmann::json& file = version.manifest["logging"]["client"]["file"];
        const std::string fileId = file.value("id", std::string());
        if (!fileId.empty()) {
            const std::wstring dest = fs::Join(fs::Join(gameDir, L"assets"),
                                               fs::Join(L"log_configs", Utf8ToWide(fileId)));
            builder.AddFile("配置文件", dest, file.value("url", std::string()),
                            file.value("sha1", std::string()), file.value("size", uint64_t{0}),
                            verifyHashes);
        }
    }

    // 5. 资源对象（依赖索引已在本地）
    if (includeAssets) {
        nlohmann::json index;
        if (ReadAssetIndex(version, gameDir, index)) {
            // 1.6 之前的索引带 map_to_resources：游戏读的是 resources/<原文件名>，
            // 只往 objects 里塞 hash 文件等于没有资源（没声音、没语言文件）。
            const bool legacyResources = index.value("map_to_resources", false);
            if (legacyResources) {
                plan.notes.push_back(L"该版本使用旧版资源目录（pre-1.6），按 resources/<文件名> 安装");
            }
            if (index.contains("objects") && index["objects"].is_object()) {
                const std::wstring objectsRoot = fs::Join(fs::Join(gameDir, L"assets"), L"objects");
                // 旧版游戏的资源目录跟着运行目录走：隔离时在 versions/<id>/resources
                const bool isolation = InstanceIsolated(settings, gameDir, version.id);
                const std::wstring legacyRoot = fs::Join(
                    isolation ? fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(version.id))
                              : gameDir,
                    L"resources");
                for (auto it = index["objects"].begin(); it != index["objects"].end(); ++it) {
                    const nlohmann::json& object = it.value();
                    const std::string hash = object.value("hash", std::string());
                    if (hash.size() < 4) continue;
                    // hash 直接拼进本地路径和下载 URL：只认 hex 字符，
                    // 别让索引里的 "../"、盘符之类内容写穿目录
                    bool hexOk = true;
                    for (char ch : hash) {
                        const bool digit = ch >= '0' && ch <= '9';
                        const bool alpha = (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
                        if (!digit && !alpha) {
                            hexOk = false;
                            break;
                        }
                    }
                    if (!hexOk) continue;
                    const std::string prefix = hash.substr(0, 2);
                    const std::string url =
                        "https://resources.download.minecraft.net/" + prefix + "/" + hash;
                    if (legacyResources) {
                        // 键就是原始相对路径，例如 sound/step/grass1.ogg
                        const std::string name = it.key();
                        if (name.empty() || name.find("..") != std::string::npos) continue;
                        std::wstring relative = Utf8ToWide(name);
                        std::replace(relative.begin(), relative.end(), L'/', L'\\');
                        const std::wstring dest = fs::Join(legacyRoot, relative);
                        builder.AddFile("资源文件", dest, url, std::string(),
                                        object.value("size", uint64_t{0}), false);
                        continue;
                    }
                    const std::wstring dest = fs::Join(fs::Join(objectsRoot, Utf8ToWide(prefix)),
                                                       Utf8ToWide(hash));
                    // 资源文件以 hash 命名，尺寸命中就够了；再对 5000+ 文件做 SHA1 会让每次启动多花几秒
                    builder.AddFile("资源文件", dest, url, std::string(),
                                    object.value("size", uint64_t{0}), false);
                }
            }
        } else {
            plan.notes.push_back(L"资源索引缺失，无法检查 assets");
        }
    }

    return plan;
}

bool DownloadPlan(const VersionPlan& plan, const nlohmann::json& settings,
                  std::atomic<bool>* cancel, const ProgressFn& progress, std::wstring* error,
                  double percentBase = 0.0, double percentSpan = 99.0) {
    // 一次安装会分几轮下载（核心文件、资源对象、二次修补），每轮都从 0% 起报会让
    // 进度条来回跳，看着像卡住。所以每轮只占用 [percentBase, percentBase + percentSpan]
    // 这一段，整体单调前进。
    const double percentEnd = std::min(99.0, percentBase + percentSpan);
    if (plan.downloads.empty()) {
        if (progress) {
            progress(nlohmann::json{{"stage", "download"}, {"percent", percentEnd},
                                    {"finished", true},
                                    {"overallTotalBytes", 0}, {"overallDownloadedBytes", 0},
                                    {"overallTotalFiles", 0}, {"overallDownloadedFiles", 0}});
        }
        return true;
    }

    const int totalFiles = static_cast<int>(plan.downloads.size());
    const uint64_t totalBytes = plan.totalBytes;

    // 类型标签取字节数最多的那一类，UI 上显示"正在下载 运行库"更具体
    std::string dominantType;
    {
        std::map<std::string, uint64_t> bytesByType;
        for (const auto& item : plan.downloads) bytesByType[item.type] += item.size;
        uint64_t best = 0;
        for (const auto& entry : bytesByType) {
            if (entry.second > best) {
                best = entry.second;
                dominantType = entry.first;
            }
        }
        if (bytesByType.size() > 1) dominantType = "游戏组件";
    }

    struct Shared {
        std::atomic<size_t> next{0};
        std::atomic<uint64_t> bytes{0};
        std::atomic<int> waiting{0};
        std::atomic<int> done{0};
        std::atomic<bool> failed{false};
        std::mutex errorMutex;
        std::wstring error;
    } shared;

    auto recordError = [&shared](const std::wstring& message) {
        std::lock_guard<std::mutex> lock(shared.errorMutex);
        if (shared.error.empty()) shared.error = message;
        shared.failed = true;
    };

    const int workerCount =
        std::min<int>(PARALLEL_DOWNLOADS, static_cast<int>(plan.downloads.size()));
    std::vector<std::thread> workers;
    for (int index = 0; index < workerCount; ++index) {
        workers.emplace_back([&]() {
            for (;;) {
                if (shared.failed.load()) return;
                if (cancel && cancel->load()) {
                    recordError(L"已取消");
                    return;
                }
                const size_t taskIndex = shared.next.fetch_add(1);
                if (taskIndex >= plan.downloads.size()) return;

                const PlanItem& item = plan.downloads[taskIndex];
                std::wstring localError;
                // 资源文件动辄几千个小文件，32 并发下偶发的 DNS/连接抖动（如 12007）
                // 不该把整批下载作废：单文件重试两次再判失败。
                bool ok = false;
                for (int attempt = 0; attempt < 3 && !ok; ++attempt) {
                    if (cancel && cancel->load()) break;
                    localError.clear();
                    ok = net::GetFile(
                        item.url, item.dest, settings, &localError,
                        [&shared](uint64_t bytes) {
                            if (bytes == UINT64_MAX) { shared.waiting.fetch_add(1); return; }
                            if (bytes == UINT64_MAX - 1) { shared.waiting.fetch_sub(1); return; }
                            shared.bytes.fetch_add(bytes);
                        },
                        cancel, /*reportWaiting=*/true);
                    if (!ok && attempt < 2) platform::SleepMs(150 * (attempt + 1));
                }
                if (!ok) {
                    const std::wstring message =
                        L"下载失败：" + fs::BaseName(item.dest) +
                        (localError.empty() ? L"" : L"（" + localError + L"）");
                    recordError(message);
                    return;
                }

                if (item.checkHash && !item.sha1.empty()) {
                    const std::string actual = crypto::Sha1FileHex(item.dest);
                    if (actual != item.sha1) {
                        fs::DeleteTree(item.dest);
                        recordError(L"文件校验失败：" + fs::BaseName(item.dest));
                        return;
                    }
                }
                shared.done.fetch_add(1);
            }
        });
    }

    const uint64_t started = platform::NowMs();
    uint64_t lastTick = started;
    uint64_t lastBytes = 0;
    for (;;) {
        const bool finished = shared.done.load() >= totalFiles;
        const bool failed = shared.failed.load();
        const uint64_t now = platform::NowMs();

        if (progress && now - lastTick >= 100) {
            const uint64_t bytes = shared.bytes.load();
            const uint64_t deltaBytes = bytes - lastBytes;
            const uint32_t deltaMs = static_cast<uint32_t>(now - lastTick);
            const double speed = deltaMs > 0 ? (deltaBytes * 1000.0 / deltaMs) : 0.0;
            const double percent =
                totalBytes > 0
                    ? percentBase + std::min(1.0, bytes / static_cast<double>(totalBytes)) * percentSpan
                    : percentEnd;
            progress(nlohmann::json{
                {"stage", "download"},
                {"waitingForSharedFile", shared.waiting.load() > 0},
                {"percent", percent},
                {"typeLabel", dominantType},
                {"downloadedBytes", bytes},
                {"totalBytes", totalBytes},
                {"overallDownloadedBytes", bytes},
                {"overallTotalBytes", totalBytes},
                {"overallDownloadedFiles", shared.done.load()},
                {"overallTotalFiles", totalFiles},
                {"speed", static_cast<uint64_t>(speed)},
                {"finished", false},
            });
            lastTick = now;
            lastBytes = bytes;
        }

        if (failed) break;
        if (finished) break;
        if (cancel && cancel->load()) {
            recordError(L"已取消");
            break;
        }
        platform::SleepMs(50);
    }

    for (auto& worker : workers) worker.join();

    if (shared.failed.load()) {
        if (error) *error = shared.error.empty() ? L"下载中断" : shared.error;
        return false;
    }

    if (progress) {
        const uint64_t bytes = shared.bytes.load();
        progress(nlohmann::json{
            {"stage", "download"},
            {"percent", percentEnd},
            {"typeLabel", dominantType},
            {"downloadedBytes", bytes},
            {"totalBytes", totalBytes},
            {"overallDownloadedBytes", bytes},
            {"overallTotalBytes", totalBytes},
            {"overallDownloadedFiles", totalFiles},
            {"overallTotalFiles", totalFiles},
            {"speed", 0},
            {"finished", true},
        });
    }
    return true;
}

bool ExtractNatives(const VersionPlan& plan, const std::wstring& gameDir, const std::string& id,
                    std::vector<std::wstring>* notes, std::atomic<bool>* cancel) {
    if (plan.nativeJars.empty()) return true;
    // 多个任务可能同时给同一版本补运行库；解压/覆盖 dll 与写 .done 标记必须串行，避免写坏或误删。
    static std::mutex nativesExtractMutex;
    std::lock_guard<std::mutex> extractLock(nativesExtractMutex);

    const std::wstring nativesDir = NativesDir(gameDir, id);
    if (!fs::EnsureDir(nativesDir)) {
        if (notes) notes->push_back(L"无法创建 natives 目录：" + nativesDir);
        return false;
    }

    const std::wstring tar = TarExe();
    bool allOk = true;

    for (const std::wstring& jar : plan.nativeJars) {
        if (cancel && cancel->load()) return false;
        if (!fs::Exists(jar)) {
            if (notes) notes->push_back(L"native 包缺失：" + fs::BaseName(jar));
            allOk = false;
            continue;
        }

        // 标记文件记住 jar 的尺寸+mtime，未变化就不重复解压（大型整合包能省上千次小文件 IO）
        const std::wstring marker =
            fs::Join(nativesDir, L".natives-" + fs::BaseName(jar) + L".done");
        std::string fingerprint = std::to_string(fs::FileSize(jar));
        {
            std::error_code stampEc;
            const auto stamp = std::filesystem::last_write_time(fs::ToPath(jar), stampEc);
            if (!stampEc) {
                // 计时单位的底层类型在不同标准库下不一致（libc++ 上会撞上
                // to_string 重载歧义），先转成 long long 再拼接
                fingerprint +=
                    ":" + std::to_string(static_cast<long long>(stamp.time_since_epoch().count()));
            }
        }
        if (fs::Exists(marker) && fs::ReadText(marker) == fingerprint) continue;

        const std::wstring temp = fs::UniqueTempPath(L"voxel-natives");
        if (!fs::EnsureDir(temp)) {
            if (notes) notes->push_back(L"无法创建临时目录，跳过 " + fs::BaseName(jar));
            allOk = false;
            continue;
        }

        int exitCode = -1;
        std::wstring tarError;
        const bool extracted =
            proc::RunCapture(tar, {L"-xf", jar, L"-C", temp}, temp, 120000, &exitCode, &tarError);

        bool copied = false;
        if (extracted) copied = CopyFlat(temp, nativesDir);
        fs::DeleteTree(temp);

        if (!extracted || !copied) {
            if (notes) notes->push_back(L"解压 native 失败：" + fs::BaseName(jar) +
                                        (tarError.empty() ? L"" : L"（" + tarError + L"）"));
            allOk = false;
            continue;
        }
        fs::WriteText(marker, fingerprint);
    }
    return allOk;
}

bool EnsureVersion(const ResolvedVersion& version, const nlohmann::json& settings,
                   const std::wstring& gameDir, std::atomic<bool>* cancel,
                   const ProgressFn& progress, std::wstring* error, VersionPlan* outPlan) {
    // 版本 JSON：父版本可能是联网临时取到的，必须落盘，否则下次启动又要联网
    for (const auto& level : version.levels) {
        const std::wstring dir = fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(level.id));
        const std::wstring jsonPath = fs::Join(dir, Utf8ToWide(level.id) + L".json");
        if (fs::Exists(jsonPath)) continue;
        if (!fs::EnsureDir(dir)) {
            if (error) *error = L"无法创建版本目录：" + dir;
            return false;
        }
        if (!fs::WriteTextAtomic(jsonPath, level.json.dump(2))) {
            if (error) *error = L"版本 JSON 写入失败：" + jsonPath;
            return false;
        }
    }

    // 核心文件：jar / 库 / 索引 / 日志配置
    VersionPlan core = BuildPlan(version, settings, gameDir, true, false);
    if (outPlan) *outPlan = core;
    if (!DownloadPlan(core, settings, cancel, progress, error, 0.0, 60.0)) return false;

    // 资源对象：索引刚刚可能才下载好，这一步重新读盘
    VersionPlan assets = BuildPlan(version, settings, gameDir, false, true);
    if (outPlan) *outPlan = assets;
    if (!DownloadPlan(assets, settings, cancel, progress, error, 60.0, 39.0)) return false;

    // 解压没有细粒度进度，至少明确告诉前端"现在在解压"，别让它停在 99% 像卡死
    if (progress) progress(nlohmann::json{{"stage", "extract"}, {"percent", 99}});
    if (!ExtractNatives(core, gameDir, version.id, nullptr, cancel)) {
        // natives 解压失败不是致命错误：Java 会报 UnsatisfiedLinkError，
        // 用明确的错误信息比静默启动失败更好排查
        if (error) *error = L"natives 解压失败（Java 启动可能缺少本地库）";
        return false;
    }
    // 本轮算过的哈希存盘，下次启动直接命中，不用再把几万个文件重读一遍
    SaveHashCache();
    return true;
}

bool EnsureInstance(const std::wstring& gameDir, const nlohmann::json& settings,
                    const std::string& id, std::atomic<bool>* cancel, const ProgressFn& progress,
                    std::wstring* error) {
    std::lock_guard<std::recursive_mutex> instanceLock(InstanceOperationMutex());
    ResolvedVersion version = ResolveVersion(gameDir, settings, id, error);
    if (version.id.empty() || version.manifest.is_null() || version.manifest.empty()) {
        if (error && error->empty()) *error = L"无法解析实例 " + Utf8ToWide(id);
        return false;
    }
    return EnsureVersion(version, settings, gameDir, cancel, progress, error, nullptr);
}

bool FlattenInstance(const std::wstring& gameDir, const nlohmann::json& settings,
                     const std::string& id, std::wstring* error) {
    std::lock_guard<std::recursive_mutex> instanceLock(InstanceOperationMutex());
    const std::wstring versionsDir = fs::Join(gameDir, L"versions");
    const std::wstring dir = fs::Join(versionsDir, Utf8ToWide(id));
    const std::wstring jsonPath = fs::Join(dir, Utf8ToWide(id) + L".json");
    if (!fs::Exists(jsonPath)) {
        if (error) *error = L"实例不存在：" + Utf8ToWide(id);
        return false;
    }

    std::wstring resolveError;
    const ResolvedVersion version = ResolveVersion(gameDir, settings, id, &resolveError);
    if (version.id.empty() || version.manifest.is_null() || version.manifest.empty()) {
        if (error) *error = resolveError.empty() ? (L"无法解析实例 " + Utf8ToWide(id)) : resolveError;
        return false;
    }
    // 已经只有一层（没有父版本）就不用动
    if (version.levels.size() <= 1 && version.jarId == id) return true;

    // 客户端 jar：硬链接一份进自己的目录。硬链接在同一分区几乎不占空间，
    // 失败（跨卷/文件系统不支持）再退回真实复制。
    const std::wstring ownJar = fs::Join(dir, Utf8ToWide(id) + L".jar");
    if (!fs::Exists(ownJar)) {
        const std::wstring srcJar = fs::Join(fs::Join(versionsDir, Utf8ToWide(version.jarId)),
                                             Utf8ToWide(version.jarId) + L".jar");
        if (fs::Exists(srcJar)) {
            std::error_code ec;
            std::filesystem::create_hard_link(fs::ToPath(srcJar), fs::ToPath(ownJar), ec);
            if (ec) fs::CopyFile(srcJar, ownJar, false);
        }
    }

    // manifest 是合并后的完整清单（MergeVersionJson 已经删掉 inheritsFrom），
    // 落盘后这个实例就不再依赖父版本，父版本可以随便删。
    nlohmann::json flat = version.manifest;
    flat["id"] = id;
    flat["voxelBase"] = version.jarId;  // 记录来源版本，皮肤/模组判断还要用
    if (!flat.contains("type") || !flat["type"].is_string()) flat["type"] = "release";
    if (!fs::WriteTextAtomic(jsonPath, flat.dump(2))) {
        if (error) *error = L"版本 JSON 写入失败：" + jsonPath;
        return false;
    }
    return true;
}

nlohmann::json VerifyVersion(const std::wstring& gameDir, const nlohmann::json& settings,
                             const std::string& id, std::atomic<bool>* cancel,
                             const ProgressFn& progress, std::wstring* error) {
    ResolvedVersion version = ResolveVersion(gameDir, settings, id, error);
    if (version.id.empty() || version.manifest.is_null()) {
        return nlohmann::json{{"ok", false}, {"error", error ? WideToUtf8(*error) : "版本解析失败"}};
    }

    // 版本 JSON 必须先落盘：BuildPlan 只负责算"缺哪些文件"，
    // 它不会写 versions/<id>/<id>.json。原来这里直接 DownloadPlan(before)，
    // 结果文件都下好了、版本目录却不存在，界面仍判定为"未安装"。
    for (const auto& level : version.levels) {
        const std::wstring dir = fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(level.id));
        const std::wstring jsonPath = fs::Join(dir, Utf8ToWide(level.id) + L".json");
        if (fs::Exists(jsonPath)) continue;
        if (!fs::EnsureDir(dir)) {
            if (error) *error = L"无法创建版本目录：" + dir;
            return nlohmann::json{{"ok", false},
                                  {"id", id},
                                  {"error", WideToUtf8(*error)}};
        }
        if (!fs::WriteTextAtomic(jsonPath, level.json.dump(2))) {
            if (error) *error = L"版本 JSON 写入失败：" + jsonPath;
            return nlohmann::json{{"ok", false},
                                  {"id", id},
                                  {"error", WideToUtf8(*error)}};
        }
    }

    VersionPlan before = BuildPlan(version, settings, gameDir, true, true);
    const int missingBefore = before.missing;
    const int corruptBefore = before.corrupt;

    int repaired = 0;
    if (!before.downloads.empty()) {
        const int count = static_cast<int>(before.downloads.size());
        if (!DownloadPlan(before, settings, cancel, progress, error, 0.0, 60.0)) {
            return nlohmann::json{
                {"ok", false},
                {"summary", {{"missing", missingBefore}, {"corrupt", corruptBefore},
                             {"present", before.present}}},
                {"repaired", 0},
                {"remaining", count},
                {"id", id},
                {"error", error ? WideToUtf8(*error) : "修补失败"},
            };
        }
        repaired = count;
        if (progress) progress(nlohmann::json{{"stage", "extract"}, {"percent", 60}});
        ExtractNatives(before, gameDir, version.id, nullptr, cancel);
    }

    // 资源对象：before 的 BuildPlan 是在索引还没落盘时算的，那一步 assets 是空的。
    // 核心文件下完后索引已就位，这里必须重新算一次才能真正补齐 assets，
    // 否则会出现"进度 100% 但 remaining 还有几千个资源"的假完成。
    {
        VersionPlan assets = BuildPlan(version, settings, gameDir, false, true);
        if (!assets.downloads.empty()) {
            // 前面没下过东西（before 为空）时这一轮就是全部，直接占满 99%
            const double base = before.downloads.empty() ? 0.0 : 60.0;
            if (!DownloadPlan(assets, settings, cancel, progress, error, base, 99.0 - base)) {
                return nlohmann::json{
                    {"ok", false},
                    {"summary", {{"missing", missingBefore}, {"corrupt", corruptBefore},
                                 {"present", before.present}}},
                    {"repaired", repaired},
                    {"remaining", static_cast<int>(assets.downloads.size())},
                    {"id", id},
                    {"error", error ? WideToUtf8(*error) : "资源文件下载失败"},
                };
            }
            repaired += static_cast<int>(assets.downloads.size());
        }
    }

    VersionPlan after = BuildPlan(version, settings, gameDir, true, true);
    const int remaining = static_cast<int>(after.downloads.size());

    return nlohmann::json{
        {"ok", remaining == 0},
        {"summary", {{"missing", missingBefore}, {"corrupt", corruptBefore},
                     {"present", before.present}, {"remainingMissing", after.missing}}},
        {"repaired", repaired},
        {"remaining", remaining},
        {"id", id},
        {"notes", before.notes},
    };
}

// 测试用：直接暴露哈希校验缓存，便于验证"文件变了缓存会失效"。
bool TestHashMatchesCached(const std::wstring& gameDir, const std::wstring& file,
                           const std::string& expected) {
    LoadHashCacheOnce(gameDir);
    return HashMatchesCached(file, expected);
}

}  // namespace voxel
