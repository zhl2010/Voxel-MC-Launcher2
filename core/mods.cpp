#include "mods.h"

#include "crypto.h"
#include "config.h"
#include "fs.h"
#include "installer.h"
#include "proc.h"
#include "util.h"
#include "versions.h"

#include "../net/http.h"
#include "platform/os.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cctype>
#include <cstring>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace voxel::mods {
namespace {

constexpr wchar_t kApi[] = L"https://api.modrinth.com/v2";

// 前置是否已满足：读取目标目录已安装 jar 的真实 modId（定义在 ZipEntryNames 之后）。
bool DependencySatisfied(const std::wstring& dir, const std::string& projectId,
                         const std::string& slug, const std::string& title);

std::string UrlEncode(const std::string& text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() * 3);
    for (unsigned char ch : text) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(hex[ch >> 4]);
            out.push_back(hex[ch & 0x0F]);
        }
    }
    return out;
}

// Modrinth 的 facets 是 JSON 数组的数组，作为查询参数时需要 URL 编码
std::string Facets(const std::vector<std::vector<std::string>>& groups) {
    std::string json = "[";
    for (size_t g = 0; g < groups.size(); ++g) {
        if (g) json += ",";
        json += "[";
        for (size_t i = 0; i < groups[g].size(); ++i) {
            if (i) json += ",";
            json += "\"" + groups[g][i] + "\"";
        }
        json += "]";
    }
    json += "]";
    return UrlEncode(json);
}

// Modrinth 的字段可能是 null（依赖对象里的 version_id 就是典型），
// nlohmann 的 value() 读到 null 会抛 type_error，这里统一按空串处理
std::string StrOf(const nlohmann::json& node, const char* key) {
    if (!node.is_object()) return std::string();
    const auto it = node.find(key);
    if (it == node.end() || !it->is_string()) return std::string();
    return it->get<std::string>();
}

nlohmann::json FetchJson(const nlohmann::json& settings, const std::wstring& url,
                         const char* what) {
    std::string body;
    std::wstring error;
    if (!net::GetText(url, settings, body, &error)) {
        throw std::runtime_error(std::string("无法连接 Modrinth（") + what + "）" +
                                 (error.empty() ? "" : "：" + WideToUtf8(error)));
    }
    nlohmann::json parsed = nlohmann::json::parse(body, nullptr, false);
    if (parsed.is_discarded()) {
        throw std::runtime_error(std::string("Modrinth 返回了无法解析的数据（") + what + "）");
    }
    return parsed;
}

// 前置项目展示信息缓存：项目 ID / 版本 ID -> {title, slug, iconUrl}。
// 仅用于给用户看的依赖提示，不参与安装决策；网络失败时返回空信息，界面退回显示 ID。
std::mutex g_depInfoMutex;
std::unordered_map<std::string, nlohmann::json> g_depProjectInfo;
std::unordered_map<std::string, std::string> g_depVersionProject;

nlohmann::json DependencyProjectInfo(const nlohmann::json& settings, const std::string& projectId) {
    if (projectId.empty()) return nlohmann::json::object();
    {
        std::lock_guard<std::mutex> lock(g_depInfoMutex);
        auto it = g_depProjectInfo.find(projectId);
        if (it != g_depProjectInfo.end()) return it->second;
    }
    nlohmann::json info = nlohmann::json::object();
    try {
        const nlohmann::json project = FetchJson(settings, std::wstring(kApi) + L"/project/" + Utf8ToWide(projectId), "前置项目信息");
        if (project.is_object()) {
            info = nlohmann::json{{"title", StrOf(project, "title")},
                                  {"slug", StrOf(project, "slug")},
                                  {"iconUrl", StrOf(project, "icon_url")}};
        }
    } catch (const std::exception&) {
        return nlohmann::json::object();
    }
    if (info.is_object() && !info.value("title", std::string()).empty()) {
        std::lock_guard<std::mutex> lock(g_depInfoMutex);
        g_depProjectInfo[projectId] = info;
    }
    return info;
}

std::string DependencyProjectIdOfVersion(const nlohmann::json& settings, const std::string& versionId) {
    if (versionId.empty()) return std::string();
    {
        std::lock_guard<std::mutex> lock(g_depInfoMutex);
        auto it = g_depVersionProject.find(versionId);
        if (it != g_depVersionProject.end()) return it->second;
    }
    std::string projectId;
    try {
        const nlohmann::json version = FetchJson(settings, std::wstring(kApi) + L"/version/" + Utf8ToWide(versionId), "前置版本信息");
        if (version.is_object()) projectId = StrOf(version, "project_id");
    } catch (const std::exception&) {
        return std::string();
    }
    if (!projectId.empty()) {
        std::lock_guard<std::mutex> lock(g_depInfoMutex);
        g_depVersionProject[versionId] = projectId;
    }
    return projectId;
}

// 把 Modrinth 的搜索命中裁剪成前端需要的字段，缩小 IPC 体积
nlohmann::json TrimHit(const nlohmann::json& hit) {
    if (!hit.is_object()) return nlohmann::json::object();
    return nlohmann::json{
        {"projectId", StrOf(hit, "project_id")},
        {"slug", StrOf(hit, "slug")},
        {"title", StrOf(hit, "title")},
        {"description", StrOf(hit, "description")},
        {"iconUrl", StrOf(hit, "icon_url")},
        {"downloads", hit.value("downloads", 0)},
        {"author", StrOf(hit, "author")},
        {"categories", hit.contains("categories") ? hit["categories"] : nlohmann::json::array()},
        {"projectType", StrOf(hit, "project_type")},
    };
}

// 版本列表里挑出主文件（第一个 primary，没有就取第一个）
const nlohmann::json* PrimaryFile(const nlohmann::json& version) {
    if (!version.is_object() || !version.contains("files") || !version["files"].is_array()) {
        return nullptr;
    }
    const auto& files = version["files"];
    for (const auto& f : files) {
        if (f.is_object() && f.value("primary", false)) return &f;
    }
    return files.empty() ? nullptr : &files.front();
}

// 落盘目录：给出 targetVersionId 时优先用实例自己的目录。
// 原版实例没有独立 mods 概念的话也允许，行为与 PCL 一致（各实例独立）。
// 只取 URL 的 host 部分，避免 "https://evil.com/?x=cdn.modrinth.com" 这种子串骗过白名单
std::string HostOf(const std::string& url) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return std::string();
    const size_t begin = scheme + 3;
    const size_t end = url.find_first_of("/?#", begin);
    return url.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
}

// /project/{id}/version 的筛选串：把游戏版本和加载器带上。
// 不带过滤会取项目"最新版"——例如把 26.3 的 Sodium 装进 26.1.2 实例，
// 启动时就会因为 LWJGL 版本对不上直接崩在 SDL_MessageBoxData。
std::wstring VersionQuery(const std::string& gameVersion, const std::string& loader) {
    std::wstring query;
    if (!gameVersion.empty()) {
        query += L"?game_versions=" +
                 Utf8ToWide("[" + UrlEncode("\"" + gameVersion + "\"") + "]");
    }
    if (!loader.empty() && loader != "vanilla") {
        query += (query.empty() ? L"?" : L"&") +
                 Utf8ToWide(std::string("loaders=[\"") + loader + "\"]");
    }
    return query;
}

// 实例 ID → (原版版本号, 加载器)。前端偶尔没带筛选条件时靠它兜底，
// 否则会按"最新版"去装前置，装进老实例里直接崩。
void BaseInfoOf(const std::wstring& gameDir, const std::string& id, std::string* gameVersion,
                std::string* loader) {
    if (id.empty()) return;
    std::string lower = id;
    for (char& ch : lower) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (loader && loader->empty()) {
        if (lower.find("-neoforge") != std::string::npos) *loader = "neoforge";
        else if (lower.find("-fabric") != std::string::npos) *loader = "fabric";
        else if (lower.find("-quilt") != std::string::npos) *loader = "quilt";
        else if (lower.find("-forge") != std::string::npos) *loader = "forge";
    }
    if (!gameVersion || !gameVersion->empty() || !SafeVersionId(id)) return;
    const std::wstring json = fs::Join(
        fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(id)), Utf8ToWide(id) + L".json");
    const nlohmann::json doc = nlohmann::json::parse(fs::ReadText(json), nullptr, false);
    if (doc.is_object()) {
        const std::string parent = StrOf(doc, "inheritsFrom");
        if (!parent.empty()) {
            *gameVersion = parent;
        } else {
            // 独立化后的实例：来源版本在 voxelBase
            const std::string base = StrOf(doc, "voxelBase");
            if (!base.empty()) *gameVersion = base;
        }
    }
}

std::wstring TargetDir(const nlohmann::json& settings, const std::wstring& gameDir,
                       const std::string& projectType, const std::string& targetVersionId,
                       bool* isolatedOut) {
    (void)settings;
    const std::string folder = DirNameFor(projectType);
    // 每个版本的 mods / 资源包 / 光影都放进自己的 versions/<id>/ 目录单独管理，
    // 不再共用公共目录；只有没指定版本时才落回根目录。
    if (!targetVersionId.empty() && SafeVersionId(targetVersionId)) {
        if (isolatedOut) *isolatedOut = true;
        return fs::Join(fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(targetVersionId)),
                        Utf8ToWide(folder));
    }
    if (isolatedOut) *isolatedOut = false;
    return fs::Join(gameDir, Utf8ToWide(folder));
}

}  // namespace

std::string DirNameFor(const std::string& projectType) {
    if (projectType == "resourcepack") return "resourcepacks";
    if (projectType == "shader") return "shaderpacks";
    return "mods";
}

nlohmann::json Search(const nlohmann::json& settings, const nlohmann::json& payload) {
    const std::string query = payload.value("query", std::string());
    const std::string projectType =
        payload.value("projectType", std::string("mod")).empty() ? "mod"
                                                                 : payload.value("projectType", std::string("mod"));
    const std::string gameVersion = payload.value("gameVersion", std::string());
    const std::string loader = payload.value("loader", std::string());
    const int limit = std::min(50, std::max(1, payload.value("limit", 20)));
    const int offset = std::max(0, payload.value("offset", 0));

    std::vector<std::vector<std::string>> groups;
    groups.push_back({"project_type:" + projectType});
    if (!gameVersion.empty()) groups.push_back({"versions:" + gameVersion});
    // 模组按 loader 过滤；光影包按 iris / optifine 过滤；资源包无加载器筛选
    if (!loader.empty() && loader != "vanilla" && (projectType == "mod" || projectType == "shader")) {
        groups.push_back({"categories:" + loader});
    }

    std::wstring url = std::wstring(kApi) + L"/search?limit=" + std::to_wstring(limit) +
                       L"&offset=" + std::to_wstring(offset) + L"&index=downloads";
    if (!query.empty()) url += L"&query=" + Utf8ToWide(UrlEncode(query));
    url += L"&facets=" + Utf8ToWide(Facets(groups));

    const nlohmann::json doc = FetchJson(settings, url, "搜索");

    nlohmann::json hits = nlohmann::json::array();
    if (doc.contains("hits") && doc["hits"].is_array()) {
        for (const auto& h : doc["hits"]) hits.push_back(TrimHit(h));
    }
    return nlohmann::json{{"hits", hits},
                          {"total", doc.value("total_hits", 0)},
                          {"query", query},
                          {"page", offset / limit + 1},
                          {"pageSize", limit}};
}

nlohmann::json Versions(const nlohmann::json& settings, const nlohmann::json& payload) {
    const std::string projectId = payload.value("projectId", std::string());
    if (projectId.empty()) throw std::runtime_error("缺少项目 ID");
    if (!SafeVersionId(projectId)) throw std::runtime_error("项目 ID 非法");

    const std::string gameVersion = payload.value("gameVersion", std::string());
    const std::string loader = payload.value("loader", std::string());
    // 可选上下文：用于判断目标实例的 mods 目录里是否已经装过某个必需前置（按 jar 内真实 modId）。
    std::wstring installedDir;
    const std::string contextGameDir = payload.value("gameDir", std::string());
    if (!contextGameDir.empty()) {
        installedDir = TargetDir(settings, Utf8ToWide(contextGameDir), "mod",
                                 payload.value("targetVersionId", std::string()), nullptr);
    }

    std::wstring url = std::wstring(kApi) + L"/project/" + Utf8ToWide(projectId) + L"/version";
    const std::wstring query = VersionQuery(gameVersion, loader);
    url += query;

    const nlohmann::json doc = FetchJson(settings, url, "版本列表");

    nlohmann::json out = nlohmann::json::array();
    if (doc.is_array()) {
        for (const auto& v : doc) {
            if (!v.is_object()) continue;
            const nlohmann::json* file = PrimaryFile(v);
            if (!file) continue;
            out.push_back(nlohmann::json{
                {"id", StrOf(v, "id")},
                {"name", StrOf(v, "name")},
                {"versionNumber", StrOf(v, "version_number")},
                {"gameVersions", v.contains("game_versions") ? v["game_versions"]
                                                             : nlohmann::json::array()},
                {"loaders", v.contains("loaders") ? v["loaders"] : nlohmann::json::array()},
                {"datePublished", StrOf(v, "date_published")},
                {"downloadUrl", StrOf(*file, "url")},
                {"fileName", StrOf(*file, "filename")},
                {"fileSize", (*file).value("size", 0)},
                {"dependencies", [&]() {
                    nlohmann::json deps = nlohmann::json::array();
                    if (v.contains("dependencies") && v["dependencies"].is_array()) {
                        for (const auto& d : v["dependencies"]) {
                            if (!d.is_object()) continue;
                            const std::string depType = StrOf(d, "dependency_type");
                            std::string depProjectId = StrOf(d, "project_id");
                            const std::string depVersionId = StrOf(d, "version_id");
                            std::string depName;
                            std::string depSlug;
                            std::string depIcon;
                            // 只有模组/资源包等真正需要提示的依赖才联网补名称；失败静默退回显示 ID。
                            if (!depProjectId.empty() || !depVersionId.empty()) {
                                if (depProjectId.empty()) depProjectId = DependencyProjectIdOfVersion(settings, depVersionId);
                                if (!depProjectId.empty()) {
                                    const nlohmann::json info = DependencyProjectInfo(settings, depProjectId);
                                    if (info.is_object()) {
                                        depName = info.value("title", std::string());
                                        depSlug = info.value("slug", std::string());
                                        depIcon = info.value("iconUrl", std::string());
                                    }
                                }
                            }
                            const bool installed =
                                depType == "required" && !depProjectId.empty() && !installedDir.empty() &&
                                DependencySatisfied(installedDir, depProjectId, depSlug, depName);
                            deps.push_back(nlohmann::json{{"projectId", depProjectId},
                                                          {"versionId", depVersionId},
                                                          {"dependencyType", depType},
                                                          {"projectName", depName},
                                                          {"projectSlug", depSlug},
                                                          {"projectIconUrl", depIcon},
                                                          {"installed", installed}});
                        }
                    }
                    return deps;
                }()},
            });
        }
    }
    return nlohmann::json{{"versions", out}, {"total", out.size()}};
}

namespace {

// 从 Modrinth 的版本对象里取出主文件的三要素；取不到返回 false
bool FileInfo(const nlohmann::json& version, std::string* url, std::string* name,
              uint64_t* size, std::string* sha1) {
    const nlohmann::json* file = PrimaryFile(version);
    if (!file) return false;
    *url = StrOf(*file, "url");
    *name = StrOf(*file, "filename");
    *size = (*file).value("size", 0ull);
    sha1->clear();
    if ((*file).contains("hashes") && (*file)["hashes"].is_object()) {
        *sha1 = StrOf((*file)["hashes"], "sha1");
    }
    return !url->empty();
}

bool DownloadTo(const nlohmann::json& settings, const std::string& url, const std::wstring& dest,
                const std::string& sha1, std::atomic<bool>* cancel, std::wstring* error) {
    const std::string host = HostOf(url);
    if (url.rfind("https://", 0) != 0 ||
        (host != "cdn.modrinth.com" && host != "cdn-raw.modrinth.com")) {
        if (error) *error = L"下载地址不在允许的域名内";
        return false;
    }
    if (!net::GetFileParallel(Utf8ToWide(url), dest, settings, error, {}, cancel)) return false;
    if (sha1.size() == 40 && crypto::Sha1FileHex(dest) != sha1) {
        fs::DeleteTree(dest);
        if (error) *error = L"文件校验失败（sha1 不符）";
        return false;
    }
    return true;
}

// 用已安装 jar 内的真实模组元数据（modId）判断前置是否已满足；定义见 ZipEntryNames 之后。
bool DependencySatisfied(const std::wstring& dir, const std::string& projectId,
                         const std::string& slug, const std::string& title);

// 递归装必需前置。Modrinth 的依赖里 dependency_type=required 的才自动装，
// optional / incompatible / embedded 一律跳过（和 PCL 的行为一致）。
// 先按真实 modId 判断已安装（不同版本文件名也算已满足），再按依赖身份下载缺少项；
// 任何一个必需前置失败都会抛出明确错误，由上层中止主模组安装。
void InstallDependencies(const nlohmann::json& settings, const std::wstring& dir,
                         const nlohmann::json& version, const std::string& gameVersion,
                         const std::string& loader, std::atomic<bool>* cancel,
                         const InstallProgressFn& progress, int depth,
                         std::vector<std::string>* installed, nlohmann::json* skipped) {
    if (depth > 6) throw std::runtime_error("必需前置的依赖层级过深（超过 6 层）");
    if (!version.contains("dependencies") || !version["dependencies"].is_array()) return;

    for (const auto& dep : version["dependencies"]) {
        if (cancel && cancel->load()) throw std::runtime_error("下载已取消");
        if (!dep.is_object()) continue;
        if (StrOf(dep, "dependency_type") != "required") continue;

        const std::string depProject = StrOf(dep, "project_id");
        const std::string depVersion = StrOf(dep, "version_id");
        if (depVersion.empty() && depProject.empty()) continue;

        nlohmann::json depDoc;
        try {
            if (!depVersion.empty() && SafeVersionId(depVersion)) {
                depDoc = FetchJson(settings, std::wstring(kApi) + L"/version/" +
                                                Utf8ToWide(depVersion),
                                   "前置版本");
            } else if (SafeVersionId(depProject)) {
                const nlohmann::json list =
                    FetchJson(settings, std::wstring(kApi) + L"/project/" + Utf8ToWide(depProject) +
                                            L"/version" + VersionQuery(gameVersion, loader),
                              "前置版本列表");
                if (!list.is_array() || list.empty()) {
                    const nlohmann::json info = DependencyProjectInfo(settings, depProject);
                    std::string label = info.is_object() ? info.value("title", std::string()) : std::string();
                    if (label.empty()) label = depProject;
                    throw std::runtime_error("缺少必需前置 " + label + "：没有适配当前游戏版本/加载器的文件");
                }
                depDoc = list.front();
            }
        } catch (const std::exception& error) {
            const std::string message = error.what();
            if (message.rfind("缺少必需前置", 0) == 0) throw;
            const nlohmann::json info = DependencyProjectInfo(settings, depProject);
            std::string label = info.is_object() ? info.value("title", std::string()) : std::string();
            if (label.empty()) label = depProject.empty() ? depVersion : depProject;
            throw std::runtime_error("必需前置 " + label + " 查询失败：" + message);
        }
        if (!depDoc.is_object()) throw std::runtime_error("必需前置版本信息无效");

        // 真实身份判断：读目标目录已安装 jar 的 modId，项目 slug/标题对应上即视为已满足，
        // 不要求文件名或版本号完全相同，也不会因用户改过文件名而重复下载。
        {
            const std::string actualProject = !depProject.empty() ? depProject : StrOf(depDoc, "project_id");
            const nlohmann::json info = DependencyProjectInfo(settings, actualProject);
            const std::string title = info.is_object() ? info.value("title", std::string()) : std::string();
            const std::string slug = info.is_object() ? info.value("slug", std::string()) : std::string();
            if (DependencySatisfied(dir, actualProject, slug, title)) {
                InstallDependencies(settings, dir, depDoc, gameVersion, loader, cancel, progress,
                                    depth + 1, installed, skipped);
                continue;
            }
        }

        std::string url, name, sha1;
        uint64_t size = 0;
        if (!FileInfo(depDoc, &url, &name, &size, &sha1)) {
            throw std::runtime_error("必需前置 " + depProject + " 没有可下载文件");
        }
        for (char& ch : name) {
            if (ch == '/' || ch == '\\' || ch == ':' || ch == '\0') ch = '_';
        }
        if (name.empty() || name == "." || name == "..") continue;

        const std::wstring dest = fs::Join(dir, Utf8ToWide(name));
        if (fs::Exists(dest)) {
            // 已经装过，但仍要往下钻一层：它的前置可能还没装
            InstallDependencies(settings, dir, depDoc, gameVersion, loader, cancel, progress,
                                depth + 1, installed, skipped);
            continue;
        }

        if (progress) {
            progress(nlohmann::json{{"stage", "dependency"},
                                    {"fileName", name},
                                    {"percent", 0},
                                    {"finished", false}});
        }
        std::wstring error;
        if (!DownloadTo(settings, url, dest, sha1, cancel, &error)) {
            if (cancel && cancel->load()) throw std::runtime_error("下载已取消");
            throw std::runtime_error("必需前置下载失败：" + name +
                                     (error.empty() ? std::string() : "（" + WideToUtf8(error) + "）"));
        }
        if (installed) installed->push_back(name);
        InstallDependencies(settings, dir, depDoc, gameVersion, loader, cancel, progress,
                            depth + 1, installed, skipped);
    }
}

}  // namespace

nlohmann::json Install(const nlohmann::json& settings, const std::wstring& gameDir,
                       const nlohmann::json& payload, std::atomic<bool>* cancel,
                       const InstallProgressFn& progress) {
    std::lock_guard<std::recursive_mutex> instanceLock(InstanceOperationMutex());
    const std::string projectType = payload.value("projectType", std::string("mod"));
    const std::string versionId = payload.value("versionId", std::string());
    const std::string projectId = payload.value("projectId", std::string());
    const std::string targetVersionId = payload.value("targetVersionId", std::string());

    // 前端没带筛选条件时，从目标实例推出来
    std::string gameVersionEff = payload.value("gameVersion", std::string());
    std::string loaderEff = payload.value("loader", std::string());
    BaseInfoOf(gameDir, targetVersionId, &gameVersionEff, &loaderEff);

    if (versionId.empty() && projectId.empty()) {
        throw std::runtime_error("缺少要安装的项目或版本");
    }
    // versionId 会拼进 /version/<id>：只允许 Modrinth ID 的字符集，
    // 别让 "../"、"?query" 之类把请求引到同主机的其他接口上
    if (!versionId.empty() && !SafeVersionId(versionId)) {
        throw std::runtime_error("版本 ID 非法");
    }

    // 拿到具体版本：给了 versionId 就直接用，否则取该项目最新的一个版本
    std::string downloadUrl;
    std::string fileName;
    std::string expectedSha1;
    uint64_t expectedSize = 0;  // Modrinth 返回的文件大小，用来算下载百分比
    std::string chosenVersionId = versionId;
    nlohmann::json mainVersion;  // 用来读 dependencies

    if (chosenVersionId.empty()) {
        if (!SafeVersionId(projectId)) throw std::runtime_error("项目 ID 非法");
        const std::string gameVersion = payload.value("gameVersion", gameVersionEff);
        const std::string loader = payload.value("loader", loaderEff);
        const std::wstring url = std::wstring(kApi) + L"/project/" + Utf8ToWide(projectId) +
                                 L"/version" + VersionQuery(gameVersion, loader);
        const nlohmann::json list = FetchJson(settings, url, "版本列表");
        if (!list.is_array() || list.empty()) {
            throw std::runtime_error(
                gameVersion.empty()
                    ? "该项目没有可下载的版本"
                    : "该项目没有适配 " + gameVersion +
                          (loader.empty() || loader == "vanilla" ? "" : " / " + loader) + " 的版本");
        }
        const nlohmann::json* file = PrimaryFile(list.front());
        if (!file) throw std::runtime_error("该项目的最新版本没有可下载文件");
        mainVersion = list.front();
        chosenVersionId = StrOf(list.front(), "id");
        downloadUrl = StrOf(*file, "url");
        fileName = StrOf(*file, "filename");
        expectedSize = (*file).value("size", 0ull);
        if ((*file).contains("hashes") && (*file)["hashes"].is_object()) {
            expectedSha1 = StrOf((*file)["hashes"], "sha1");
        }
    }

    // versionId 是 Modrinth 的版本 ID；用 /version/{id} 取下载地址
    if (downloadUrl.empty()) {
        const std::wstring url = std::wstring(kApi) + L"/version/" + Utf8ToWide(versionId);
        const nlohmann::json v = FetchJson(settings, url, "版本详情");
        mainVersion = v;
        const nlohmann::json* file = PrimaryFile(v);
        if (!file) throw std::runtime_error("该版本没有可下载文件");
        downloadUrl = StrOf(*file, "url");
        fileName = StrOf(*file, "filename");
        expectedSize = (*file).value("size", 0ull);
        if ((*file).contains("hashes") && (*file)["hashes"].is_object()) {
            expectedSha1 = StrOf((*file)["hashes"], "sha1");
        }
    }

    if (downloadUrl.empty()) throw std::runtime_error("无法解析下载地址");
    // 下载地址来自远端响应：限定 https + Modrinth CDN，避免这个命令被当成任意 URL 下载器
    {
        const std::string host = HostOf(downloadUrl);
        if (downloadUrl.rfind("https://", 0) != 0 ||
            (host != "cdn.modrinth.com" && host != "cdn-raw.modrinth.com")) {
            throw std::runtime_error("下载地址不在允许的域名内：" + host);
        }
    }
    if (fileName.empty()) fileName = "download.bin";
    // 文件名来自远端，做一次清洗，避免 ../../ 之类写穿目录
    for (char& ch : fileName) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '\0') ch = '_';
    }
    if (fileName == "." || fileName == "..") fileName = "download.bin";

    bool isolated = false;
    const std::wstring dir = TargetDir(settings, gameDir, projectType, targetVersionId, &isolated);
    if (!fs::EnsureDir(dir)) {
        throw std::runtime_error("无法创建目录：" + WideToUtf8(dir));
    }

    // 必需前置不再自动连带安装：版本弹窗会按真实 modId 标出缺失项，由用户点击“跳转”
    // 到前置自己的版本列表手动安装。这里只下载用户明确选择的目标内容。
    std::vector<std::string> depsInstalled;
    nlohmann::json depsSkipped = nlohmann::json::array();
    if (cancel && cancel->load()) throw std::runtime_error("下载已取消");

    const std::wstring dest = fs::Join(dir, Utf8ToWide(fileName));
    std::wstring error;
    std::atomic<uint64_t> downloaded{0};
    // 分段下载会让 onChunk 被多个线程并发调用：用原子量累计，进度按 120ms 节流上报，
    // 速度用"上次上报点 → 现在"的字节差算，前端直接显示 KB/s。
    std::mutex progressMutex;
    uint64_t lastBytes = 0;
    uint64_t lastTick = platform::NowMs();
    const auto onChunk = [&](uint64_t delta) {
        const uint64_t bytes = downloaded.fetch_add(delta) + delta;
        if (!progress) return;
        std::lock_guard<std::mutex> lock(progressMutex);
        const uint64_t now = platform::NowMs();
        if (now - lastTick < 120 && (expectedSize == 0 || bytes < expectedSize)) return;
        const double seconds = (now - lastTick) / 1000.0;
        const double speed = seconds > 0 ? (bytes - lastBytes) / seconds : 0.0;
        lastTick = now;
        lastBytes = bytes;
        const double percent =
            expectedSize > 0 ? std::min(99.0, bytes * 100.0 / static_cast<double>(expectedSize))
                             : 0.0;
        progress(nlohmann::json{{"stage", "download"},
                                {"percent", percent},
                                {"fileName", fileName},
                                {"downloadedBytes", bytes},
                                {"totalBytes", expectedSize},
                                {"speed", static_cast<uint64_t>(speed)},
                                {"finished", false}});
    };

    if (!net::GetFileParallel(Utf8ToWide(downloadUrl), dest, settings, &error, onChunk, cancel)) {
        if (cancel && cancel->load()) throw std::runtime_error("下载已取消");
        throw std::runtime_error("下载失败" + (error.empty() ? "" : "：" + WideToUtf8(error)));
    }

    if (progress) {
        const uint64_t bytes = downloaded.load();
        progress(nlohmann::json{{"stage", "download"},
                                {"percent", 100},
                                {"fileName", fileName},
                                {"downloadedBytes", bytes},
                                {"totalBytes", expectedSize ? expectedSize : bytes},
                                {"speed", 0},
                                {"finished", true}});
    }

    // Modrinth 响应自带 sha1：拿到就校验，不符删掉，防止 CDN 上的文件被换
    if (expectedSha1.size() == 40) {
        if (crypto::Sha1FileHex(dest) != expectedSha1) {
            fs::DeleteTree(dest);
            throw std::runtime_error("下载的文件校验失败（sha1 不符），已删除，请重试");
        }
    }

    return nlohmann::json{{"ok", true},
                          {"path", WideToUtf8(dest)},
                          {"fileName", fileName},
                          {"id", chosenVersionId},
                          {"dependencies", depsInstalled},
                          {"skippedDependencies", depsSkipped},
                          {"projectType", projectType},
                          {"targetVersionId", targetVersionId},
                          {"isolated", isolated}};
}

nlohmann::json Installed(const nlohmann::json& settings, const std::wstring& gameDir,
                         const std::string& targetVersionId) {
    nlohmann::json out = nlohmann::json::object();
    for (const char* type : {"mod", "resourcepack", "shader"}) {
        const std::wstring dir = TargetDir(settings, gameDir, type, targetVersionId, nullptr);
        nlohmann::json files = nlohmann::json::array();
        for (const auto& path : fs::ListFiles(dir, false)) {
            const std::wstring name = fs::BaseName(path);
            // 只认 .jar / .zip 这类可识别的内容文件
            const std::wstring lower = name;
            if (lower.size() < 4) continue;
            if (!fs::Exists(path)) continue;
            files.push_back(WideToUtf8(name));
        }
        out[type] = files;
    }
    return out;
}

nlohmann::json Icon(const nlohmann::json& settings, const nlohmann::json& payload) {
    const std::string iconUrl = payload.value("iconUrl", std::string());
    if (iconUrl.empty()) return nlohmann::json(nullptr);
    // 只允许 Modrinth 与 CurseForge(ForgeCDN) 的图标 CDN，避免这个命令被当成任意 URL 抓取器
    const std::string iconHost = HostOf(iconUrl);
    auto endsWith = [](const std::string& s, const char* suffix) {
        const size_t n = std::strlen(suffix);
        return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
    };
    if (iconUrl.rfind("https://", 0) == 0 && endsWith(iconHost, "forgecdn.net")) {
        // CurseForge 图标
    } else if (iconUrl.find("https://cdn.modrinth.com/") != 0 &&
               iconUrl.find("https://cdn-raw.modrinth.com/") != 0) {
        return nlohmann::json(nullptr);
    }

    // 直接下到内存：搜索页一次要取几十个图标，走"临时文件 + 读回 + 删掉"每个图标
    // 要多做 3 次磁盘往返，完全没必要。
    std::string bytes;
    std::wstring error;
    if (!net::GetText(Utf8ToWide(iconUrl), settings, bytes, &error)) {
        return nlohmann::json(nullptr);
    }
    if (bytes.empty()) return nlohmann::json(nullptr);

    std::string mime = "image/png";
    if (bytes.size() > 3 && static_cast<unsigned char>(bytes[0]) == 0xFF &&
        static_cast<unsigned char>(bytes[1]) == 0xD8) {
        mime = "image/jpeg";
    }
    return nlohmann::json("data:" + mime + ";base64," + crypto::Base64Encode(bytes));
}

// ---------------------------------------------------------------------------
// 本地内容管理
// ---------------------------------------------------------------------------

namespace {

// 用户传进来的文件名只允许是目录里的一个条目，不能带分隔符或 ..
bool SafeContentName(const std::string& name) {
    if (name.empty() || name.size() > 200) return false;
    if (name == "." || name == "..") return false;
    for (char ch : name) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '\0') return false;
    }
    return true;
}

bool EndsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string LowerAscii(std::string text) {
    for (char& ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return text;
}

// 读 zip 的中央目录，只为拿条目名列表（不解压、不碰数据区）。
// 模组 jar 动辄几十 MB，全量读进内存没必要：先读尾部 128KB 找 EOCD，
// 再只读中央目录那一段。
std::vector<std::string> ZipEntryNames(const std::wstring& path) {
    std::vector<std::string> names;
    std::ifstream in(fs::ToPath(path), std::ios::binary);
    if (!in) return names;

    in.seekg(0, std::ios::end);
    const std::streamoff total = in.tellg();
    if (total < 22) return names;

    const std::streamoff tailLen = std::min<std::streamoff>(total, 131072);
    std::string tail(static_cast<size_t>(tailLen), '\0');
    in.seekg(total - tailLen, std::ios::beg);
    in.read(tail.data(), static_cast<std::streamsize>(tailLen));

    // 从后往前找 EOCD：0x06054b50
    std::streamoff eocd = -1;
    for (std::streamoff i = tailLen - 22; i >= 0; --i) {
        const auto* p = reinterpret_cast<const unsigned char*>(tail.data() + i);
        if (p[0] == 0x50 && p[1] == 0x4B && p[2] == 0x05 && p[3] == 0x06) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) return names;

    const auto* e = reinterpret_cast<const unsigned char*>(tail.data() + eocd);
    auto le16 = [](const unsigned char* p) { return static_cast<uint32_t>(p[0] | (p[1] << 8)); };
    auto le32 = [](const unsigned char* p) {
        return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) |
                                     (static_cast<uint32_t>(p[3]) << 24));
    };
    const uint32_t count = le16(e + 10);
    const uint32_t cdSize = le32(e + 12);
    const uint32_t cdOffset = le32(e + 16);
    if (cdSize == 0 || cdSize > 32u * 1024 * 1024) return names;

    std::string cd(cdSize, '\0');
    in.seekg(cdOffset, std::ios::beg);
    in.read(cd.data(), static_cast<std::streamsize>(cdSize));
    if (!in) return names;

    size_t pos = 0;
    for (uint32_t i = 0; i < count && pos + 46 <= cd.size(); ++i) {
        const auto* p = reinterpret_cast<const unsigned char*>(cd.data() + pos);
        if (!(p[0] == 0x50 && p[1] == 0x4B && p[2] == 0x01 && p[3] == 0x02)) break;
        const uint32_t nameLen = le16(p + 28);
        const uint32_t extraLen = le16(p + 30);
        const uint32_t commentLen = le16(p + 32);
        if (pos + 46 + nameLen > cd.size()) break;
        names.emplace_back(cd.substr(pos + 46, nameLen));
        pos += 46 + nameLen + extraLen + commentLen;
    }
    return names;
}

std::string NormalizeModIdentity(const std::string& text) {
    std::string out;
    for (unsigned char ch : text) {
        if (std::isalnum(ch)) out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

// 读取 jar 中 fabric.mod.json / quilt.mod.json / mods.toml 的 modId（含 provides）。
std::set<std::string> JarModIdentities(const std::wstring& path) {
    std::set<std::string> ids;
#ifdef _WIN32
    const std::vector<std::string> entries = ZipEntryNames(path);
    std::vector<std::string> members;
    for (const char* wanted : {"fabric.mod.json", "quilt.mod.json",
                               "META-INF/neoforge.mods.toml", "META-INF/mods.toml"}) {
        for (const auto& entry : entries) {
            if (entry == wanted) members.push_back(entry);
        }
    }
    for (const auto& member : members) {
        std::string text;
        int code = -1;
        std::wstring err;
        if (!proc::RunCapture(TarExe(), {L"-xOf", path, Utf8ToWide(member)}, fs::ParentDir(path),
                              3000, &code, &err, &text) ||
            code != 0 || text.empty()) {
            continue;
        }
        auto add = [&](const std::string& value) {
            const std::string norm = NormalizeModIdentity(value);
            if (!norm.empty()) ids.insert(norm);
        };
        if (member == "fabric.mod.json" || member == "quilt.mod.json") {
            const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
            if (!doc.is_object()) continue;
            if (doc.contains("id") && doc["id"].is_string()) add(doc["id"].get<std::string>());
            if (doc.contains("quilt_loader") && doc["quilt_loader"].is_object() &&
                doc["quilt_loader"].contains("id") && doc["quilt_loader"]["id"].is_string()) {
                add(doc["quilt_loader"]["id"].get<std::string>());
            }
            if (doc.contains("provides") && doc["provides"].is_array()) {
                for (const auto& p : doc["provides"]) if (p.is_string()) add(p.get<std::string>());
            }
        } else {
            std::istringstream stream(text);
            std::string line;
            while (std::getline(stream, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const size_t first = line.find_first_not_of(" \t");
                if (first == std::string::npos) continue;
                std::string trimmed = line.substr(first);
                if (trimmed.empty() || trimmed[0] == '#') continue;
                if (trimmed.rfind("modId", 0) != 0) continue;
                const size_t eq = trimmed.find('=');
                if (eq == std::string::npos) continue;
                std::string value = trimmed.substr(eq + 1);
                const size_t q1 = value.find('"');
                if (q1 == std::string::npos) {
                    const size_t q2 = value.find('\'');
                    if (q2 == std::string::npos) continue;
                    const size_t end = value.find('\'', q2 + 1);
                    if (end != std::string::npos) add(value.substr(q2 + 1, end - q2 - 1));
                } else {
                    const size_t end = value.find('"', q1 + 1);
                    if (end != std::string::npos) add(value.substr(q1 + 1, end - q1 - 1));
                }
            }
        }
    }
#else
    (void)path;
#endif
    return ids;
}

bool DependencySatisfied(const std::wstring& dir, const std::string& projectId,
                         const std::string& slug, const std::string& title) {
    std::set<std::string> wanted;
    for (const std::string& raw : {slug, title, projectId}) {
        const std::string norm = NormalizeModIdentity(raw);
        if (norm.empty()) continue;
        wanted.insert(norm);
        // 常见项目 slug 带 -api 后缀（architectury-api），而 jar 内 modId 是 architectury。
        if (norm.size() > 5 && norm.compare(norm.size() - 3, 3, "api") == 0) {
            wanted.insert(norm.substr(0, norm.size() - 3));
        }
    }
    if (wanted.empty()) return false;
    std::vector<std::wstring> candidates;
    std::vector<std::wstring> rest;
    for (const auto& path : fs::ListFiles(dir, false)) {
        const std::string lower = LowerAscii(WideToUtf8(fs::BaseName(path)));
        if (!EndsWith(lower, ".jar")) continue;  // 跳过 .disabled 与资源包
        const std::string normName = NormalizeModIdentity(lower);
        bool candidate = false;
        for (const auto& token : wanted) {
            if (!token.empty() && normName.find(token) != std::string::npos) {
                candidate = true;
                break;
            }
        }
        if (candidate) candidates.push_back(path);
        else rest.push_back(path);
    }
    auto matches = [&](const std::wstring& path) {
        const std::set<std::string> ids = JarModIdentities(path);
        for (const auto& id : ids) if (wanted.count(id)) return true;
        return false;
    };
    for (const auto& path : candidates) if (matches(path)) return true;
    // 文件名被改过或命名完全不同：再按真实 modId 扫描其余 jar。
    for (const auto& path : rest) if (matches(path)) return true;
    return false;
}

// 按 jar 里的元数据文件判断加载器。PCL 也是这么识别的：
// fabric.mod.json / quilt.mod.json / neoforge.mods.toml / mods.toml。
// mods.toml 在 NeoForge 1.20.x 也还可能出现，所以 neoforge 优先判。
std::string DetectLoader(const std::wstring& path, const std::string& fileName) {
    const std::string lower = LowerAscii(fileName);
    if (!EndsWith(lower, ".jar")) return std::string();
    const std::vector<std::string> entries = ZipEntryNames(path);
    bool hasNeo = false;
    bool hasForge = false;
    for (const auto& name : entries) {
        if (name == "fabric.mod.json") return "fabric";
        if (name == "quilt.mod.json") return "quilt";
        if (name == "META-INF/neoforge.mods.toml") hasNeo = true;
        if (name == "META-INF/mods.toml") hasForge = true;
    }
    if (hasNeo) return "neoforge";
    if (hasForge) return "forge";
    return std::string();
}

// options.txt 里的 resourcePacks 是一行 JSON 数组：resourcePacks:["vanilla","file/a.zip"]
std::vector<std::string> ReadPackList(const std::string& text) {
    std::vector<std::string> out;
    std::string line;
    std::istringstream stream(text);
    while (std::getline(stream, line)) {
        if (line.rfind("resourcePacks:", 0) != 0) continue;
        std::string value = line.substr(14);
        while (!value.empty() && (value.back() == '\r' || value.back() == '\n')) value.pop_back();
        // 改见过老版本写成空格分隔的纯文本，两种都认
        if (!value.empty() && value.front() == '[') {
            const auto doc = nlohmann::json::parse(value, nullptr, false);
            if (doc.is_array()) {
                for (const auto& item : doc) {
                    if (item.is_string()) out.push_back(item.get<std::string>());
                }
            }
        } else {
            std::istringstream words(value);
            std::string word;
            while (words >> word) out.push_back(word);
        }
        break;
    }
    return out;
}

std::string WritePackList(const std::string& text, const std::vector<std::string>& packs) {
    nlohmann::json array = nlohmann::json::array();
    for (const auto& pack : packs) array.push_back(pack);
    const std::string line = "resourcePacks:" + array.dump();

    std::string out;
    bool replaced = false;
    std::istringstream stream(text);
    std::string current;
    while (std::getline(stream, current)) {
        if (!current.empty() && current.back() == '\r') current.pop_back();
        if (!replaced && current.rfind("resourcePacks:", 0) == 0) {
            out += line + "\n";
            replaced = true;
        } else {
            out += current + "\n";
        }
    }
    if (!replaced) out += line + "\n";
    return out;
}

// Iris 的当前光影写在 config/iris.properties 的 shaderPack=<文件名>，空值 = 关闭
constexpr wchar_t kIrisConfig[] = L"config\\iris.properties";

std::string ReadIrisShader(const std::wstring& runtimeDir) {
    const std::string raw = fs::ReadText(fs::Join(runtimeDir, kIrisConfig));
    std::istringstream stream(raw);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("shaderPack=", 0) == 0) return line.substr(11);
    }
    return std::string();
}

bool WriteIrisShader(const std::wstring& runtimeDir, const std::string& pack) {
    const std::wstring path = fs::Join(runtimeDir, kIrisConfig);
    const std::string raw = fs::ReadText(path);
    std::string out;
    bool replaced = false;
    std::istringstream stream(raw);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!replaced && line.rfind("shaderPack=", 0) == 0) {
            out += "shaderPack=" + pack + "\n";
            replaced = true;
        } else {
            out += line + "\n";
        }
    }
    if (!replaced) {
        if (!out.empty() && out.back() != '\n') out += "\n";
        out += "shaderPack=" + pack + "\n";
    }
    return fs::WriteTextAtomic(path, out);
}

}  // namespace

nlohmann::json LocalList(const nlohmann::json& settings, const std::wstring& gameDir,
                         const nlohmann::json& payload) {
    const std::string projectType = payload.value("projectType", std::string("mod"));
    const std::string targetVersionId = payload.value("targetVersionId", std::string());

    bool isolated = false;
    const std::wstring dir = TargetDir(settings, gameDir, projectType, targetVersionId, &isolated);
    // 每个版本只列出并管理自己的目录，不再把公共目录里的文件混进来
    std::vector<std::wstring> dirs{dir};
    const bool runtimeIsolated =
        !targetVersionId.empty() && SafeVersionId(targetVersionId) &&
        InstanceIsolated(settings, gameDir, targetVersionId);
    const std::wstring runtimeDir = runtimeIsolated
                                        ? fs::Join(fs::Join(gameDir, L"versions"),
                                                   Utf8ToWide(targetVersionId))
                                        : gameDir;
    const std::string optionsText = fs::ReadText(fs::Join(runtimeDir, L"options.txt"));
    const std::vector<std::string> enabledPacks = ReadPackList(optionsText);
    const std::string currentShader = ReadIrisShader(runtimeDir);

    nlohmann::json items = nlohmann::json::array();
    for (size_t d = 0; d < dirs.size(); ++d) {
        for (const auto& path : fs::ListFiles(dirs[d], false)) {
            const std::string name = WideToUtf8(fs::BaseName(path));
            const std::string lower = LowerAscii(name);
            // 只认内容文件，别把 .txt 之类也列出来
            const bool content =
                EndsWith(lower, ".jar") || EndsWith(lower, ".zip") || EndsWith(lower, ".litemod") ||
                EndsWith(lower, ".jar.disabled") || EndsWith(lower, ".zip.disabled") ||
                EndsWith(lower, ".disabled");
            if (!content) continue;

            const bool disabled = EndsWith(lower, ".disabled");
            const std::string shown = disabled ? name.substr(0, name.size() - 9) : name;
            nlohmann::json item{{"name", shown},
                                {"fileName", name},
                                {"disabled", disabled},
                                {"size", fs::FileSize(path)},
                                {"scope", d == 0 && isolated ? "instance" : "shared"}};
            if (projectType == "mod") {
                // 判断加载器要先知道真实文件（禁用的也能读，名字带 .disabled 而已）
                item["loader"] = DetectLoader(path, shown);
                item["enabled"] = !disabled;
            } else if (projectType == "resourcepack") {
                bool on = false;
                for (const auto& pack : enabledPacks) {
                    if (pack == "file/" + shown) on = true;
                }
                item["enabled"] = on;
            } else {
                item["selected"] = !currentShader.empty() && currentShader == shown;
                item["enabled"] = !currentShader.empty() && currentShader == shown;
            }
            items.push_back(item);
        }
    }

    std::sort(items.begin(), items.end(), [](const nlohmann::json& a, const nlohmann::json& b) {
        return a.value("fileName", std::string()) < b.value("fileName", std::string());
    });

    return nlohmann::json{{"dir", WideToUtf8(dir)}, {"isolated", isolated}, {"items", items}};
}

nlohmann::json SetEnabled(const nlohmann::json& settings, const std::wstring& gameDir,
                          const nlohmann::json& payload) {
    const std::string projectType = payload.value("projectType", std::string("mod"));
    const std::string targetVersionId = payload.value("targetVersionId", std::string());
    const std::string name = payload.value("name", std::string());
    const bool want = payload.value("enabled", true);
    if (!SafeContentName(name)) throw std::runtime_error("文件名非法");

    bool isolated = false;
    const std::wstring dir = TargetDir(settings, gameDir, projectType, targetVersionId, &isolated);
    const std::wstring runtimeDir = RuntimeDirFor(settings, gameDir, targetVersionId);

    if (projectType == "mod") {
        const std::wstring plain = fs::Join(dir, Utf8ToWide(name));
        const std::wstring renamed = plain + L".disabled";
        if (want) {
            if (!fs::Exists(renamed)) throw std::runtime_error("找不到已禁用的这个模组");
            fs::MoveFile(renamed, plain, true);
        } else {
            if (!fs::Exists(plain)) throw std::runtime_error("找不到这个模组");
            fs::MoveFile(plain, renamed, true);
        }
        return nlohmann::json{{"ok", true}, {"enabled", want}};
    }

    if (projectType == "resourcepack") {
        const std::wstring optionsPath = fs::Join(runtimeDir, L"options.txt");
        const std::string raw = fs::ReadText(optionsPath);
        std::vector<std::string> packs = ReadPackList(raw);
        const std::string entry = "file/" + name;
        packs.erase(std::remove(packs.begin(), packs.end(), entry), packs.end());
        if (want) packs.insert(packs.begin(), entry);
        // options.txt 不存在时也该建出来，否则游戏里永远开不起来
        if (!fs::WriteTextAtomic(optionsPath, WritePackList(raw, packs))) {
            throw std::runtime_error("无法写入 options.txt");
        }
        return nlohmann::json{{"ok", true}, {"enabled", want}};
    }

    // 光影：启用 = 设为当前光影，关闭 = 清空
    if (!WriteIrisShader(runtimeDir, want ? name : std::string())) {
        throw std::runtime_error("无法写入光影配置");
    }
    return nlohmann::json{{"ok", true}, {"enabled", want}};
}

nlohmann::json Remove(const nlohmann::json& settings, const std::wstring& gameDir,
                      const nlohmann::json& payload) {
    const std::string projectType = payload.value("projectType", std::string("mod"));
    const std::string targetVersionId = payload.value("targetVersionId", std::string());
    if (!payload.contains("names") || !payload["names"].is_array()) {
        throw std::runtime_error("缺少要删除的文件");
    }

    bool isolated = false;
    const std::wstring dir = TargetDir(settings, gameDir, projectType, targetVersionId, &isolated);
    const std::wstring runtimeDir = RuntimeDirFor(settings, gameDir, targetVersionId);

    nlohmann::json removed = nlohmann::json::array();
    nlohmann::json missing = nlohmann::json::array();
    std::vector<std::string> packsNeeded;
    for (const auto& entry : payload["names"]) {
        if (!entry.is_string()) continue;
        const std::string name = entry.get<std::string>();
        if (!SafeContentName(name)) continue;
        const std::wstring plain = fs::Join(dir, Utf8ToWide(name));
        const std::wstring disabled = plain + L".disabled";
        bool done = false;
        if (fs::Exists(plain) && fs::DeleteTree(plain)) done = true;
        if (fs::Exists(disabled) && fs::DeleteTree(disabled)) done = true;
        if (done) {
            removed.push_back(name);
            packsNeeded.push_back(name);
        } else {
            missing.push_back(name);
        }
    }

    // 删掉的资源包要从 options.txt 里摘掉，不然下次进游戏会报"资源包丢失"
    if (projectType == "resourcepack" && !packsNeeded.empty()) {
        const std::wstring optionsPath = fs::Join(runtimeDir, L"options.txt");
        const std::string raw = fs::ReadText(optionsPath);
        std::vector<std::string> packs = ReadPackList(raw);
        for (const auto& name : packsNeeded) {
            const std::string entry = "file/" + name;
            packs.erase(std::remove(packs.begin(), packs.end(), entry), packs.end());
        }
        fs::WriteTextAtomic(optionsPath, WritePackList(raw, packs));
    }

    return nlohmann::json{{"ok", missing.empty()}, {"removed", removed}, {"missing", missing}};
}

}  // namespace voxel::mods
