#include "modpack.h"

#include "config.h"
#include "crypto.h"
#include "fs.h"
#include "installer.h"
#include "loader.h"
#include "proc.h"
#include "util.h"
#include "vmeta.h"

#include "../net/http.h"
#include "platform/os.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace voxel::modpack {
namespace {

namespace stdfs = std::filesystem;

// 所有整合包导入串行执行：两个导入同时 UniqueInstanceId 可能拿到同名，也会互相删对方半成品。
std::mutex g_modpackImportMutex;
constexpr wchar_t kInstallingMarker[] = L".voxel-installing";

// 临时目录 RAII：任何提前 return/throw 都会清理（旧代码多处漏删临时包）。
struct TempDirGuard {
    std::wstring path;
    ~TempDirGuard() {
        if (!path.empty()) fs::DeleteTree(path);
    }
};

// 回滚失败的新建实例：文件句柄/杀软短暂占用时重试；若仍删不干净必须补回安装中标记，
// 保证版本列表永远不暴露半成品。进程异常退出也会留下该标记。
void RollbackFailedImport(const std::wstring& dir) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (fs::DeleteTree(dir)) return;
        if (!fs::Exists(dir)) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(120 * (attempt + 1)));
    }
    if (fs::Exists(dir)) {
        fs::EnsureDir(dir);
        fs::WriteTextAtomic(fs::Join(dir, kInstallingMarker), "installing");
    }
}

bool EndsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// 把一段下载的 0~100% 映射到整体进度的 [base, base+span]，
// 免得整合包安装时进度条走完一遍又从头开始。
ProgressFn ScaledProgress(const ProgressFn& sink, double base, double span) {
    if (!sink) return nullptr;
    return [sink, base, span](nlohmann::json data) {
        if (data.contains("percent") && data["percent"].is_number()) {
            const double percent = std::clamp(data["percent"].get<double>(), 0.0, 100.0);
            data["percent"] = base + percent * span / 100.0;
        }
        sink(data);
    };
}

std::string SanitizeId(std::string text) {
    for (char& ch : text) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' ||
            ch == '<' || ch == '>' || ch == '|' || ch == '\0') {
            ch = '-';
        }
    }
    while (!text.empty() && (text.front() == ' ' || text.front() == '.')) text.erase(text.begin());
    while (!text.empty() && (text.back() == ' ' || text.back() == '.')) text.pop_back();
    if (text.size() > 64) text.resize(64);
    return text;
}

bool Unzip(const std::wstring& archive, const std::wstring& dest, const std::wstring& member,
           int timeoutMs) {
    if (!fs::EnsureDir(dest)) return false;
    std::vector<std::wstring> args{L"-xf", archive, L"-C", dest};
    if (!member.empty()) args.push_back(member);
    int code = 0;
    std::wstring error;
    return proc::RunCapture(TarExe(), args, dest, timeoutMs, &code, &error) && code == 0;
}

bool CopyTree(const std::wstring& from, const std::wstring& to) {
    std::error_code ec;
    if (!stdfs::exists(fs::ToPath(from), ec)) return true;
    if (!fs::EnsureDir(to)) return false;
    stdfs::recursive_directory_iterator it(fs::ToPath(from), ec), end;
    if (ec) return false;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        const std::wstring relative =
            fs::FromPath(it->path().lexically_relative(fs::ToPath(from)));
        const std::wstring target = fs::Join(to, relative);
        std::error_code inner;
        if (it->is_directory(inner)) {
            fs::EnsureDir(target);
        } else if (it->is_regular_file(inner)) {
            fs::EnsureDir(fs::ParentDir(target));
            fs::CopyFile(fs::FromPath(it->path()), target, false);
        }
    }
    return true;
}

// Modrinth 的依赖键 → 本项目的加载器名
struct PackTarget {
    std::string loader;
    std::string loaderVersion;
    std::string gameVersion;
    std::string name;
    std::string packVersion;
    nlohmann::json files = nlohmann::json::array();
    bool fromManifest = false;
};

bool ReadIndex(const std::wstring& zip, const std::wstring& tempDir, PackTarget* target) {
    const std::wstring member = L"modrinth.index.json";
    if (!Unzip(zip, tempDir, member, 120000)) return false;
    const std::string raw = fs::ReadText(fs::Join(tempDir, member));
    if (raw.empty()) return false;
    const nlohmann::json doc = nlohmann::json::parse(raw, nullptr, false);
    if (!doc.is_object()) return false;

    target->name = doc.value("name", std::string());
    target->packVersion = doc.value("versionId", std::string());
    if (doc.contains("dependencies") && doc["dependencies"].is_object()) {
        const auto& deps = doc["dependencies"];
        target->gameVersion = deps.value("minecraft", std::string());
        if (deps.contains("neoforge")) {
            target->loader = "neoforge";
            target->loaderVersion = deps["neoforge"].get<std::string>();
        } else if (deps.contains("forge")) {
            target->loader = "forge";
            target->loaderVersion = deps["forge"].get<std::string>();
        } else if (deps.contains("fabric-loader")) {
            target->loader = "fabric";
            target->loaderVersion = deps["fabric-loader"].get<std::string>();
        } else if (deps.contains("quilt-loader")) {
            target->loader = "quilt";
            target->loaderVersion = deps["quilt-loader"].get<std::string>();
        }
    }
    if (doc.contains("files") && doc["files"].is_array()) target->files = doc["files"];
    target->fromManifest = true;
    return true;
}

// CurseForge 的 manifest.json：{ minecraft:{version, modLoaders:[{id:"forge-47.2.0"}]} }
bool ReadCurseManifest(const std::wstring& zip, const std::wstring& tempDir, PackTarget* target) {
    const std::wstring member = L"manifest.json";
    if (!Unzip(zip, tempDir, member, 120000)) return false;
    const std::string raw = fs::ReadText(fs::Join(tempDir, member));
    if (raw.empty()) return false;
    const nlohmann::json doc = nlohmann::json::parse(raw, nullptr, false);
    if (!doc.is_object() || !doc.contains("minecraft")) return false;

    target->name = doc.value("name", std::string());
    target->packVersion = doc.value("version", std::string());
    const auto& mc = doc["minecraft"];
    target->gameVersion = mc.value("version", std::string());
    if (mc.contains("modLoaders") && mc["modLoaders"].is_array()) {
        for (const auto& item : mc["modLoaders"]) {
            if (!item.is_object() || !item.value("primary", false)) continue;
            const std::string id = item.value("id", std::string());
            const size_t dash = id.find('-');
            if (dash == std::string::npos) continue;
            target->loader = id.substr(0, dash);
            target->loaderVersion = id.substr(dash + 1);
        }
    }
    // CurseForge 只给项目/文件 ID，不带直链，无法自动下载；这里只做本地文件导入
    target->fromManifest = true;
    return true;
}

// 没有清单时退回当前选中的游戏版本，总比什么都不做有用
std::string FallbackGameVersion(const nlohmann::json& settings) {
    std::string version = settings.value("version", std::string());
    if (version.empty()) return std::string();
    for (const char* suffix : {"-neoforge", "-fabric", "-quilt", "-forge"}) {
        const size_t pos = version.find(suffix);
        if (pos != std::string::npos) {
            version.resize(pos);
            break;
        }
    }
    // 只剩加载器版本号的情况（21.1.266 之类）就没法用了
    if (version.empty() || version.find('.') == std::string::npos) return std::string();
    return version;
}

std::wstring InstanceDirOf(const std::wstring& gameDir, const std::string& id) {
    return fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(id));
}

bool InstanceExists(const std::wstring& gameDir, const std::string& id) {
    return fs::Exists(fs::Join(InstanceDirOf(gameDir, id), Utf8ToWide(id) + L".json"));
}

std::string UniqueInstanceId(const std::wstring& gameDir, const std::string& base) {
    std::string id = base.empty() ? "modpack" : base;
    for (int n = 2; InstanceExists(gameDir, id); ++n) {
        id = base + "-" + std::to_string(n);
        if (n > 999) break;
    }
    return id;
}

// 原版整合包（没有加载器）也要有实例 json，否则启动器看不见它
void WriteVanillaInstance(const std::wstring& gameDir, const std::string& id,
                          const std::string& mc) {
    const std::wstring dir = InstanceDirOf(gameDir, id);
    fs::EnsureDir(dir);
    nlohmann::json profile{{"id", id}, {"type", "release"}};
    if (!mc.empty()) profile["inheritsFrom"] = mc;
    fs::WriteTextAtomic(fs::Join(dir, Utf8ToWide(id) + L".json"), profile.dump(2));
}

}  // namespace

nlohmann::json Import(const nlohmann::json& settings, const std::wstring& gameDir,
                      const std::wstring& zipPath, const std::string& customName,
                      std::atomic<bool>* cancel, const ProgressFn& progress) {
    if (!fs::Exists(zipPath)) throw std::runtime_error("找不到这个整合包文件");
    // 等待另一个导入时也响应取消；拿到锁后先检查一次，已取消的排队任务不应再开始写实例。
    std::unique_lock<std::mutex> importLock(g_modpackImportMutex, std::defer_lock);
    while (!importLock.try_lock()) {
        if (cancel && cancel->load()) throw std::runtime_error("已取消");
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    if (cancel && cancel->load()) throw std::runtime_error("已取消");
    std::lock_guard<std::recursive_mutex> instanceLock(InstanceOperationMutex());

    const std::wstring temp = fs::UniqueTempPath(L"voxel-modpack");
    TempDirGuard tempGuard{temp};
    std::string rollbackId;
    try {
    PackTarget target;
    const std::wstring indexDir = fs::Join(temp, L"index");
    bool manifestOk = ReadIndex(zipPath, indexDir, &target);
    if (!manifestOk) manifestOk = ReadCurseManifest(zipPath, indexDir, &target);
    if (!manifestOk) {
        target.gameVersion = FallbackGameVersion(settings);
        if (target.gameVersion.empty()) {
            fs::DeleteTree(temp);
            throw std::runtime_error(
                "这个 zip 里没有整合包清单（modrinth.index.json 或 manifest.json），"
                "也没法从当前版本推断游戏版本。请先选一个游戏版本再导入。");
        }
    }

    std::string baseName = customName.empty() ? target.name : customName;
    if (baseName.empty()) {
        baseName = WideToUtf8(fs::BaseName(zipPath));
        const size_t dot = baseName.find_last_of('.');
        if (dot != std::string::npos) baseName.resize(dot);
    }
    baseName = SanitizeId(baseName);
    if (baseName.empty()) baseName = "modpack";
    baseName = UniqueInstanceId(gameDir, baseName);

    if (progress) {
        progress(nlohmann::json{{"stage", "prepare"},
                                {"percent", 0},
                                {"name", baseName},
                                {"finished", false}});
    }

    // 有加载器就交给 loader 走标准安装，装出来的实例和手动装的一模一样
    std::string id = baseName;
    rollbackId = id;
    {
        const std::wstring stagingDir = InstanceDirOf(gameDir, id);
        fs::EnsureDir(stagingDir);
        fs::WriteTextAtomic(fs::Join(stagingDir, kInstallingMarker), "installing");
    }
    if (!target.loader.empty() && !target.gameVersion.empty() && target.loader != "quilt") {
        const nlohmann::json installed =
            loader::InstallLoader(settings, gameDir, target.gameVersion, target.loader,
                                 target.loaderVersion, baseName);
        id = installed.value("id", baseName);
        rollbackId = id;
    } else {
        WriteVanillaInstance(gameDir, id, target.gameVersion);
    }

    // 整合包实例同样独立化：清单和 jar 都落到自己目录，删原版父版本不受影响
    {
        std::wstring flattenError;
        FlattenInstance(gameDir, settings, id, &flattenError);
    }

    // PCL 的整合包也强制开版本隔离：包里的 mods / 存档 / 配置都放实例目录，
    // 不然会和公共 mods 混在一起，换个整合包就互相打架
    {
        vmeta::Meta meta = vmeta::Load(id);
        meta.isolation = "on";
        vmeta::Save(id, meta);
    }

    // 安装期一次性把游戏本体装完（库、资源对象、natives），
    // 不能等到点启动才从头下载：那样用户刚"装好"的整合包还得再等一遍。
    // 这一段占整体进度 0~72%，后面的整合包文件用 72~96%。
    {
        std::wstring ensureError;
        if (!EnsureInstance(gameDir, settings, id, cancel, ScaledProgress(progress, 0.0, 72.0),
                            &ensureError)) {
            if (cancel && cancel->load()) throw std::runtime_error("已取消");
            throw std::runtime_error("游戏本体安装失败：" + WideToUtf8(ensureError));
        }
    }

    const std::wstring dir = InstanceDirOf(gameDir, id);

    // 按清单下载文件
    int total = 0;
    for (const auto& file : target.files) {
        if (!file.is_object()) continue;
        // env.client == unsupported 的是服务端专用文件，客户端不该装
        if (file.contains("env") && file["env"].is_object() &&
            file["env"].value("client", std::string()) == "unsupported") {
            continue;
        }
        ++total;
    }

    nlohmann::json installedFiles = nlohmann::json::array();
    nlohmann::json failedFiles = nlohmann::json::array();
    int done = 0;
    for (const auto& file : target.files) {
        if (cancel && cancel->load()) {
            fs::DeleteTree(temp);
            throw std::runtime_error("已取消");
        }
        if (!file.is_object()) continue;
        if (file.contains("env") && file["env"].is_object() &&
            file["env"].value("client", std::string()) == "unsupported") {
            continue;
        }
        const std::string path = file.value("path", std::string());
        if (path.empty() || path.find("..") != std::string::npos) continue;
        if (!file.contains("downloads") || !file["downloads"].is_array() ||
            file["downloads"].empty()) {
            continue;
        }
        const std::string url = file["downloads"].front().get<std::string>();
        const std::wstring dest = fs::Join(dir, Utf8ToWide(path));
        fs::EnsureDir(fs::ParentDir(dest));

        if (fs::Exists(dest) && fs::FileSize(dest) == file.value("fileSize", 0ull)) {
            installedFiles.push_back(path);
            ++done;
            continue;
        }

        if (progress) {
            progress(nlohmann::json{{"stage", "download"},
                                    {"percent", 72.0 + (total ? done * 24.0 / total : 0)},
                                    {"fileName", path},
                                    {"finished", false}});
        }
        std::wstring error;
        if (!net::GetFileParallel(Utf8ToWide(url), dest, settings, &error, {}, cancel)) {
            if (cancel && cancel->load()) throw std::runtime_error("已取消");
            // 必需文件下载失败不能静默跳过：旧逻辑记入 failedFiles 后仍返回成功并留下实例，
            // 启动时 Fabric 才发现缺少 fabric-api 等前置。现在直接失败并回滚整个安装。
            const std::string why = error.empty() ? std::string("下载失败") : WideToUtf8(error);
            throw std::runtime_error("整合包文件下载失败：" + path + "（" + why + "）");
        }
        // 有 sha1 就校验，防止 CDN 被换文件
        if (file.contains("hashes") && file["hashes"].is_object()) {
            const std::string sha1 = file["hashes"].value("sha1", std::string());
            if (sha1.size() == 40 && crypto::Sha1FileHex(dest) != sha1) {
                fs::DeleteTree(dest);
                throw std::runtime_error("整合包文件校验失败：" + path);
            }
        }
        installedFiles.push_back(path);
        ++done;
    }

    if (cancel && cancel->load()) throw std::runtime_error("已取消");

    // 覆盖目录：overrides 所有平台都要，client-overrides 只进客户端
    if (progress) {
        progress(nlohmann::json{{"stage", "extract"}, {"percent", 97}, {"finished", false}});
    }
    for (const wchar_t* name : {L"overrides", L"client-overrides"}) {
        const std::wstring unpack = fs::Join(temp, L"overrides");
        fs::DeleteTree(unpack);
        if (!Unzip(zipPath, unpack, name, 300000)) continue;
        CopyTree(fs::Join(unpack, name), dir);
    }

    // 没有清单的普通 zip：整包解开，若只有一个顶层文件夹就剥掉它
    if (!manifestOk) {
        const std::wstring unpack = fs::Join(temp, L"plain");
        fs::DeleteTree(unpack);
        if (Unzip(zipPath, unpack, L"", 600000)) {
            const std::vector<std::wstring> dirs = fs::ListDirs(unpack);
            const std::vector<std::wstring> files = fs::ListFiles(unpack, false);
            const std::wstring source =
                (dirs.size() == 1 && files.empty()) ? fs::Join(unpack, dirs.front()) : unpack;
            CopyTree(source, dir);
        }
    }

    nlohmann::json meta{{"name", customName.empty() ? target.name : customName},
                        {"packVersion", target.packVersion},
                        {"gameVersion", target.gameVersion},
                        {"loader", target.loader},
                        {"loaderVersion", target.loaderVersion},
                        {"source", WideToUtf8(zipPath)},
                        {"fromManifest", manifestOk},
                        {"files", static_cast<int>(installedFiles.size())},
                        {"installedAt", std::chrono::duration_cast<std::chrono::seconds>(
                                            std::chrono::system_clock::now().time_since_epoch())
                                            .count()}};
    if (cancel && cancel->load()) throw std::runtime_error("已取消");
    if (!fs::WriteTextAtomic(fs::Join(dir, L"voxel-modpack.json"), meta.dump(2))) {
        throw std::runtime_error("写入整合包元数据失败");
    }

    fs::DeleteTree(temp);
    // 收尾：元数据已落盘，最后才移除“安装中”标记，实例此刻起才对版本列表可见。
    fs::DeleteTree(fs::Join(dir, kInstallingMarker));

    if (progress) {
        progress(nlohmann::json{{"stage", "done"}, {"percent", 100}, {"finished", true}});
    }

    return nlohmann::json{{"ok", true},
                          {"id", id},
                          {"name", meta["name"]},
                          {"gameVersion", target.gameVersion},
                          {"loader", target.loader},
                          {"files", static_cast<int>(installedFiles.size())},
                          {"failed", failedFiles},
                          {"fromManifest", manifestOk}};
    } catch (...) {
        if (!rollbackId.empty()) RollbackFailedImport(InstanceDirOf(gameDir, rollbackId));
        throw;
    }
}

nlohmann::json InstallOnline(const nlohmann::json& settings, const std::wstring& gameDir,
                             const std::string& projectId, const std::string& versionId,
                             const std::string& customName, std::atomic<bool>* cancel,
                             const ProgressFn& progress) {
    if (projectId.empty() && versionId.empty()) throw std::runtime_error("缺少整合包 ID");

    const std::wstring api = L"https://api.modrinth.com/v2";
    nlohmann::json version;
    std::string body;
    std::wstring error;

    if (!versionId.empty()) {
        if (!SafeVersionId(versionId)) throw std::runtime_error("版本 ID 非法");
        if (!net::GetText(api + L"/version/" + Utf8ToWide(versionId), settings, body, &error)) {
            throw std::runtime_error("无法获取整合包版本信息");
        }
        version = nlohmann::json::parse(body, nullptr, false);
    } else {
        if (!SafeVersionId(projectId)) throw std::runtime_error("项目 ID 非法");
        if (!net::GetText(api + L"/project/" + Utf8ToWide(projectId) + L"/version", settings, body,
                          &error)) {
            throw std::runtime_error("无法获取整合包版本列表");
        }
        const nlohmann::json list = nlohmann::json::parse(body, nullptr, false);
        if (!list.is_array() || list.empty()) throw std::runtime_error("这个整合包没有可下载版本");
        version = list.front();
    }
    if (!version.is_object() || !version.contains("files") || !version["files"].is_array() ||
        version["files"].empty()) {
        throw std::runtime_error("该版本没有可下载的整合包文件");
    }

    std::string url;
    std::string fileName = "pack.mrpack";
    std::string sha1;
    for (const auto& file : version["files"]) {
        if (file.is_object() && file.value("primary", false)) {
            url = file.value("url", std::string());
            fileName = file.value("filename", fileName);
            if (file.contains("hashes") && file["hashes"].is_object()) {
                sha1 = file["hashes"].value("sha1", std::string());
            }
        }
    }
    if (url.empty()) {
        const auto& file = version["files"].front();
        url = file.value("url", std::string());
        fileName = file.value("filename", fileName);
    }
    if (url.rfind("https://", 0) != 0) throw std::runtime_error("下载地址不合法");
    for (char& ch : fileName) {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '\0') ch = '_';
    }

    const std::wstring tempDir = fs::UniqueTempPath(L"voxel-mrpack");
    fs::EnsureDir(tempDir);
    const std::wstring zip = fs::Join(tempDir, Utf8ToWide(fileName));
    if (progress) {
        progress(nlohmann::json{{"stage", "download"}, {"percent", 0}, {"fileName", fileName}});
    }
    if (!net::GetFileParallel(Utf8ToWide(url), zip, settings, &error, {}, cancel)) {
        fs::DeleteTree(tempDir);
        throw std::runtime_error("整合包下载失败" + (error.empty() ? "" : "：" + WideToUtf8(error)));
    }
    if (sha1.size() == 40 && crypto::Sha1FileHex(zip) != sha1) {
        fs::DeleteTree(tempDir);
        throw std::runtime_error("整合包校验失败，已删除");
    }

    try {
        nlohmann::json result = Import(settings, gameDir, zip, customName, cancel, progress);
        fs::DeleteTree(tempDir);
        result["packVersionId"] = version.value("id", std::string());
        return result;
    } catch (...) {
        fs::DeleteTree(tempDir);
        throw;
    }
}

nlohmann::json Installed(const std::wstring& gameDir) {
    nlohmann::json out = nlohmann::json::array();
    const std::wstring versionsDir = fs::Join(gameDir, L"versions");
    for (const auto& id : fs::ListDirs(versionsDir)) {
        const std::wstring meta = fs::Join(fs::Join(versionsDir, id), L"voxel-modpack.json");
        if (!fs::Exists(meta)) continue;
        const nlohmann::json doc = nlohmann::json::parse(fs::ReadText(meta), nullptr, false);
        if (!doc.is_object()) continue;
        nlohmann::json item = doc;
        item["id"] = WideToUtf8(id);
        out.push_back(item);
    }
    return out;
}

}  // namespace voxel::modpack