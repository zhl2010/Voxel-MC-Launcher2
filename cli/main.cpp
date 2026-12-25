// Voxel 命令行启动器（跨平台：Windows / macOS / Linux，x86 / x64）
//
// 两种呈现方式共用同一套业务逻辑：
//   纯文本模式：逐行输出、数字选择，适合管道与远程 shell；
//   符号图形模式：整屏制表符画框 + 方块进度条，适合本地终端。
// 文案默认中文，可用 --lang en 或设置页切换为英文。
//
// 业务全部复用 core/ 与 launch/：与 GUI 版共用同一份版本解析、下载校验、
// 加载器安装与启动实现，不另写一套。

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "cli/i18n.h"
#include "cli/term.h"
#include "cli/ui.h"

#include "core/auth.h"
#include "core/config.h"
#include "core/dirs.h"
#include "core/fs.h"
#include "core/installer.h"
#include "core/loader.h"
#include "core/modpack.h"
#include "core/mods.h"
#include "core/oauth.h"
#include "core/util.h"
#include "core/versions.h"
#include "launch/launch.h"

namespace {

using nlohmann::json;
using voxel::cli::Key;
using voxel::cli::Lang;
using voxel::cli::Str;
using voxel::cli::Term;
using voxel::cli::Tr;
using voxel::cli::Ui;

constexpr const char* kCliVersion = "1.0.0";

// ------------------------------------------------------------------ 运行日志

struct LogStore {
    std::mutex mutex;
    std::vector<std::string> lines;

    void Add(const std::string& line) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.push_back(line);
        if (lines.size() > 4000) lines.erase(lines.begin(), lines.begin() + 1000);
    }

    std::vector<std::string> Snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return lines;
    }
};

LogStore gLogs;

// ------------------------------------------------------------------ 应用状态

struct App {
    json settings;
    voxel::Account account;
    std::wstring gameDir;
    bool tui = false;
    Ui* ui = nullptr;
    std::atomic<int> percent{0};
};

std::wstring CliConfigFile() {
    return voxel::fs::Join(voxel::UserDataDir(), L"cli-config.json");
}

json LoadCliConfig() {
    const std::string raw = voxel::fs::ReadText(CliConfigFile());
    json doc = json::parse(raw, nullptr, false);
    return doc.is_object() ? doc : json::object();
}

void SaveCliConfig(const json& doc) {
    voxel::fs::WriteTextAtomic(CliConfigFile(), doc.dump(2));
}

std::string Cat(const char* a, const std::string& b) { return std::string(a) + b; }

// core 返回的 json 里，可选字段常写成 null（例如 versions_list 没有错误时
// error: null）。nlohmann 的 value() 在字段存在但类型不符时会抛 type_error，
// 而这条路径上没有 catch，会直接 terminate。所以统一走类型安全的取值。
std::string StrField(const json& node, const char* key,
                     const std::string& fallback = std::string()) {
    if (!node.is_object() || !node.contains(key)) return fallback;
    const json& value = node[key];
    return value.is_string() ? value.get<std::string>() : fallback;
}

bool BoolField(const json& node, const char* key, bool fallback = false) {
    if (!node.is_object() || !node.contains(key)) return fallback;
    const json& value = node[key];
    return value.is_boolean() ? value.get<bool>() : fallback;
}

long long IntField(const json& node, const char* key, long long fallback = 0) {
    if (!node.is_object() || !node.contains(key)) return fallback;
    const json& value = node[key];
    return value.is_number_integer() ? value.get<long long>() : fallback;
}

std::string HumanBytes(uint64_t bytes) {
    const double value = static_cast<double>(bytes);
    char buffer[64]{};
    if (bytes >= (1ull << 30)) {
        std::snprintf(buffer, sizeof(buffer), "%.2f GB", value / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= (1ull << 20)) {
        std::snprintf(buffer, sizeof(buffer), "%.1f MB", value / (1024.0 * 1024.0));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%.0f KB", value / 1024.0);
    }
    return buffer;
}

std::string PlatformName() {
#ifdef _WIN32
    const char* os = "Windows";
#elif defined(__APPLE__)
    const char* os = "macOS";
#else
    const char* os = "Linux";
#endif
    // 安卓（Termux / proot）上 sizeof(void*) 也是 8，按 x64 打印会误导排查
#if defined(__aarch64__)
    const char* arch = "arm64";
#else
    const char* arch = sizeof(void*) == 8 ? "x64" : "x86";
#endif
    return std::string(os) + " " + arch;
}

std::vector<std::string> InstalledVersions(const std::wstring& gameDir) {
    std::vector<std::string> out;
    const std::wstring root = voxel::fs::Join(gameDir, L"versions");
    for (const auto& name : voxel::fs::ListDirs(root)) {
        const std::string id = voxel::WideToUtf8(name);
        if (!voxel::SafeVersionId(id)) continue;
        if (!voxel::fs::Exists(voxel::fs::Join(voxel::fs::Join(root, name), name + L".json"))) {
            continue;
        }
        out.push_back(id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string AccountLabel(const App& app) {
    if (app.account.name.empty()) return std::string(Tr(Str::AccountNone));
    std::string label = app.account.name;
    // 离线账户不标注；正版 / 外置验证标出来，便于确认当前用的是哪个令牌
    if (!app.account.type.empty() && app.account.type != "crack") {
        label += "  · " + app.account.type;
    }
    return label;
}

// 进度回调：core 只给结构化数据，文案由这里按语言决定。
voxel::ProgressFn MakeProgress(App& app, const std::string& fallbackLabel) {
    return [&app, fallbackLabel](const json& data) {
        int percent = 0;
        if (data.contains("percent") && data["percent"].is_number()) {
            percent = static_cast<int>(data["percent"].get<double>());
        }
        app.percent.store(percent);

        std::string label = StrField(data, "typeLabel");
        if (StrField(data, "stage") == "extract") {
            label = Tr(Str::ProgressExtract);
        } else {
            label = voxel::cli::LocalizeTypeLabel(label);
        }
        if (label.empty()) label = fallbackLabel;

        std::string detail;
        if (data.contains("downloadedBytes") && data.contains("totalBytes")) {
            const uint64_t done = static_cast<uint64_t>(IntField(data, "downloadedBytes"));
            const uint64_t total = static_cast<uint64_t>(IntField(data, "totalBytes"));
            if (total > 0) detail = HumanBytes(done) + " / " + HumanBytes(total);
        }
        if (data.contains("overallDownloadedFiles") && data.contains("overallTotalFiles")) {
            const uint64_t files = static_cast<uint64_t>(IntField(data, "overallDownloadedFiles"));
            const uint64_t all = static_cast<uint64_t>(IntField(data, "overallTotalFiles"));
            if (all > 0) {
                if (!detail.empty()) detail += "   ";
                detail += std::to_string(files) + "/" + std::to_string(all);
            }
        }
        app.ui->Progress(label, percent, detail);
    };
}

// ------------------------------------------------------------------ 安装 / 校验

bool InstallVersion(App& app, const std::string& id) {
    std::wstring error;
    const voxel::ResolvedVersion version =
        voxel::ResolveVersion(app.gameDir, app.settings, id, &error);
    if (version.id.empty()) {
        app.ui->Warn(Cat(Tr(Str::ErrorGeneric), id),
                     error.empty() ? std::string() : voxel::WideToUtf8(error));
        return false;
    }

    std::atomic<bool> cancel{false};
    voxel::VersionPlan plan;
    const bool ok = voxel::EnsureVersion(version, app.settings, app.gameDir, &cancel,
                                         MakeProgress(app, Tr(Str::ProgressDownload)), &error, &plan);
    app.ui->ProgressDone();
    if (!ok) {
        app.ui->Warn(Cat(Tr(Str::ErrorGeneric), id),
                     error.empty() ? std::string() : voxel::WideToUtf8(error));
        return false;
    }
    if (!plan.notes.empty()) {
        std::string notes;
        for (const auto& note : plan.notes) notes += voxel::WideToUtf8(note) + "\n";
        app.ui->Warn(id, notes);
    }
    app.ui->Info(id, Tr(Str::DoneMark));
    return true;
}

bool VerifyVersionFlow(App& app, const std::string& id) {
    std::atomic<bool> cancel{false};
    std::wstring error;
    const json result = voxel::VerifyVersion(app.gameDir, app.settings, id, &cancel,
                                             MakeProgress(app, Tr(Str::VerifyRunning)), &error);
    app.ui->ProgressDone();
    if (result.is_null()) {
        app.ui->Warn(Cat(Tr(Str::VerifyFail), id),
                     error.empty() ? std::string() : voxel::WideToUtf8(error));
        return false;
    }

    const bool ok = BoolField(result, "ok");
    std::string body;
    if (result.contains("summary") && result["summary"].is_object()) {
        const json& summary = result["summary"];
        body += std::string(Tr(Str::VerifyMissing)) + ": " +
                std::to_string(IntField(summary, "missing")) + "   " + Tr(Str::VerifyCorrupt) +
                ": " + std::to_string(IntField(summary, "corrupt")) + "\n";
    }
    body += std::string(Tr(Str::VerifyRepaired)) + ": " +
            std::to_string(IntField(result, "repaired")) + "   " + Tr(Str::VerifyRemaining) + ": " +
            std::to_string(IntField(result, "remaining"));
    const std::string message = StrField(result, "error");
    if (!message.empty()) body += "\n" + message;
    if (result.contains("notes") && result["notes"].is_array()) {
        for (const auto& note : result["notes"]) {
            if (note.is_string()) body += "\n" + note.get<std::string>();
        }
    }

    if (ok) {
        app.ui->Info(id + " · " + Tr(Str::VerifyOk), body);
    } else {
        app.ui->Warn(id + " · " + Tr(Str::VerifyFail), body);
    }
    return ok;
}

// ------------------------------------------------------------------ 启动

bool LaunchVersion(App& app, const std::string& id) {
    app.settings["version"] = id;

    json state = voxel::Launcher::Instance().State();
    if (state.contains("sessions") && state["sessions"].is_array()) {
        for (const auto& session : state["sessions"]) {
            if (StrField(session, "id") == id) {
                app.ui->Warn(Tr(Str::LaunchBusy), id);
                return false;
            }
        }
    }

    std::mutex errorMutex;
    std::string failure;
    auto emit = [&app, &errorMutex, &failure](const std::string& event, const json& payload) {
        if (event != "game:event") return;
        const std::string type = StrField(payload, "type");
        const json data =
            payload.contains("data") && payload["data"].is_object() ? payload["data"] : json::object();

        if (type == "progress") {
            int percent = 0;
            if (data.contains("percent") && data["percent"].is_number()) {
                percent = static_cast<int>(data["percent"].get<double>());
            }
            app.percent.store(percent);
            std::string label = voxel::cli::LocalizeTypeLabel(
                StrField(data, "typeLabel", Tr(Str::ProgressDownload)));
            app.ui->Progress(label, percent, std::string());
        } else if (type == "phase") {
            const std::string label = StrField(data, "label", Tr(Str::LaunchPreparing));
            app.ui->Progress(label, app.percent.load(), StrField(data, "detail"));
        } else if (type == "log") {
            const std::string message = StrField(data, "message");
            if (!message.empty()) {
                gLogs.Add(message);
                if (!app.tui) app.ui->WriteLine(message);
            }
        } else if (type == "error" || type == "crash") {
            std::lock_guard<std::mutex> lock(errorMutex);
            failure = StrField(data, "message", Tr(Str::LaunchFailed));
        }
    };

    try {
        voxel::Launcher::Instance().Start(app.settings, app.account, app.gameDir, emit);
    } catch (const std::exception& error) {
        app.ui->Warn(Tr(Str::LaunchFailed), error.what());
        return false;
    }

    // 等启动阶段结束（下载/校验/拉进程）。游戏跑起来后 Busy() 变 false。
    while (voxel::Launcher::Instance().Busy()) Term::SleepMs(100);

    state = voxel::Launcher::Instance().State();
    bool running = false;
    uint32_t pid = 0;
    if (state.contains("sessions") && state["sessions"].is_array()) {
        for (const auto& session : state["sessions"]) {
            if (StrField(session, "id") == id && StrField(session, "status") == "running") {
                running = true;
                pid = static_cast<uint32_t>(IntField(session, "pid"));
            }
        }
    }
    app.ui->ProgressDone();

    if (!running) {
        std::lock_guard<std::mutex> lock(errorMutex);
        app.ui->Warn(Tr(Str::LaunchFailed), failure.empty() ? id : failure);
        return false;
    }

    app.ui->Info(Tr(Str::LaunchStarted),
                 id + "   PID " + std::to_string(pid) + "\n" +
                     voxel::WideToUtf8(voxel::fs::Join(voxel::UserDataDir(), L"logs")));
    return true;
}

// ------------------------------------------------------------------ 版本管理页

void InstallVanillaFlow(App& app) {
    const json list = app.ui->Busy(Tr(Str::VersionsLoading), [&app]() {
        return voxel::ListVersions(app.settings, false);
    });

    std::vector<std::string> ids;
    std::vector<std::string> labels;
    if (list.contains("versions") && list["versions"].is_array()) {
        for (const auto& item : list["versions"]) {
            const std::string id = StrField(item, "id");
            if (id.empty()) continue;
            ids.push_back(id);
            std::string label = id;
            if (BoolField(item, "installed")) label += std::string("  ") + Tr(Str::TagInstalled);
            const std::string type = StrField(item, "type");
            if (!type.empty()) label += "  (" + type + ")";
            labels.push_back(label);
        }
    }
    if (ids.empty()) {
        app.ui->Warn(Tr(Str::VersionsEmpty), Tr(Str::ErrorNetwork));
        return;
    }

    const int choice = app.ui->Menu(Tr(Str::OnlineTitle), labels, StrField(list, "source"), 0);
    if (choice < 0) return;
    InstallVersion(app, ids[choice]);
}

void InstallLoaderFlow(App& app) {
    const json list = app.ui->Busy(Tr(Str::VersionsLoading), [&app]() {
        return voxel::ListVersions(app.settings, false);
    });

    std::vector<std::string> mcIds;
    std::vector<std::string> mcLabels;
    if (list.contains("versions") && list["versions"].is_array()) {
        for (const auto& item : list["versions"]) {
            const std::string id = StrField(item, "id");
            if (id.empty()) continue;
            mcIds.push_back(id);
            std::string label = id;
            if (BoolField(item, "installed")) label += std::string("  ") + Tr(Str::TagInstalled);
            mcLabels.push_back(label);
        }
    }
    if (mcIds.empty()) {
        app.ui->Warn(Tr(Str::VersionsEmpty), Tr(Str::ErrorNetwork));
        return;
    }
    const int mcChoice = app.ui->Menu(Tr(Str::VersionSelect), mcLabels, std::string(), 0);
    if (mcChoice < 0) return;
    const std::string mc = mcIds[mcChoice];

    json loaders;
    try {
        loaders = app.ui->Busy(Tr(Str::VersionsLoading), [&app, &mc]() {
            return voxel::loader::ListLoaders(app.settings, mc);
        });
    } catch (const std::exception& error) {
        app.ui->Warn(Tr(Str::ErrorNetwork), error.what());
        return;
    }

    std::vector<std::string> types;
    std::vector<std::string> typeLabels;
    for (const char* key : {"fabric", "forge", "neoforge"}) {
        if (!loaders.contains(key) || !loaders[key].is_object()) continue;
        const json& entry = loaders[key];
        std::string label = StrField(entry, "label", std::string(key));
        if (BoolField(entry, "available")) {
            label += "  " + StrField(entry, "version");
        } else {
            label += std::string("  ") + Tr(Str::LoaderUnavailable) + " (" +
                     StrField(entry, "detail") + ")";
        }
        types.push_back(key);
        typeLabels.push_back(label);
    }
    if (types.empty()) {
        app.ui->Warn(Tr(Str::LoaderTitle), Tr(Str::NoSelection));
        return;
    }

    const int typeChoice = app.ui->Menu(Tr(Str::LoaderTitle), typeLabels, mc, 0);
    if (typeChoice < 0) return;
    const std::string type = types[typeChoice];

    std::string version;
    try {
        const json versions = app.ui->Busy(Tr(Str::VersionsLoading), [&app, &mc, &type]() {
            return voxel::loader::LoaderVersions(app.settings, mc, type);
        });
        if (versions.is_array() && !versions.empty()) {
            std::vector<std::string> items;
            std::vector<std::string> values;
            items.push_back(std::string(Tr(Str::LoaderLatest)) + "  " +
                            StrField(versions.front(), "version"));
            values.push_back(std::string());
            const size_t limit = std::min<size_t>(versions.size(), 30);
            for (size_t i = 0; i < limit; ++i) {
                const std::string value = StrField(versions[i], "version");
                if (value.empty()) continue;
                items.push_back(value);
                values.push_back(value);
            }
            const int choice = app.ui->Menu(Tr(Str::LoaderVersionTitle), items, type, 0);
            if (choice < 0) return;
            version = values[static_cast<size_t>(choice)];
        }
    } catch (const std::exception& error) {
        app.ui->Warn(Tr(Str::ErrorNetwork), error.what());
        return;
    }

    try {
        const json result = app.ui->Busy(Tr(Str::LoaderInstalling), [&app, &mc, &type, &version]() {
            return voxel::loader::InstallLoader(app.settings, app.gameDir, mc, type, version, "");
        });
        const std::string id = StrField(result, "id");
        if (BoolField(result, "alreadyInstalled")) {
            app.ui->Info(Tr(Str::LoaderAlready), id);
        } else {
            app.ui->Info(Tr(Str::LoaderDone), id);
        }
    } catch (const std::exception& error) {
        app.ui->Warn(Tr(Str::ErrorGeneric), error.what());
    }
}

void DeleteVersionFlow(App& app) {
    std::vector<std::string> ids = InstalledVersions(app.gameDir);
    if (ids.empty()) {
        app.ui->Info(Tr(Str::InstalledTitle), Tr(Str::VersionsInstalledEmpty));
        return;
    }
    const int choice = app.ui->Menu(Tr(Str::DeleteVersion), ids, std::string(), 0);
    if (choice < 0) return;
    if (!app.ui->Confirm(ids[choice] + " · " + Tr(Str::DeleteConfirm))) return;

    const std::wstring dir =
        voxel::fs::Join(voxel::fs::Join(app.gameDir, L"versions"), voxel::Utf8ToWide(ids[choice]));
    if (voxel::fs::DeleteTree(dir)) {
        app.ui->Info(Tr(Str::Deleted), ids[choice]);
    } else {
        app.ui->Warn(Tr(Str::DeleteFailed), ids[choice]);
    }
}

void ScreenVersions(App& app) {
    for (;;) {
        const std::vector<std::string> items{Tr(Str::InstallVanilla), Tr(Str::InstallLoader),
                                             Tr(Str::DeleteVersion)};
        const int choice = app.ui->Menu(Tr(Str::MenuVersions), items,
                                        std::to_string(InstalledVersions(app.gameDir).size()) + " " +
                                            Tr(Str::TagInstalled));
        if (choice < 0) return;
        if (choice == 0) {
            InstallVanillaFlow(app);
        } else if (choice == 1) {
            InstallLoaderFlow(app);
        } else {
            DeleteVersionFlow(app);
        }
    }
}

// ------------------------------------------------------------------ 校验页

void ScreenVerify(App& app) {
    const std::vector<std::string> ids = InstalledVersions(app.gameDir);
    if (ids.empty()) {
        app.ui->Info(Tr(Str::VerifyTitle), Tr(Str::VersionsInstalledEmpty));
        return;
    }
    const int choice = app.ui->Menu(Tr(Str::VersionSelect), ids, std::string(), 0);
    if (choice < 0) return;
    VerifyVersionFlow(app, ids[choice]);
}

// ------------------------------------------------------------------ 启动页

bool EnsureAccount(App& app) {
    if (!app.account.name.empty()) return true;
    app.ui->Info(Tr(Str::LaunchNoAccount));

    for (int attempt = 0; attempt < 3; ++attempt) {
        const std::string name = app.ui->Prompt(Tr(Str::OfflineNameLabel));
        if (name.empty()) return false;
        if (!voxel::ValidOfflineName(name)) {
            app.ui->Warn(Tr(Str::OfflineNameInvalid), name);
            continue;
        }
        app.account = voxel::MakeOfflineAccount(name);
        if (!voxel::SaveAccount(app.account)) {
            app.ui->Warn(Tr(Str::ErrorGeneric), Tr(Str::AccountCreated));
            return false;
        }
        app.settings["username"] = name;
        voxel::SaveSettings(app.settings);
        app.ui->Info(Tr(Str::AccountCreated), name);
        return true;
    }
    return false;
}

void ScreenLaunch(App& app) {
    const std::vector<std::string> ids = InstalledVersions(app.gameDir);
    if (ids.empty()) {
        app.ui->Info(Tr(Str::LaunchTitle), Tr(Str::VersionsInstalledEmpty));
        return;
    }
    const int choice = app.ui->Menu(Tr(Str::LaunchSelect), ids, AccountLabel(app), 0);
    if (choice < 0) return;
    if (!EnsureAccount(app)) return;
    LaunchVersion(app, ids[choice]);
}

// ------------------------------------------------------------------ 账户页
// 三种登录方式的差别只在"怎么拿到 Account"：离线自己造，微软走设备码，
// 外置验证填站点与账号。三种都会把会话写进 account-session.json，
// 后续启动走同一条 launch 链路。

void LoginOffline(App& app) {
    const std::string name = app.ui->Prompt(Tr(Str::OfflineNameLabel), app.account.name);
    if (name.empty()) return;
    if (!voxel::ValidOfflineName(name)) {
        app.ui->Warn(Tr(Str::OfflineNameInvalid), name);
        return;
    }
    app.account = voxel::MakeOfflineAccount(name);
    if (!voxel::SaveAccount(app.account)) {
        app.ui->Warn(Tr(Str::ErrorGeneric), Tr(Str::AccountCreated));
        return;
    }
    app.settings["username"] = name;
    voxel::SaveSettings(app.settings);
    app.ui->Info(Tr(Str::AccountCreated), name);
}

void LoginMicrosoft(App& app) {
    const voxel::auth::DeviceCode code = app.ui->Busy(Tr(Str::MsRequesting), [&app]() {
        return voxel::auth::StartMicrosoftDeviceCode(app.settings);
    });
    if (!code.ok) {
        app.ui->Warn(Tr(Str::MsFailed), code.error);
        return;
    }

    std::string body;
    body += std::string(Tr(Str::MsOpenUrl)) + ":\n  " + code.verifyUrl + "\n\n";
    body += std::string(Tr(Str::MsEnterCode)) + ":\n  " + code.userCode + "\n\n";
    body += Tr(Str::MsWaitHint);
    app.ui->Info(Tr(Str::MsTitle), body);

    // 轮询最长会等满设备码有效期（默认 15 分钟），期间由 Busy 的动画提示还在等
    std::string error;
    const voxel::Account account = app.ui->Busy(Tr(Str::MsWaiting), [&app, &code, &error]() {
        return voxel::auth::CompleteMicrosoftLogin(app.settings, code, nullptr, &error);
    });
    if (account.name.empty()) {
        app.ui->Warn(Tr(Str::MsFailed), error);
        return;
    }
    app.account = account;
    app.settings["username"] = account.name;
    voxel::SaveSettings(app.settings);
    app.ui->Info(Tr(Str::MsDone), account.name);
}

void LoginYggdrasil(App& app) {
    const std::string server =
        app.ui->Prompt(Tr(Str::YggServer), std::string(Tr(Str::YggServerDefault)));
    if (server.empty()) return;
    const std::string user = app.ui->Prompt(Tr(Str::YggUser));
    const std::string pass = app.ui->Secret(Tr(Str::YggPass));
    if (user.empty() || pass.empty()) {
        app.ui->Warn(Tr(Str::YggFailed), Tr(Str::YggMissing));
        return;
    }

    std::string error;
    const voxel::Account account = app.ui->Busy(Tr(Str::YggLogging), [&app, &server, &user, &pass,
                                                                     &error]() {
        return voxel::auth::YggdrasilLogin(app.settings, server, user, pass, &error);
    });
    if (account.name.empty()) {
        app.ui->Warn(Tr(Str::YggFailed), error);
        return;
    }
    app.account = account;
    app.settings["username"] = account.name;
    voxel::SaveSettings(app.settings);
    app.ui->Info(Tr(Str::YggDone), account.name + "\n" + account.server);
}

void ScreenAccount(App& app) {
    for (;;) {
        std::vector<std::string> items{Tr(Str::AccountLogin), Tr(Str::AccountMicrosoft),
                                       Tr(Str::AccountYggdrasil)};
        if (!app.account.name.empty()) items.push_back(Tr(Str::AccountLogout));
        const int choice = app.ui->Menu(Tr(Str::AccountTypeTitle), items, AccountLabel(app));
        if (choice < 0) return;

        if (choice == 0) {
            LoginOffline(app);
        } else if (choice == 1) {
            LoginMicrosoft(app);
        } else if (choice == 2) {
            LoginYggdrasil(app);
        } else {
            voxel::ClearAccount();
            app.account = voxel::Account{};
            app.ui->Info(Tr(Str::AccountLoggedOut));
        }
    }
}

// ------------------------------------------------------------------ 皮肤页

std::wstring CurrentDir() {
    std::error_code ec;
    const auto path = voxel::fs::stdfs::current_path(ec);
    if (ec) return std::wstring(L".");
    return voxel::fs::FromPath(path);
}

bool EndsWithPng(const std::string& name) {
    if (name.size() < 4) return false;
    std::string tail = name.substr(name.size() - 4);
    std::transform(tail.begin(), tail.end(), tail.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return tail == ".png";
}

// 目录浏览式选文件：Enter 进目录或选中 PNG，Esc 取消。
// 不依赖任何系统文件对话框，Termux / SSH 里也能用。
std::string PickPngFile(App& app) {
    std::wstring dir = CurrentDir();
    for (;;) {
        if (!voxel::fs::IsDirectory(dir)) dir = voxel::fs::ParentDir(dir);

        std::vector<std::wstring> dirs = voxel::fs::ListDirs(dir);
        std::vector<std::wstring> files = voxel::fs::ListFiles(dir);
        std::sort(dirs.begin(), dirs.end());
        std::sort(files.begin(), files.end());

        std::vector<std::string> labels;
        std::vector<int> kinds;  // 0 目录、1 PNG、2 手动输入
        std::vector<std::wstring> values;
        const std::wstring parent = voxel::fs::ParentDir(dir);
        if (!parent.empty() && parent != dir) {
            labels.push_back(Tr(Str::PickerParent));
            kinds.push_back(0);
            values.push_back(parent);
        }
        for (const auto& child : dirs) {
            labels.push_back("[" + voxel::WideToUtf8(voxel::fs::BaseName(child)) + "]");
            kinds.push_back(0);
            values.push_back(child);
        }
        size_t pngCount = 0;
        for (const auto& file : files) {
            const std::string name = voxel::WideToUtf8(voxel::fs::BaseName(file));
            if (!EndsWithPng(name)) continue;
            labels.push_back(name);
            kinds.push_back(1);
            values.push_back(file);
            if (++pngCount >= 200) break;
        }
        labels.push_back(Tr(Str::PickerManual));
        kinds.push_back(2);
        values.push_back(std::wstring());

        const int pick = app.ui->Menu(
            std::string(Tr(Str::PickerTitle)) + " · " + voxel::WideToUtf8(dir), labels,
            Tr(Str::PickerHint));
        if (pick < 0) return std::string();
        if (kinds[pick] == 0) {
            dir = values[pick];
            continue;
        }
        if (kinds[pick] == 2) return app.ui->Prompt(Tr(Str::SkinInputPath));
        return voxel::WideToUtf8(values[pick]);
    }
}

void ApplySkinPath(App& app, const std::string& path) {
    if (path.empty()) return;
    if (app.account.name.empty()) {
        app.ui->Warn(Tr(Str::SkinNeedLogin));
        return;
    }
    std::string error;
    if (!voxel::ApplySkin(voxel::Utf8ToWide(path), &error)) {
        app.ui->Warn(Tr(Str::SkinInvalid), error);
        return;
    }
    app.ui->Info(Tr(Str::SkinApplied), path + "\n" + Tr(Str::SkinHint));
}

void ScreenSkin(App& app) {
    for (;;) {
        const json info = voxel::SkinInfo();
        const std::string model = StrField(info, "model", "steve");
        const bool custom = BoolField(info, "custom");

        std::vector<std::string> items;
        items.push_back(std::string(Tr(Str::SkinModel)) + ": " +
                        (model == "alex" ? Tr(Str::SkinModelAlex) : Tr(Str::SkinModelSteve)));
        items.push_back(std::string(Tr(Str::SkinCustom)) + ": " +
                        (custom ? Tr(Str::SkinCustomYes) : Tr(Str::SkinCustomNo)));
        items.push_back(Tr(Str::SkinPickFile));
        items.push_back(Tr(Str::SkinInputPath));
        const int removeIndex = custom ? static_cast<int>(items.size()) : -1;
        if (custom) items.push_back(Tr(Str::SkinRemove));
        const int backIndex = static_cast<int>(items.size());
        items.push_back(Tr(Str::MenuBack));

        const int choice = app.ui->Menu(Tr(Str::SkinTitle), items, AccountLabel(app));
        if (choice < 0 || choice == backIndex) return;

        if (choice == 0) {
            const std::vector<std::string> models{Tr(Str::SkinModelSteve), Tr(Str::SkinModelAlex)};
            const int pick = app.ui->Menu(Tr(Str::SkinModel), models, model,
                                          model == "alex" ? 1 : 0);
            if (pick < 0) continue;
            const std::string next = pick == 1 ? "alex" : "steve";
            if (!voxel::SetSkinModel(next)) {
                app.ui->Warn(Tr(Str::ErrorGeneric), Tr(Str::SkinModel));
                continue;
            }
            app.ui->Info(Tr(Str::SkinModelSet),
                         next == "alex" ? Tr(Str::SkinModelAlex) : Tr(Str::SkinModelSteve));
        } else if (choice == 1) {
            app.ui->Info(Tr(Str::SkinCustom), Tr(Str::SkinHint));
        } else if (choice == 2) {
            ApplySkinPath(app, PickPngFile(app));
        } else if (choice == 3) {
            ApplySkinPath(app, app.ui->Prompt(Tr(Str::SkinInputPath)));
        } else if (choice == removeIndex) {
            voxel::ClearSkin();
            app.ui->Info(Tr(Str::SkinRemoved));
        }
    }
}

// ------------------------------------------------------------------ 内容管理
// 模组 / 资源包 / 光影包走 Modrinth，整合包走 modpack 模块；两者都在 core 里，
// 这里只负责选实例、搜索、选文件、显示进度。

struct InstanceBrief {
    std::string id;
    std::string mc;
    std::string loader;
};

std::string LoaderOfInstance(const std::string& id) {
    std::string lower = id;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (lower.find("neoforge") != std::string::npos) return "neoforge";
    if (lower.find("forge") != std::string::npos) return "forge";
    if (lower.find("fabric") != std::string::npos) return "fabric";
    if (lower.find("quilt") != std::string::npos) return "quilt";
    return std::string();
}

std::vector<InstanceBrief> InstanceBriefs(const std::wstring& gameDir) {
    std::vector<InstanceBrief> out;
    const std::wstring root = voxel::fs::Join(gameDir, L"versions");
    for (const auto& id : InstalledVersions(gameDir)) {
        InstanceBrief brief;
        brief.id = id;
        const std::wstring dir = voxel::fs::Join(root, voxel::Utf8ToWide(id));
        const json doc =
            json::parse(voxel::fs::ReadText(voxel::fs::Join(dir, voxel::Utf8ToWide(id) + L".json")),
                        nullptr, false);
        if (doc.is_object()) {
            brief.mc = StrField(doc, "inheritsFrom");
            if (brief.mc.empty()) brief.mc = StrField(doc, "voxelBase");
            if (brief.mc.empty()) brief.mc = StrField(doc, "jar");
        }
        if (brief.mc.empty()) brief.mc = id;
        brief.loader = LoaderOfInstance(id);
        out.push_back(brief);
    }
    return out;
}

bool ChooseInstance(App& app, InstanceBrief* out) {
    const std::vector<InstanceBrief> briefs = InstanceBriefs(app.gameDir);
    if (briefs.empty()) {
        app.ui->Info(Tr(Str::ContentTarget), Tr(Str::VersionsInstalledEmpty));
        return false;
    }
    std::vector<std::string> labels;
    for (const auto& brief : briefs) {
        std::string label = brief.id + "  (" + brief.mc;
        if (!brief.loader.empty()) label += " / " + brief.loader;
        label += ")";
        labels.push_back(label);
    }
    const int pick = app.ui->Menu(Tr(Str::ContentTarget), labels);
    if (pick < 0) return false;
    *out = briefs[static_cast<size_t>(pick)];
    return true;
}

// mods / modpack 的进度结构：{stage, percent, fileName, downloadedBytes, totalBytes}
voxel::InstallProgressFn ContentProgress(App& app) {
    return [&app](const json& data) {
        const int percent = static_cast<int>(IntField(data, "percent"));
        const std::string stage = StrField(data, "stage");
        std::string label = Tr(Str::ProgressDownload);
        if (stage == "extract") {
            label = Tr(Str::ProgressExtract);
        } else if (stage == "prepare" || stage == "dependency") {
            label = Tr(Str::Working);
        }
        std::string detail = StrField(data, "fileName");
        const uint64_t total = static_cast<uint64_t>(IntField(data, "totalBytes"));
        if (total > 0) {
            if (!detail.empty()) detail += "  ";
            detail += HumanBytes(static_cast<uint64_t>(IntField(data, "downloadedBytes"))) + " / " +
                      HumanBytes(total);
        }
        app.ui->Progress(label, percent, detail);
    };
}

// Modrinth 搜索 → 选项目 → 选文件版本。返回选中的 projectId 与 versionId。
bool PickFromModrinth(App& app, const std::string& projectType, const InstanceBrief& target,
                      std::string* projectId, std::string* projectTitle, std::string* versionId) {
    const std::string query = app.ui->Prompt(Tr(Str::SearchQuery));
    const std::string loader = projectType == "mod" ? target.loader : std::string();
    const json payload{{"query", query},        {"projectType", projectType},
                       {"gameVersion", target.mc}, {"loader", loader},
                       {"limit", 20},           {"offset", 0}};

    json result;
    try {
        result = app.ui->Busy(Tr(Str::Working), [&app, &payload]() {
            return voxel::mods::Search(app.settings, payload);
        });
    } catch (const std::exception& error) {
        app.ui->Warn(Tr(Str::SearchFailed), error.what());
        return false;
    }

    std::vector<json> hits;
    std::vector<std::string> labels;
    if (result.contains("hits") && result["hits"].is_array()) {
        for (const auto& hit : result["hits"]) {
            const std::string id = StrField(hit, "projectId");
            if (id.empty()) continue;
            hits.push_back(hit);
            std::string label = StrField(hit, "title");
            const long long downloads = IntField(hit, "downloads");
            if (downloads > 0) label += "  ↓" + std::to_string(downloads);
            const std::string author = StrField(hit, "author");
            if (!author.empty()) label += "  " + author;
            labels.push_back(label);
        }
    }
    if (hits.empty()) {
        app.ui->Info(Tr(Str::SearchEmpty), query);
        return false;
    }

    const int pick = app.ui->Menu(Tr(Str::SearchResults), labels,
                                  query.empty() ? target.id : query);
    if (pick < 0) return false;

    const json& chosen = hits[static_cast<size_t>(pick)];
    *projectId = StrField(chosen, "projectId");
    *projectTitle = StrField(chosen, "title");

    const json versionPayload{{"projectId", *projectId}, {"gameVersion", target.mc}, {"loader", loader}};
    json versions;
    try {
        versions = app.ui->Busy(Tr(Str::Working), [&app, &versionPayload]() {
            return voxel::mods::Versions(app.settings, versionPayload);
        });
    } catch (const std::exception& error) {
        app.ui->Warn(Tr(Str::SearchFailed), error.what());
        return false;
    }

    std::vector<json> list;
    std::vector<std::string> versionLabels;
    if (versions.contains("versions") && versions["versions"].is_array()) {
        for (const auto& entry : versions["versions"]) {
            list.push_back(entry);
            std::string label = StrField(entry, "versionNumber");
            const std::string fileName = StrField(entry, "fileName");
            if (!fileName.empty()) label += "  " + fileName;
            versionLabels.push_back(label);
            if (list.size() >= 30) break;
        }
    }
    if (list.empty()) {
        app.ui->Info(Tr(Str::SearchEmpty), *projectTitle);
        return false;
    }

    const int versionPick = app.ui->Menu(Tr(Str::VersionPick), versionLabels, *projectTitle);
    if (versionPick < 0) return false;
    *versionId = StrField(list[static_cast<size_t>(versionPick)], "id");
    return !versionId->empty();
}

void InstallContentFlow(App& app, const std::string& projectType, Str title) {
    InstanceBrief target;
    if (!ChooseInstance(app, &target)) return;

    std::string projectId;
    std::string projectTitle;
    std::string versionId;
    if (!PickFromModrinth(app, projectType, target, &projectId, &projectTitle, &versionId)) return;

    try {
        const json result = voxel::mods::Install(
            app.settings, app.gameDir,
            json{{"projectId", projectId},
                 {"projectType", projectType},
                 {"versionId", versionId},
                 {"targetVersionId", target.id}},
            nullptr, ContentProgress(app));
        app.ui->ProgressDone();
        const std::string fileName = StrField(result, "fileName");
        app.ui->Info(Tr(Str::ContentInstalled),
                     projectTitle + (fileName.empty() ? std::string() : "\n" + fileName));
    } catch (const std::exception& error) {
        app.ui->ProgressDone();
        app.ui->Warn(Tr(title), error.what());
    }
}

void ModpackInstalledList(App& app) {
    const json list = voxel::modpack::Installed(app.gameDir);
    if (!list.is_array() || list.empty()) {
        app.ui->Info(Tr(Str::ModpackEmpty));
        return;
    }
    std::string body;
    for (const auto& item : list) {
        body += StrField(item, "id");
        const std::string name = StrField(item, "name");
        if (!name.empty() && name != StrField(item, "id")) body += "  " + name;
        const std::string mc = StrField(item, "gameVersion");
        const std::string loader = StrField(item, "loader");
        if (!mc.empty()) body += "  " + mc;
        if (!loader.empty()) body += " / " + loader;
        body += "\n";
    }
    if (!body.empty() && body.back() == '\n') body.pop_back();
    app.ui->Info(Tr(Str::ContentModpacks), body);
}

void ImportModpackFlow(App& app) {
    const std::string path = app.ui->Prompt(Tr(Str::ModpackZip));
    if (path.empty()) return;
    if (!voxel::fs::Exists(voxel::Utf8ToWide(path))) {
        app.ui->Warn(Tr(Str::ErrorGeneric), path);
        return;
    }
    try {
        const json result = voxel::modpack::Import(app.settings, app.gameDir,
                                                   voxel::Utf8ToWide(path), std::string(), nullptr,
                                                   ContentProgress(app));
        app.ui->ProgressDone();
        app.ui->Info(Tr(Str::ModpackDone), StrField(result, "id"));
    } catch (const std::exception& error) {
        app.ui->ProgressDone();
        app.ui->Warn(Tr(Str::ModpackLocal), error.what());
    }
}

void OnlineModpackFlow(App& app) {
    InstanceBrief target;
    if (!ChooseInstance(app, &target)) return;

    std::string projectId;
    std::string projectTitle;
    std::string versionId;
    if (!PickFromModrinth(app, "modpack", target, &projectId, &projectTitle, &versionId)) return;

    try {
        const json result = voxel::modpack::InstallOnline(app.settings, app.gameDir, projectId,
                                                          versionId, std::string(), nullptr,
                                                          ContentProgress(app));
        app.ui->ProgressDone();
        app.ui->Info(Tr(Str::ModpackDone),
                     projectTitle + "\n" + StrField(result, "id"));
    } catch (const std::exception& error) {
        app.ui->ProgressDone();
        app.ui->Warn(Tr(Str::ModpackOnline), error.what());
    }
}

void ManageContentFlow(App& app) {
    const std::vector<std::string> types{"mod", "resourcepack", "shader"};
    const std::vector<std::string> typeLabels{Tr(Str::LabelMods), Tr(Str::LabelResourcePacks),
                                              Tr(Str::LabelShaders)};
    const int typePick = app.ui->Menu(Tr(Str::ContentManage), typeLabels);
    if (typePick < 0) return;
    const std::string projectType = types[static_cast<size_t>(typePick)];

    InstanceBrief target;
    if (!ChooseInstance(app, &target)) return;

    const json query{{"projectType", projectType}, {"targetVersionId", target.id}};
    for (;;) {
        json list;
        try {
            list = voxel::mods::LocalList(app.settings, app.gameDir, query);
        } catch (const std::exception& error) {
            app.ui->Warn(Tr(Str::ContentManage), error.what());
            return;
        }

        std::vector<json> items;
        std::vector<std::string> labels;
        if (list.contains("items") && list["items"].is_array()) {
            for (const auto& item : list["items"]) {
                items.push_back(item);
                const bool enabled = BoolField(item, "enabled");
                std::string label = StrField(item, "name");
                label += enabled ? "  ✔ " : "  ✖ ";
                const uint64_t size = static_cast<uint64_t>(IntField(item, "size"));
                label += HumanBytes(size);
                label += StrField(item, "scope") == "instance"
                             ? std::string("  [") + Tr(Str::InstanceScope) + "]"
                             : std::string("  [") + Tr(Str::SharedScope) + "]";
                labels.push_back(label);
            }
        }
        if (items.empty()) {
            app.ui->Info(Tr(Str::ManageTitle), Tr(Str::ManageEmpty));
            return;
        }

        const int pick = app.ui->Menu(Tr(Str::ManageTitle), labels, StrField(list, "dir"));
        if (pick < 0) return;

        const json& item = items[static_cast<size_t>(pick)];
        const std::string name = StrField(item, "name");
        const bool enabled = BoolField(item, "enabled");
        const std::vector<std::string> actions{enabled ? Tr(Str::Disable) : Tr(Str::Enable),
                                               Tr(Str::Remove)};
        const int action = app.ui->Menu(name, actions);
        if (action < 0) continue;

        try {
            if (action == 0) {
                voxel::mods::SetEnabled(app.settings, app.gameDir,
                                        json{{"projectType", projectType},
                                             {"targetVersionId", target.id},
                                             {"name", name},
                                             {"enabled", !enabled}});
                app.ui->Info(Tr(Str::Toggled), name);
            } else {
                if (!app.ui->Confirm(name + " · " + Tr(Str::Remove))) continue;
                voxel::mods::Remove(app.settings, app.gameDir,
                                    json{{"projectType", projectType},
                                         {"targetVersionId", target.id},
                                         {"names", json::array({name})}});
                app.ui->Info(Tr(Str::Removed), name);
            }
        } catch (const std::exception& error) {
            app.ui->Warn(Tr(Str::ErrorGeneric), error.what());
        }
    }
}

void ScreenContent(App& app) {
    for (;;) {
        const std::vector<std::string> items{
            Tr(Str::ContentMods),      Tr(Str::ContentResourcePacks), Tr(Str::ContentShaders),
            Tr(Str::ContentModpacks),  Tr(Str::ContentManage)};
        const int choice = app.ui->Menu(Tr(Str::MenuContent), items, std::string());
        if (choice < 0) return;

        if (choice == 0) {
            InstallContentFlow(app, "mod", Str::ContentMods);
        } else if (choice == 1) {
            InstallContentFlow(app, "resourcepack", Str::ContentResourcePacks);
        } else if (choice == 2) {
            InstallContentFlow(app, "shader", Str::ContentShaders);
        } else if (choice == 3) {
            const std::vector<std::string> packItems{Tr(Str::ModpackOnline), Tr(Str::ModpackLocal),
                                                     Tr(Str::ContentInstalled)};
            const int packChoice = app.ui->Menu(Tr(Str::ContentModpacks), packItems);
            if (packChoice == 0) {
                OnlineModpackFlow(app);
            } else if (packChoice == 1) {
                ImportModpackFlow(app);
            } else if (packChoice == 2) {
                ModpackInstalledList(app);
            }
        } else {
            ManageContentFlow(app);
        }
    }
}

// ------------------------------------------------------------------ 会话页

void ScreenSessions(App& app) {
    const json state = voxel::Launcher::Instance().State();
    std::vector<int> sessionIds;
    std::vector<std::string> labels;
    if (state.contains("sessions") && state["sessions"].is_array()) {
        for (const auto& session : state["sessions"]) {
            sessionIds.push_back(static_cast<int>(IntField(session, "sessionId")));
            labels.push_back(StrField(session, "id") + "   " + StrField(session, "status") +
                             "   PID " + std::to_string(IntField(session, "pid")));
        }
    }
    if (sessionIds.empty()) {
        app.ui->Info(Tr(Str::SessionsTitle), Tr(Str::SessionsEmpty));
        return;
    }

    const int choice = app.ui->Menu(Tr(Str::SessionsTitle), labels, std::string(), 0);
    if (choice < 0) return;
    const int sessionId = sessionIds[static_cast<size_t>(choice)];

    const std::vector<std::string> actions{Tr(Str::SessionLogs), Tr(Str::SessionKill)};
    const int action = app.ui->Menu(labels[static_cast<size_t>(choice)], actions);
    if (action < 0) return;

    if (action == 0) {
        const auto lines = gLogs.Snapshot();
        app.ui->Pager(std::string(Tr(Str::LogsTitle)) + " · " +
                          labels[static_cast<size_t>(choice)],
                      lines);
        app.ui->WriteLine(std::string(Tr(Str::LogsPath)) + ": " +
                          voxel::WideToUtf8(voxel::fs::Join(voxel::UserDataDir(), L"logs")));
    } else {
        voxel::Launcher::Instance().CancelSession(sessionId);
        app.ui->Info(Tr(Str::SessionKilled));
    }
}

// ------------------------------------------------------------------ 设置页

void ScreenSettings(App& app) {
    json cliConfig = LoadCliConfig();

    auto save = [&app, &cliConfig]() {
        voxel::SaveSettings(app.settings);
        cliConfig["lang"] = (voxel::cli::GetLang() == Lang::Zh) ? "zh" : "en";
        cliConfig["mode"] = app.tui ? "tui" : "plain";
        SaveCliConfig(cliConfig);
    };

    for (;;) {
        const std::string dir = app.settings.value("gameDir", std::string());
        std::vector<std::string> items;
        items.push_back(std::string(Tr(Str::LangLabel)) + ": " +
                        (voxel::cli::GetLang() == Lang::Zh ? Tr(Str::LangZh) : Tr(Str::LangEn)));
        items.push_back(std::string(Tr(Str::SettingsGameDir)) + ": " +
                        (dir.empty() ? Tr(Str::SettingsDefaultDir) : dir));
        items.push_back(std::string(Tr(Str::SettingsMemory)) + ": " +
                        std::to_string(app.settings.value("maxMemory", 4096)) + " MB");
        items.push_back(std::string(Tr(Str::SettingsJava)) + ": " +
                        app.settings.value("javaMode", std::string("auto")));
        items.push_back(std::string(Tr(Str::SettingsMirror)) + "  " +
                        (app.settings.value("mirrorMojang", true) ? "Mojang" : "-Mojang") + " " +
                        (app.settings.value("mirrorFabric", true) ? "Fabric" : "-Fabric") + " " +
                        (app.settings.value("mirrorForge", true) ? "Forge" : "-Forge") + " " +
                        (app.settings.value("mirrorNeoForge", true) ? "NeoForge" : "-NeoForge"));
        items.push_back(Tr(Str::MenuBack));

        const int choice = app.ui->Menu(Tr(Str::SettingsTitle), items, Tr(Str::SettingsSavedHint));
        if (choice < 0 || choice == static_cast<int>(items.size()) - 1) {
            save();
            return;
        }

        if (choice == 0) {
            const std::vector<std::string> langs{Tr(Str::LangZh), Tr(Str::LangEn)};
            const int pick = app.ui->Menu(Tr(Str::LangLabel), langs, std::string(),
                                          voxel::cli::GetLang() == Lang::Zh ? 0 : 1);
            if (pick >= 0) {
                voxel::cli::SetLang(pick == 0 ? Lang::Zh : Lang::En);
                save();
            }
        } else if (choice == 1) {
            const std::string value = app.ui->Prompt(Tr(Str::SettingsGameDir), dir);
            app.settings["gameDir"] = value;
            app.gameDir = voxel::ResolveGameDir(app.settings);
            save();
            app.ui->Info(Tr(Str::SettingsSaved), voxel::WideToUtf8(app.gameDir));
        } else if (choice == 2) {
            const std::string value =
                app.ui->Prompt(Tr(Str::SettingsMemory), std::to_string(app.settings.value("maxMemory", 4096)));
            const int memory = std::atoi(value.c_str());
            if (memory < 512 || memory > 32768) {
                app.ui->Warn(Tr(Str::SettingsMemoryInvalid), value);
            } else {
                app.settings["maxMemory"] = memory;
                const int minMemory = std::min(memory - 512, 1024);
                app.settings["minMemory"] = std::max(512, minMemory);
                save();
            }
        } else if (choice == 3) {
            const std::vector<std::string> modes{Tr(Str::SettingsJavaAuto), Tr(Str::SettingsJavaManual)};
            const std::string current = app.settings.value("javaMode", std::string("auto"));
            const int pick = app.ui->Menu(Tr(Str::SettingsJavaMode), modes, current,
                                          current == "manual" ? 1 : 0);
            if (pick < 0) continue;
            app.settings["javaMode"] = pick == 0 ? "auto" : "manual";
            if (pick == 1) {
                const std::string path = app.ui->Prompt(
                    Tr(Str::SettingsJavaPath), app.settings.value("javaPath", std::string()));
                app.settings["javaPath"] = path;
            }
            save();
        } else if (choice == 4) {
            for (;;) {
                std::vector<std::string> mirrors{
                    std::string("Mojang: ") + (app.settings.value("mirrorMojang", true) ? "ON" : "OFF"),
                    std::string("Fabric: ") + (app.settings.value("mirrorFabric", true) ? "ON" : "OFF"),
                    std::string("Forge: ") + (app.settings.value("mirrorForge", true) ? "ON" : "OFF"),
                    std::string("NeoForge: ") +
                        (app.settings.value("mirrorNeoForge", true) ? "ON" : "OFF"),
                    Tr(Str::MenuBack)};
                const int pick = app.ui->Menu(Tr(Str::SettingsMirror), mirrors, Tr(Str::SettingsMirrorHint));
                if (pick < 0 || pick == 4) break;
                const char* keys[] = {"mirrorMojang", "mirrorFabric", "mirrorForge", "mirrorNeoForge"};
                app.settings[keys[pick]] = !app.settings.value(keys[pick], true);
            }
            save();
        }
    }
}

// ------------------------------------------------------------------ 关于页

void ScreenAbout(App& app) {
    std::string body;
    body += std::string(Tr(Str::AboutPlatform)) + ": " + PlatformName() + "\n";
    body += std::string(Tr(Str::AboutArch)) + ": " + (sizeof(void*) == 8 ? "64-bit" : "32-bit") + "\n";
    body += std::string(Tr(Str::AboutMode)) + ": " +
            (app.tui ? Tr(Str::ModeTui) : Tr(Str::ModePlain)) + " / " +
            (voxel::cli::GetLang() == Lang::Zh ? Tr(Str::LangZh) : Tr(Str::LangEn)) + "\n";
    body += std::string(Tr(Str::AboutGameDir)) + ": " + voxel::WideToUtf8(app.gameDir) + "\n";
    body += std::string(Tr(Str::AboutUserData)) + ": " + voxel::WideToUtf8(voxel::UserDataDir()) + "\n";
    body += std::string(Tr(Str::AboutConfig)) + ": " + voxel::WideToUtf8(voxel::ConfigFile()) + "\n";

    std::wstring javaError;
    const voxel::JavaInfo java = voxel::SelectJava(app.settings, app.gameDir, 0, &javaError);
    if (!java.path.empty()) {
        body += std::string(Tr(Str::AboutJava)) + ": " + voxel::WideToUtf8(java.version) + "  " +
                voxel::WideToUtf8(java.path);
    } else {
        body += std::string(Tr(Str::AboutJava)) + ": " + Tr(Str::AboutJavaNone) + "\n" +
                Tr(Str::AboutNoJavaHint);
    }

    if (app.tui) app.ui->Banner();
    app.ui->Info(std::string(Tr(Str::AppTitle)) + " " + kCliVersion, body);
}

// ------------------------------------------------------------------ 交互主循环

int RunInteractive(App& app) {
    for (;;) {
        json state = voxel::Launcher::Instance().State();
        size_t running = 0;
        if (state.contains("sessions") && state["sessions"].is_array()) {
            for (const auto& session : state["sessions"]) {
                if (StrField(session, "status") == "running") ++running;
            }
        }

        std::string status = AccountLabel(app);
        if (running > 0) {
            status += std::string(" · ") + Tr(Str::StatusRunning) + " " + std::to_string(running);
        }

        const std::vector<std::string> items{
            Tr(Str::MenuLaunch), Tr(Str::MenuVersions), Tr(Str::MenuContent), Tr(Str::MenuSkin),
            Tr(Str::MenuVerify), Tr(Str::MenuAccount),  Tr(Str::MenuSessions),
            Tr(Str::MenuSettings), Tr(Str::MenuAbout),  Tr(Str::MenuExit)};
        const int choice = app.ui->Menu(Tr(Str::AppTitle), items, status);
        if (choice < 0) break;
        switch (choice) {
            case 0: ScreenLaunch(app); break;
            case 1: ScreenVersions(app); break;
            case 2: ScreenContent(app); break;
            case 3: ScreenSkin(app); break;
            case 4: ScreenVerify(app); break;
            case 5: ScreenAccount(app); break;
            case 6: ScreenSessions(app); break;
            case 7: ScreenSettings(app); break;
            case 8: ScreenAbout(app); break;
            default: return 0;
        }
    }
    return 0;
}

// ------------------------------------------------------------------ 命令行参数

struct Options {
    bool help = false;
    bool version = false;
    bool plain = false;
    bool plainSet = false;
    bool tuiSet = false;
    bool jsonOut = false;
    std::string lang;
    std::string listMode;  // "list" / "installed"
    std::string install;
    std::string installLoader;
    std::string verify;
    std::string launch;
    std::string account;
    std::string gameDir;
};

bool ParseOptions(const std::vector<std::string>& args, Options& options) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        auto next = [&](std::string& target) {
            if (i + 1 >= args.size()) return false;
            target = args[++i];
            return true;
        };

        if (arg == "--help" || arg == "-h") {
            options.help = true;
        } else if (arg == "--version" || arg == "-v") {
            options.version = true;
        } else if (arg == "--plain") {
            options.plain = true;
            options.plainSet = true;
        } else if (arg == "--tui") {
            options.tuiSet = true;
            options.plain = false;
        } else if (arg == "--json") {
            options.jsonOut = true;
        } else if (arg == "--lang") {
            if (!next(options.lang)) return false;
        } else if (arg == "--list") {
            options.listMode = "list";
        } else if (arg == "--installed") {
            options.listMode = "installed";
        } else if (arg == "--install") {
            if (!next(options.install)) return false;
        } else if (arg == "--install-loader") {
            if (!next(options.installLoader)) return false;
        } else if (arg == "--verify") {
            if (!next(options.verify)) return false;
        } else if (arg == "--launch") {
            if (!next(options.launch)) return false;
        } else if (arg == "--account") {
            if (!next(options.account)) return false;
        } else if (arg == "--game-dir") {
            if (!next(options.gameDir)) return false;
        } else {
            return false;
        }
    }
    return true;
}

void PrintVersionList(const App& app, const Options& options) {
    if (options.listMode == "installed") {
        const auto ids = InstalledVersions(app.gameDir);
        if (options.jsonOut) {
            std::cout << json(ids).dump(2) << std::endl;
            return;
        }
        for (const auto& id : ids) std::cout << id << std::endl;
        return;
    }

    const json list = voxel::ListVersions(app.settings, false);
    if (options.jsonOut) {
        std::cout << list.dump(2) << std::endl;
        return;
    }
    if (list.contains("versions") && list["versions"].is_array()) {
        for (const auto& item : list["versions"]) {
            const std::string id = StrField(item, "id");
            if (id.empty()) continue;
            std::cout << id << "\t" << StrField(item, "type")
                      << (BoolField(item, "installed") ? "\tinstalled" : "") << std::endl;
        }
    }
    const std::string error = StrField(list, "error");
    if (!error.empty()) std::cerr << "error: " << error << std::endl;
}

int Run(const std::vector<std::string>& args) {
    Options options;
    if (!ParseOptions(args, options)) {
        std::cerr << "unknown option; try --help" << std::endl;
        return 2;
    }

    const json cliConfig = LoadCliConfig();
    // 语言：命令行 > 配置文件 > 默认中文。放在 --help 之前，
    // 否则 --lang en --help 打出来的还是中文
    std::string lang = options.lang;
    if (lang.empty()) lang = StrField(cliConfig, "lang", "zh");
    voxel::cli::SetLang(lang == "en" ? Lang::En : Lang::Zh);

    if (options.help) {
        std::cout << Tr(Str::HelpBody) << std::endl;
        return 0;
    }
    if (options.version) {
        std::cout << "voxel-cli " << kCliVersion << " (" << PlatformName() << ")" << std::endl;
        return 0;
    }

    App app;
    app.settings = voxel::LoadSettings();

    // 游戏目录：命令行覆盖（不写回配置）
    if (!options.gameDir.empty()) {
        app.settings["gameDir"] = options.gameDir;
    }
    app.gameDir = voxel::ResolveGameDir(app.settings);

    if (options.account.empty()) {
        voxel::LoadAccount(app.account);
    } else {
        if (!voxel::ValidOfflineName(options.account)) {
            std::cerr << Tr(Str::OfflineNameInvalid) << std::endl;
            return 2;
        }
        app.account = voxel::MakeOfflineAccount(options.account);
        voxel::SaveAccount(app.account);
    }

    // 呈现方式：命令行 > 配置文件 > 自动（终端决定）
    bool wantTui = true;
    const std::string mode = StrField(cliConfig, "mode", "tui");
    wantTui = mode != "plain";
    if (options.plainSet) wantTui = false;
    if (options.tuiSet) wantTui = true;

    const bool canTui = Term::Init(!wantTui);
    const bool tui = wantTui && canTui;
    app.tui = tui;
    Ui ui(tui);
    app.ui = &ui;

    int exitCode = 0;
    do {
        if (!options.listMode.empty()) {
            PrintVersionList(app, options);
            break;
        }
        if (!options.install.empty()) {
            exitCode = InstallVersion(app, options.install) ? 0 : 1;
            break;
        }
        if (!options.installLoader.empty()) {
            // mc:loader[:version]
            std::vector<std::string> parts;
            std::string token;
            for (char ch : options.installLoader) {
                if (ch == ':') {
                    parts.push_back(token);
                    token.clear();
                } else {
                    token.push_back(ch);
                }
            }
            parts.push_back(token);
            if (parts.size() < 2) {
                std::cerr << "expected <mc>:<loader>[:<version>]" << std::endl;
                exitCode = 2;
                break;
            }
            try {
                const std::string version = parts.size() > 2 ? parts[2] : std::string();
                const json result = voxel::loader::InstallLoader(app.settings, app.gameDir, parts[0],
                                                                 parts[1], version, "");
                std::cout << result.dump(2) << std::endl;
            } catch (const std::exception& error) {
                std::cerr << error.what() << std::endl;
                exitCode = 1;
            }
            break;
        }
        if (!options.verify.empty()) {
            exitCode = VerifyVersionFlow(app, options.verify) ? 0 : 1;
            break;
        }
        if (!options.launch.empty()) {
            if (app.account.name.empty()) {
                std::cerr << Tr(Str::LaunchNoAccount) << std::endl;
                exitCode = 2;
                break;
            }
            exitCode = LaunchVersion(app, options.launch) ? 0 : 1;
            break;
        }

        ui.Banner();
        exitCode = RunInteractive(app);
    } while (false);

    voxel::Launcher::Instance().Shutdown();
    Term::Restore();
    return exitCode;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    for (int i = 1; i < argc; ++i) args.push_back(voxel::WideToUtf8(argv[i]));
    return Run(args);
}
#else
int main(int argc, char** argv) {
    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
    return Run(args);
}
#endif
