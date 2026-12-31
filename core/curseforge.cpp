#include "curseforge.h"

#include "config.h"
#include "crypto.h"
#include "fs.h"
#include "installer.h"
#include "util.h"

#include "../net/http.h"
#include "platform/os.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace voxel::curseforge {
namespace {

constexpr wchar_t kApi[] = L"https://api.curseforge.com/v1";
constexpr int kMinecraftGameId = 432;

std::string UrlEncode(const std::string& text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char ch : text) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') out.push_back(static_cast<char>(ch));
        else { out.push_back('%'); out.push_back(hex[ch >> 4]); out.push_back(hex[ch & 0x0F]); }
    }
    return out;
}

std::string ApiKey(const nlohmann::json& settings) {
    std::string key = settings.value("curseForgeApiKey", std::string());
    auto trim = [](std::string s) {
        size_t a = 0, b = s.size();
        while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        return s.substr(a, b - a);
    };
    key = trim(key);
    if (key.empty()) {
        const char* env = std::getenv("CURSEFORGE_API_KEY");
        if (env) key = trim(env);
    }
    return key;
}

std::vector<std::pair<std::string, std::string>> Headers(const nlohmann::json& settings) {
    const std::string key = ApiKey(settings);
    if (key.empty()) throw std::runtime_error("未配置 CurseForge API Key，请先在设置页填写（或设置环境变量 CURSEFORGE_API_KEY）");
    return {{"x-api-key", key}, {"Accept", "application/json"}};
}

nlohmann::json Get(const nlohmann::json& settings, const std::wstring& url, const char* what) {
    std::string body;
    std::wstring error;
    if (!net::GetTextWithHeaders(url, settings, Headers(settings), body, &error)) {
        const std::string err = WideToUtf8(error);
        if (err.find("403") != std::string::npos) throw std::runtime_error("CurseForge API Key 无效或无权限（HTTP 403）");
        throw std::runtime_error(std::string("CurseForge ") + what + "失败" + (err.empty() ? "" : "：" + err));
    }
    nlohmann::json doc = nlohmann::json::parse(body, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) throw std::runtime_error("CurseForge 返回了无法解析的数据");
    return doc;
}

int LoaderId(const std::string& loader) {
    std::string l = loader;
    for (char& ch : l) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (l == "forge") return 1;
    if (l == "fabric") return 4;
    if (l == "quilt") return 5;
    if (l == "neoforge") return 6;
    return 0;
}

const char* LoaderName(int id) {
    switch (id) {
        case 1: return "forge";
        case 4: return "fabric";
        case 5: return "quilt";
        case 6: return "neoforge";
        default: return "";
    }
}

int ClassId(const std::string& type) {
    if (type == "modpack") return 4471;
    if (type == "resourcepack") return 12;
    if (type == "shader") return 6552;
    return 6;
}

std::string Str(const nlohmann::json& o, const char* k) {
    if (!o.is_object()) return std::string();
    auto it = o.find(k);
    return (it != o.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

long long Num(const nlohmann::json& o, const char* k) {
    if (!o.is_object()) return 0;
    auto it = o.find(k);
    return (it != o.end() && it->is_number()) ? it->get<long long>() : 0;
}

bool SafeId(const std::string& id) {
    if (id.empty() || id.size() > 20) return false;
    for (char ch : id) if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
    return true;
}

std::wstring TargetDir(const std::wstring& gameDir, const std::string& projectType,
                       const std::string& targetVersionId) {
    std::string folder = projectType == "resourcepack" ? "resourcepacks" : projectType == "shader" ? "shaderpacks" : "mods";
    if (!targetVersionId.empty() && SafeVersionId(targetVersionId)) {
        return fs::Join(fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(targetVersionId)), Utf8ToWide(folder));
    }
    return fs::Join(gameDir, Utf8ToWide(folder));
}

std::string HostOf(const std::string& url) {
    if (url.rfind("https://", 0) != 0) return std::string();
    size_t start = 8, end = url.find('/', start);
    std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host.resize(colon);
    for (char& ch : host) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return host;
}

bool AllowedDownloadHost(const std::string& host) {
    auto ends = [&](const char* suffix) {
        size_t n = std::strlen(suffix);
        return host.size() >= n && host.compare(host.size() - n, n, suffix) == 0;
    };
    return ends("forgecdn.net") || ends("curseforge.com");
}

nlohmann::json TrimHit(const nlohmann::json& m) {
    std::string authors;
    if (m.contains("authors") && m["authors"].is_array()) {
        for (const auto& a : m["authors"]) {
            const std::string name = Str(a, "name");
            if (name.empty()) continue;
            if (!authors.empty()) authors += ", ";
            authors += name;
        }
    }
    std::string icon;
    if (m.contains("logo") && m["logo"].is_object()) icon = Str(m["logo"], "thumbnailUrl");
    if (icon.empty()) icon = Str(m["logo"], "url");
    return nlohmann::json{{"projectId", std::to_string(Num(m, "id"))},
                          {"slug", Str(m, "slug")},
                          {"title", Str(m, "name")},
                          {"description", Str(m, "summary")},
                          {"author", authors},
                          {"iconUrl", icon},
                          {"downloads", Num(m, "downloadCount")}};
}

}  // namespace

nlohmann::json Search(const nlohmann::json& settings, const nlohmann::json& payload) {
    const std::string query = payload.value("query", std::string());
    const std::string projectType = payload.value("projectType", std::string("mod"));
    const std::string gameVersion = payload.value("gameVersion", std::string());
    const std::string loader = payload.value("loader", std::string());
    const int limit = std::min(50, std::max(1, payload.value("limit", 20)));
    const int offset = std::max(0, payload.value("offset", 0));
    std::wstring url = std::wstring(kApi) + L"/mods/search?gameId=" + std::to_wstring(kMinecraftGameId) +
                       L"&classId=" + std::to_wstring(ClassId(projectType)) +
                       L"&sortField=6&sortOrder=desc&index=" + std::to_wstring(offset) +
                       L"&pageSize=" + std::to_wstring(limit);
    if (!query.empty()) url += L"&searchFilter=" + Utf8ToWide(UrlEncode(query));
    if (!gameVersion.empty()) url += L"&gameVersion=" + Utf8ToWide(UrlEncode(gameVersion));
    if (int lid = LoaderId(loader); lid > 0 && (projectType == "mod" || projectType == "modpack")) {
        url += L"&modLoaderType=" + std::to_wstring(lid);
    }
    const nlohmann::json doc = Get(settings, url, "搜索");
    nlohmann::json hits = nlohmann::json::array();
    long long total = 0;
    if (doc.contains("data") && doc["data"].is_array()) {
        for (const auto& m : doc["data"]) {
            nlohmann::json hit = TrimHit(m);
            hit["projectType"] = projectType;
            hits.push_back(std::move(hit));
        }
    }
    if (doc.contains("pagination") && doc["pagination"].is_object()) total = Num(doc["pagination"], "totalCount");
    return nlohmann::json{{"hits", hits}, {"total", total}, {"query", query}, {"page", offset / limit + 1}, {"pageSize", limit}};
}

nlohmann::json Versions(const nlohmann::json& settings, const nlohmann::json& payload) {
    const std::string projectId = payload.value("projectId", std::string());
    if (!SafeId(projectId)) throw std::runtime_error("CurseForge 项目 ID 非法");
    const std::string gameVersion = payload.value("gameVersion", std::string());
    const std::string loader = payload.value("loader", std::string());
    std::wstring url = std::wstring(kApi) + L"/mods/" + Utf8ToWide(projectId) + L"/files?pageSize=50&index=0";
    if (!gameVersion.empty()) url += L"&gameVersion=" + Utf8ToWide(UrlEncode(gameVersion));
    if (int lid = LoaderId(loader); lid > 0) url += L"&modLoaderType=" + std::to_wstring(lid);
    const nlohmann::json doc = Get(settings, url, "获取版本列表");
    nlohmann::json out = nlohmann::json::array();
    if (doc.contains("data") && doc["data"].is_array()) {
        for (const auto& f : doc["data"]) {
            if (!f.is_object()) continue;
            nlohmann::json loaders = nlohmann::json::array();
            if (f.contains("gameVersions") && f["gameVersions"].is_array()) {
                for (const auto& gv : f["gameVersions"]) {
                    if (!gv.is_string()) continue;
                    const std::string s = gv.get<std::string>();
                    if (LoaderId(s) > 0) loaders.push_back(s);
                }
            }
            nlohmann::json file = f;
            if (!file.contains("downloadUrl") || !file["downloadUrl"].is_string() || file["downloadUrl"].get<std::string>().empty()) {
                try {
                    const nlohmann::json d = Get(settings, std::wstring(kApi) + L"/mods/" + Utf8ToWide(projectId) + L"/files/" + Utf8ToWide(std::to_string(Num(f, "id"))) + L"/download-url", "获取下载地址");
                    if (d.contains("data") && d["data"].is_string()) file["downloadUrl"] = d["data"];
                } catch (const std::exception&) {}
            }
            std::string date = Str(f, "fileDate");
            nlohmann::json deps = nlohmann::json::array();
            if (f.contains("dependencies") && f["dependencies"].is_array()) {
                for (const auto& d : f["dependencies"]) {
                    const int rel = static_cast<int>(Num(d, "relationType"));
                    if (rel != 3) continue;
                    const std::string depId = std::to_string(Num(d, "modId"));
                    if (depId == "0") continue;
                    deps.push_back(nlohmann::json{{"projectId", depId}, {"versionId", ""}, {"dependencyType", "required"}, {"projectName", "CurseForge 项目 #" + depId}});
                }
            }
            out.push_back(nlohmann::json{{"id", std::to_string(Num(f, "id"))},
                                         {"name", Str(f, "displayName")},
                                         {"versionNumber", Str(f, "displayName")},
                                         {"gameVersions", f.contains("gameVersions") ? f["gameVersions"] : nlohmann::json::array()},
                                         {"loaders", loaders},
                                         {"datePublished", date.size() >= 10 ? date.substr(0, 10) : date},
                                         {"downloadUrl", Str(file, "downloadUrl")},
                                         {"fileName", Str(f, "fileName")},
                                         {"fileSize", Num(f, "fileLength")},
                                         {"dependencies", deps}});
        }
    }
    return nlohmann::json{{"versions", out}, {"total", out.size()}};
}

nlohmann::json Install(const nlohmann::json& settings, const std::wstring& gameDir,
                       const nlohmann::json& payload, std::atomic<bool>* cancel,
                       const voxel::mods::InstallProgressFn& progress) {
    std::lock_guard<std::recursive_mutex> instanceLock(InstanceOperationMutex());
    const std::string projectId = payload.value("projectId", std::string());
    const std::string versionId = payload.value("versionId", std::string());
    const std::string projectType = payload.value("projectType", std::string("mod"));
    const std::string targetVersionId = payload.value("targetVersionId", std::string());
    if (!SafeId(projectId) || !SafeId(versionId)) throw std::runtime_error("CurseForge 项目或文件 ID 非法");
    // 递归安装必需前置时记录已访问项目，防止循环依赖无限递归；最外层调用结束清理。
    static thread_local std::set<std::string> visitedProjects;
    const bool rootCall = visitedProjects.empty();
    struct VisitedGuard {
        bool root;
        ~VisitedGuard() { if (root) visitedProjects.clear(); }
    } visitedGuard{rootCall};
    if (!visitedProjects.insert(projectId).second || visitedProjects.size() > 128) {
        return nlohmann::json{{"ok", true}, {"path", ""}, {"fileName", ""}, {"id", versionId}, {"dependencies", nlohmann::json::array()}, {"skippedDependencies", nlohmann::json::array()}, {"projectType", projectType}, {"targetVersionId", targetVersionId}, {"isolated", !targetVersionId.empty() && SafeVersionId(targetVersionId)}, {"alreadyVisited", true}};
    }
    const nlohmann::json doc = Get(settings, std::wstring(kApi) + L"/mods/" + Utf8ToWide(projectId) + L"/files/" + Utf8ToWide(versionId), "读取文件信息");
    if (!doc.contains("data") || !doc["data"].is_object()) throw std::runtime_error("CurseForge 没有返回该文件");
    const nlohmann::json f = doc["data"];
    std::string url = Str(f, "downloadUrl");
    if (url.empty()) {
        const nlohmann::json d = Get(settings, std::wstring(kApi) + L"/mods/" + Utf8ToWide(projectId) + L"/files/" + Utf8ToWide(versionId) + L"/download-url", "获取下载地址");
        if (d.contains("data") && d["data"].is_string()) url = d["data"];
    }
    if (url.empty()) throw std::runtime_error("该 CurseForge 文件未开放第三方下载（作者禁止分发或需要手动下载）");
    if (!AllowedDownloadHost(HostOf(url))) throw std::runtime_error("下载地址不在 CurseForge CDN 允许域名内");
    std::string fileName = Str(f, "fileName");
    for (char& ch : fileName) if (ch == '/' || ch == '\\' || ch == ':' || ch == '\0') ch = '_';
    if (fileName.empty() || fileName == "." || fileName == "..") fileName = "curseforge-" + versionId + ".bin";
    const uint64_t expectedSize = static_cast<uint64_t>(std::max(0LL, Num(f, "fileLength")));
    std::string sha1;
    if (f.contains("hashes") && f["hashes"].is_array()) {
        for (const auto& hash : f["hashes"]) {
            if (static_cast<int>(Num(hash, "algo")) == 2) sha1 = Str(hash, "value");
        }
    }
    const std::wstring dir = TargetDir(gameDir, projectType, targetVersionId);
    if (!fs::EnsureDir(dir)) throw std::runtime_error("无法创建内容目录：" + WideToUtf8(dir));
    const std::wstring dest = fs::Join(dir, Utf8ToWide(fileName));
    std::atomic<uint64_t> downloaded{0};
    std::mutex progressMutex;
    uint64_t lastBytes = 0, lastTick = platform::NowMs();
    const auto onChunk = [&](uint64_t delta) {
        const uint64_t bytes = downloaded.fetch_add(delta) + delta;
        if (!progress) return;
        std::lock_guard<std::mutex> lock(progressMutex);
        const uint64_t now = platform::NowMs();
        if (now - lastTick < 120 && (expectedSize == 0 || bytes < expectedSize)) return;
        const double sec = (now - lastTick) / 1000.0;
        const double speed = sec > 0 ? (bytes - lastBytes) / sec : 0.0;
        lastTick = now; lastBytes = bytes;
        progress(nlohmann::json{{"stage", "download"}, {"percent", expectedSize > 0 ? std::min(99.0, bytes * 100.0 / expectedSize) : 0.0}, {"fileName", fileName}, {"downloadedBytes", bytes}, {"totalBytes", expectedSize}, {"speed", static_cast<uint64_t>(speed)}, {"finished", false}});
    };
    std::wstring error;
    if (!net::GetFileParallel(Utf8ToWide(url), dest, settings, &error, onChunk, cancel)) {
        if (cancel && cancel->load()) throw std::runtime_error("下载已取消");
        throw std::runtime_error("下载失败" + (error.empty() ? std::string() : "：" + WideToUtf8(error)));
    }
    if (progress) {
        const uint64_t bytes = downloaded.load();
        progress(nlohmann::json{{"stage", "download"}, {"percent", 100}, {"fileName", fileName}, {"downloadedBytes", bytes}, {"totalBytes", expectedSize ? expectedSize : bytes}, {"speed", 0}, {"finished", true}});
    }
    if (sha1.size() == 40 && crypto::Sha1FileHex(dest) != sha1) {
        fs::DeleteTree(dest);
        throw std::runtime_error("下载的文件校验失败（SHA-1 不符），已删除，请重试");
    }
    // 递归安装 CurseForge 必需前置（relationType == 3）：按当前游戏版本与加载器选择文件。
    // 已经安装过的同名项目由 visitedProjects 防重复/防环；单个前置失败记录到 skippedDependencies，
    // 与 Modrinth 路径保持同样的结果结构，界面会明确提示未装成功的前置。
    nlohmann::json installedDeps = nlohmann::json::array();
    nlohmann::json skippedDeps = nlohmann::json::array();
    if (projectType == "mod" && f.contains("dependencies") && f["dependencies"].is_array()) {
        const std::string gameVersion = payload.value("gameVersion", std::string());
        const std::string loader = payload.value("loader", std::string());
        for (const auto& dep : f["dependencies"]) {
            if (cancel && cancel->load()) throw std::runtime_error("下载已取消");
            if (static_cast<int>(Num(dep, "relationType")) != 3) continue;
            const std::string depId = std::to_string(Num(dep, "modId"));
            if (!SafeId(depId) || depId == "0" || visitedProjects.count(depId)) continue;
            try {
                std::wstring url = std::wstring(kApi) + L"/mods/" + Utf8ToWide(depId) + L"/files?pageSize=50&index=0";
                if (!gameVersion.empty()) url += L"&gameVersion=" + Utf8ToWide(UrlEncode(gameVersion));
                if (int lid = LoaderId(loader); lid > 0) url += L"&modLoaderType=" + std::to_wstring(lid);
                const nlohmann::json files = Get(settings, url, "读取前置文件列表");
                std::string depFileId;
                if (files.contains("data") && files["data"].is_array()) {
                    for (const auto& df : files["data"]) {
                        if (!df.is_object()) continue;
                        if (df.contains("isAvailable") && df["isAvailable"].is_boolean() && !df["isAvailable"].get<bool>()) continue;
                        const std::string fid = std::to_string(Num(df, "id"));
                        if (SafeId(fid)) { depFileId = fid; break; }
                    }
                }
                if (depFileId.empty()) {
                    skippedDeps.push_back("CurseForge 项目 #" + depId);
                    continue;
                }
                nlohmann::json depPayload = payload;
                depPayload["projectId"] = depId;
                depPayload["versionId"] = depFileId;
                depPayload["projectType"] = "mod";
                depPayload["gameVersion"] = gameVersion;
                depPayload["loader"] = loader;
                const nlohmann::json depResult = Install(settings, gameDir, depPayload, cancel, {});
                const std::string depName = Str(depResult, "fileName");
                installedDeps.push_back(depName.empty() ? "CurseForge 项目 #" + depId : depName);
            } catch (const std::exception&) {
                if (cancel && cancel->load()) throw std::runtime_error("下载已取消");
                skippedDeps.push_back("CurseForge 项目 #" + depId);
            }
        }
    }
    return nlohmann::json{{"ok", true}, {"path", WideToUtf8(dest)}, {"fileName", fileName}, {"id", versionId}, {"dependencies", installedDeps}, {"skippedDependencies", skippedDeps}, {"projectType", projectType}, {"targetVersionId", targetVersionId}, {"isolated", !targetVersionId.empty() && SafeVersionId(targetVersionId)}};
}

}  // namespace voxel::curseforge
