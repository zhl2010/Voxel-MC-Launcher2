#ifdef _WIN32
// winsock2.h 必须在任何 windows.h 之前包含（commands.h 会间接引入 windows.h）。
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "commands.h"

#include "bridge.h"

#include "../core/auth.h"
#include "../core/config.h"
#include "../core/crypto.h"
#include "../core/curseforge.h"
#include "../core/dirs.h"
#include "../core/fs.h"
#include "../core/installer.h"
#include "../core/loader.h"
#include "../core/mods.h"
#include "../core/modpack.h"
#include "../core/oauth.h"
#include "../core/skin.h"
#include "../core/util.h"
#include "../core/vmeta.h"
#include "../core/versions.h"
#include "../launch/launch.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#ifdef _WIN32
#include <random>
#endif
#include <stdexcept>
#include <string>
#include <vector>

namespace voxel::app {
namespace {

nlohmann::json EmitEnvelope(const std::string& type, const nlohmann::json& data) {
    return nlohmann::json{{"type", type}, {"data", data}};
}

#ifdef _WIN32
std::string UrlDecode(const std::string& text) {
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '+') out.push_back(' ');
        else if (text[i] == '%' && i + 2 < text.size()) {
            const int hi = hex(text[i + 1]), lo = hex(text[i + 2]);
            if (hi >= 0 && lo >= 0) { out.push_back(static_cast<char>((hi << 4) | lo)); i += 2; }
            else out.push_back(text[i]);
        } else out.push_back(text[i]);
    }
    return out;
}

// 微软浏览器授权码登录的本机回调服务器：只监听 127.0.0.1/::1，接收 /auth-response 后立即退出。
class MicrosoftOAuthCallback {
  public:
    ~MicrosoftOAuthCallback() {
        if (v4_ != INVALID_SOCKET) closesocket(v4_);
        if (v6_ != INVALID_SOCKET) closesocket(v6_);
        if (wsaReady_) WSACleanup();
    }

    bool Open() {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsaReady_ = true;
        for (int port : {29111, 29112, 29113, 29114, 29115}) {
            SOCKET s4 = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s4 == INVALID_SOCKET) continue;
            sockaddr_in a4{};
            a4.sin_family = AF_INET;
            a4.sin_port = htons(static_cast<u_short>(port));
            inet_pton(AF_INET, "127.0.0.1", &a4.sin_addr);
            if (bind(s4, reinterpret_cast<sockaddr*>(&a4), sizeof(a4)) != 0 || listen(s4, 4) != 0) {
                closesocket(s4);
                continue;
            }
            v4_ = s4;
            port_ = port;
            SOCKET s6 = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
            if (s6 != INVALID_SOCKET) {
                sockaddr_in6 a6{};
                a6.sin6_family = AF_INET6;
                a6.sin6_port = htons(static_cast<u_short>(port));
                a6.sin6_addr = in6addr_loopback;
                if (bind(s6, reinterpret_cast<sockaddr*>(&a6), sizeof(a6)) == 0 && listen(s6, 4) == 0) v6_ = s6;
                else closesocket(s6);
            }
            return true;
        }
        return false;
    }

    int port() const { return port_; }

    bool WaitForCode(const std::string& expectedState, std::string& code, std::string& error,
                     int timeoutSeconds) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds);
        while (std::chrono::steady_clock::now() < deadline) {
            fd_set readSet;
            FD_ZERO(&readSet);
            SOCKET maxSock = INVALID_SOCKET;
            if (v4_ != INVALID_SOCKET) { FD_SET(v4_, &readSet); maxSock = std::max(maxSock, v4_); }
            if (v6_ != INVALID_SOCKET) { FD_SET(v6_, &readSet); maxSock = std::max(maxSock, v6_); }
            timeval tv{1, 0};
            const int ready = select(0, &readSet, nullptr, nullptr, &tv);
            if (ready <= 0) continue;
            SOCKET listener = (v4_ != INVALID_SOCKET && FD_ISSET(v4_, &readSet)) ? v4_ : v6_;
            SOCKET client = accept(listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) continue;
            std::string request;
            char buffer[4096];
            while (request.find("\r\n\r\n") == std::string::npos && request.size() < 16384) {
                const int n = recv(client, buffer, sizeof(buffer), 0);
                if (n <= 0) break;
                request.append(buffer, static_cast<size_t>(n));
            }
            std::string target;
            const size_t firstLineEnd = request.find("\r\n");
            if (firstLineEnd != std::string::npos) {
                const std::string line = request.substr(0, firstLineEnd);
                const size_t sp1 = line.find(' '), sp2 = sp1 == std::string::npos ? std::string::npos : line.find(' ', sp1 + 1);
                if (sp1 != std::string::npos && sp2 != std::string::npos) target = line.substr(sp1 + 1, sp2 - sp1 - 1);
            }
            const bool isCallback = target.rfind("/auth-response", 0) == 0;
            std::string cbCode, cbState, cbError, cbErrorDesc;
            if (isCallback) {
                const size_t q = target.find('?');
                if (q != std::string::npos) {
                    std::string query = target.substr(q + 1);
                    size_t pos = 0;
                    while (pos < query.size()) {
                        const size_t amp = query.find('&', pos);
                        const std::string pair = query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
                        const size_t eq = pair.find('=');
                        if (eq != std::string::npos) {
                            const std::string key = UrlDecode(pair.substr(0, eq));
                            const std::string val = UrlDecode(pair.substr(eq + 1));
                            if (key == "code") cbCode = val;
                            else if (key == "state") cbState = val;
                            else if (key == "error") cbError = val;
                            else if (key == "error_description") cbErrorDesc = val;
                        }
                        if (amp == std::string::npos) break;
                        pos = amp + 1;
                    }
                }
            }
            const std::string body = isCallback
                ? "<!doctype html><html><head><meta charset='utf-8'><title>Microsoft 登录</title></head><body style='font-family:sans-serif;padding:40px'><h2>登录完成</h2><p>可以关闭此页面并返回 Voxel 启动器。</p></body></html>"
                : "<!doctype html><html><body><h2>Not found</h2></body></html>";
            const std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                                         std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            send(client, response.data(), static_cast<int>(response.size()), 0);
            closesocket(client);
            if (!isCallback) continue;
            if (!expectedState.empty() && cbState != expectedState) { error = "微软登录回调 state 不匹配"; return false; }
            if (!cbError.empty()) { error = "微软登录失败：" + (cbErrorDesc.empty() ? cbError : cbErrorDesc); return false; }
            if (cbCode.empty()) { error = "微软登录回调缺少 code"; return false; }
            code = cbCode;
            return true;
        }
        error = "微软浏览器登录超时，请重新尝试";
        return false;
    }

  private:
    SOCKET v4_ = INVALID_SOCKET;
    SOCKET v6_ = INVALID_SOCKET;
    int port_ = 0;
    bool wsaReady_ = false;
};
#endif

}  // namespace

nlohmann::json BuildAppInfo(const nlohmann::json& settings, Host& host) {
    const std::wstring gameDir = voxel::ResolveGameDir(settings);
    const std::wstring dataDir = voxel::UserDataDir();

    // 默认游戏目录与 ResolveGameDir 保持一致：exe 同级 .minecraft
    const std::wstring defaultGameDir = voxel::ResolveGameDir(nlohmann::json::object());

    int totalMemory = voxel::SystemMemoryMb();
    if (totalMemory <= 0) totalMemory = 8192;

    const voxel::JavaInfo java = voxel::SelectJava(settings, gameDir, 0, nullptr);

    return nlohmann::json{
        {"version", "2.6.1"},
        {"emlVersion", "native"},
        {"electron", "—"},
        {"chrome", "—"},
        {"node", "—"},
        {"platform", host.Platform()},
        {"arch", host.Arch()},
        {"gameDir", voxel::WideToUtf8(gameDir)},
        {"defaultGameDir", voxel::WideToUtf8(defaultGameDir)},
        {"gameDirIsCustom", !settings.value("gameDir", std::string()).empty()},
        {"versionsDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"versions"))},
        {"instanceDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"versions"))},
        {"dataDir", voxel::WideToUtf8(dataDir)},
        {"modsDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"mods"))},
        {"savesDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"saves"))},
        {"resourcepacksDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"resourcepacks"))},
        {"shaderpacksDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"shaderpacks"))},
        {"crashReportsDir", voxel::WideToUtf8(voxel::fs::Join(gameDir, L"crash-reports"))},
        // 启动器日志跟用户数据一起放在 VOXEL/logs，不在游戏目录里
        {"logsDir", voxel::WideToUtf8(voxel::fs::Join(dataDir, L"logs"))},
        {"userData", voxel::WideToUtf8(dataDir)},
        {"totalMemoryMB", totalMemory},
        {"javaPath", voxel::WideToUtf8(java.path)},
        {"javaVersion", voxel::WideToUtf8(java.version)},
        {"javaMajor", java.major},
    };
}

Commands::Commands(std::shared_ptr<Bridge> bridge, Host& host)
    : bridge_(std::move(bridge)), host_(host) {
    // 便携模式：数据目录在 exe 同级的 VOXEL/ 下。
    // 首次升级到这个版本时，把旧的用户目录配置与账户搬过来。
    voxel::MigrateLegacyDataIfNeeded();
    settings_ = voxel::LoadSettings();
}

nlohmann::json Commands::Snapshot() {
    std::lock_guard<std::mutex> lock(settingsMutex_);
    return settings_;
}

void Commands::Replace(const nlohmann::json& next) {
    std::lock_guard<std::mutex> lock(settingsMutex_);
    settings_ = next;
}

nlohmann::json Commands::Settings() { return Snapshot(); }

void Commands::CancelAll() {
    {
        std::lock_guard<std::mutex> lock(downloadCancelsMutex_);
        for (const auto& entry : downloadCancels_) {
            if (entry.second) entry.second->store(true);
        }
    }
    // 正在启动/校验的游戏会话也一并请求中止；已经进入运行态的游戏由 Launcher::Shutdown 解除监控。
    voxel::Launcher::Instance().Cancel();
}

void Commands::Register() {
    const auto bridge = bridge_;
    const auto emitGame = [bridge](const std::string& event, const nlohmann::json& payload) {
        bridge->Emit(event, payload);
    };
    // 后台任务登记：同一 taskId 同时只允许一个。之前直接覆盖 map，重复点击同一整合包/版本会起多个
    // worker，旧任务失去取消令牌后即使界面报“失败/取消”仍在后台下载并写同一个实例目录。
    const auto setDownloadCancel = [this](const std::string& id,
                                          const std::shared_ptr<std::atomic<bool>>& flag) -> bool {
        std::lock_guard<std::mutex> lock(downloadCancelsMutex_);
        return downloadCancels_.emplace(id, flag).second;
    };
    // 只允许任务清除自己的令牌，不能把后来者的令牌顺手删掉
    const auto clearDownloadCancel = [this](const std::string& id,
                                            const std::shared_ptr<std::atomic<bool>>& flag) {
        std::lock_guard<std::mutex> lock(downloadCancelsMutex_);
        const auto it = downloadCancels_.find(id);
        if (it != downloadCancels_.end() && it->second == flag) downloadCancels_.erase(it);
    };

    // ---- 引导与设置 ----
    bridge_->Register("app_bootstrap", [this](const nlohmann::json&) {
        const nlohmann::json current = Snapshot();
        voxel::Account account;
        nlohmann::json accountJson = nullptr;
        if (voxel::LoadAccount(account)) accountJson = account.ToJson();
        return nlohmann::json{
            {"settings", current},
            {"account", accountJson},
            {"gameState", voxel::Launcher::Instance().State()},
            {"appInfo", BuildAppInfo(current, host_)},
        };
    });

    bridge_->Register("app_info", [this](const nlohmann::json&) {
        return BuildAppInfo(Snapshot(), host_);
    });

    bridge_->Register("settings_save", [this](const nlohmann::json& args) {
        const nlohmann::json patch =
            args.contains("patch") ? args["patch"] : nlohmann::json::object();
        std::lock_guard<std::mutex> lock(settingsMutex_);
        const nlohmann::json next = voxel::MergeAllowed(patch, settings_);
        if (!voxel::SaveSettings(next)) throw std::runtime_error("配置写入失败");
        settings_ = next;
        return next;
    });

    // ---- 界面缩放 ----
    bridge_->Register("ui_set_scale", [this](const nlohmann::json& args) {
        const int value = args.value("value", 100);
        {
            std::lock_guard<std::mutex> lock(settingsMutex_);
            settings_["uiScale"] = value;
            voxel::SaveSettings(settings_);
        }
        host_.ApplyZoom(value);
        return nlohmann::json(value);
    });

    // ---- 模组加载器 ----
    bridge_->RegisterAsync("loaders_list", [this](const nlohmann::json& args, Reply reply) {
        const std::string mcVersion = args.value("mcVersion", std::string());
        try {
            reply.Ok(voxel::loader::ListLoaders(Snapshot(), mcVersion));
        } catch (const std::exception& error) {
            reply.Fail(std::string("加载器列表获取失败：") + error.what());
        }
    });

    bridge_->RegisterAsync("loaders_versions", [this](const nlohmann::json& args, Reply reply) {
        const std::string mcVersion = args.value("mcVersion", std::string());
        const std::string loader = args.value("loader", std::string("forge"));
        try {
            reply.Ok(voxel::loader::LoaderVersions(Snapshot(), mcVersion, loader));
        } catch (const std::exception& error) {
            reply.Fail(std::string("加载器版本列表获取失败：") + error.what());
        }
    });

    bridge_->RegisterAsync("loader_install", [this, setDownloadCancel,
                                              clearDownloadCancel](const nlohmann::json& args,
                                                                   Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        const std::string mcVersion = payload.value("gameVersion", std::string());
        const std::string loader = payload.value("loader", std::string());
        const std::string loaderVersion = payload.value("loaderVersion", std::string());
        const std::string customName = payload.value("customName", std::string());
        // 前端按 "loader:<游戏版本>" 登记任务行，游戏文件下载的进度就能显示出来
        const std::string taskId = "loader:" + mcVersion;
        const std::string installKey = customName.empty() ? mcVersion + "|" + loader : customName;
        {
            std::lock_guard<std::mutex> lock(loaderInstallsMutex_);
            if (loaderInstalls_.count(installKey)) {
                reply.Fail("该加载器实例正在安装中，请等待当前安装完成");
                return;
            }
            loaderInstalls_.insert(installKey);
        }
        // RAII：无论安装成功、失败还是抛异常，结束后都释放占位
        std::unique_ptr<void, std::function<void(void*)>> installGuard(
            reinterpret_cast<void*>(1), [this, installKey](void*) {
                std::lock_guard<std::mutex> lock(loaderInstallsMutex_);
                loaderInstalls_.erase(installKey);
            });
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        if (!setDownloadCancel(taskId, cancel)) {
            reply.Fail("该任务正在进行中，请等待完成或先在任务列表取消它");
            return;
        }
        const auto progress = [this, taskId](const nlohmann::json& data) {
            nlohmann::json tagged = data;
            tagged["taskId"] = taskId;
            bridge_->Emit("game:event", EmitEnvelope("progress", tagged));
        };
        try {
            const nlohmann::json current = Snapshot();
            nlohmann::json installed =
                voxel::loader::InstallLoader(current, voxel::ResolveGameDir(current), mcVersion,
                                             loader, loaderVersion, customName);
            // 装完立刻独立化：合并清单 + 复制 jar，之后原版父版本可以单独删
            const std::string installedId = installed.value("id", std::string());
            if (!installedId.empty()) {
                std::wstring flattenError;
                if (!voxel::FlattenInstance(voxel::ResolveGameDir(current), current, installedId,
                                            &flattenError)) {
                    installed["flattenError"] = voxel::WideToUtf8(flattenError);
                }
                // 再把游戏文件一次装完（库 / 资源 / natives），别等点启动才补
                std::wstring ensureError;
                installed["gameFilesReady"] =
                    voxel::EnsureInstance(voxel::ResolveGameDir(current), current, installedId,
                                          cancel.get(), progress, &ensureError);
                if (!ensureError.empty()) installed["gameFilesError"] = voxel::WideToUtf8(ensureError);
            }
            reply.Ok(installed);
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
        clearDownloadCancel(taskId, cancel);
    });

    // ---- Modrinth 内容：模组 / 资源包 / 光影包 ----
    bridge_->RegisterAsync("mods_search", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        try {
            if (payload.value("source", std::string("modrinth")) == "curseforge") {
                reply.Ok(voxel::curseforge::Search(Snapshot(), payload));
            } else {
                reply.Ok(voxel::mods::Search(Snapshot(), payload));
            }
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    bridge_->RegisterAsync("mods_versions", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        try {
            const nlohmann::json current = Snapshot();
            if (payload.value("source", std::string("modrinth")) == "curseforge") {
                reply.Ok(voxel::curseforge::Versions(current, payload));
            } else {
                // 给依赖检查补充本机游戏目录上下文；目标实例由前端 payload.targetVersionId 指定。
                nlohmann::json enriched = payload;
                if (!enriched.contains("gameDir")) {
                    enriched["gameDir"] = voxel::WideToUtf8(voxel::ResolveGameDir(current));
                }
                reply.Ok(voxel::mods::Versions(current, enriched));
            }
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    bridge_->RegisterAsync("mods_install", [this, setDownloadCancel,
                                            clearDownloadCancel](const nlohmann::json& args,
                                                                 Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        const std::string projectId = payload.value("projectId", std::string());
        const std::string taskId =
            "mod:" + (projectId.empty() ? payload.value("versionId", std::string()) : projectId);
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        if (!setDownloadCancel(taskId, cancel)) {
            reply.Fail("该模组内容正在安装中，请等待完成或先在任务列表取消它");
            return;
        }
        try {
            const nlohmann::json current = Snapshot();
            const auto progress = [this, taskId](const nlohmann::json& data) {
                nlohmann::json tagged = data;
                tagged["taskId"] = taskId;
                bridge_->Emit("game:event", EmitEnvelope("progress", tagged));
            };
            if (payload.value("source", std::string("modrinth")) == "curseforge") {
                reply.Ok(voxel::curseforge::Install(current, voxel::ResolveGameDir(current), payload,
                                                    cancel.get(), progress));
            } else {
                reply.Ok(voxel::mods::Install(current, voxel::ResolveGameDir(current), payload,
                                              cancel.get(), progress));
            }
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
        clearDownloadCancel(taskId, cancel);
    });

    bridge_->RegisterAsync("mods_installed", [this](const nlohmann::json& args, Reply reply) {
        const std::string target = args.value("versionId", std::string());
        try {
            const nlohmann::json current = Snapshot();
            reply.Ok(voxel::mods::Installed(current, voxel::ResolveGameDir(current), target));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    // ---- 整合包 ----
    bridge_->Register("modpack_pick", [this](const nlohmann::json&) {
        return nlohmann::json(voxel::WideToUtf8(voxel::PickZipFile(host_.Window())));
    });

    bridge_->RegisterAsync("modpack_import", [this, setDownloadCancel,
                                              clearDownloadCancel](const nlohmann::json& args,
                                                                   Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        const std::string zipPath = payload.value("path", std::string());
        if (zipPath.empty()) {
            reply.Fail("没有选择整合包文件");
            return;
        }
        const std::string taskId = "modpack:" + zipPath;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        if (!setDownloadCancel(taskId, cancel)) {
            reply.Fail("这个整合包文件正在导入中，请等待完成或先在任务列表取消它");
            return;
        }
        try {
            const nlohmann::json current = Snapshot();
            const auto progress = [this, taskId](const nlohmann::json& data) {
                nlohmann::json tagged = data;
                tagged["taskId"] = taskId;
                bridge_->Emit("game:event", EmitEnvelope("progress", tagged));
            };
            reply.Ok(voxel::modpack::Import(current, voxel::ResolveGameDir(current),
                                            voxel::Utf8ToWide(zipPath),
                                            payload.value("name", std::string()), cancel.get(),
                                            progress));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
        clearDownloadCancel(taskId, cancel);
    });

    bridge_->RegisterAsync("modpack_install", [this, setDownloadCancel,
                                               clearDownloadCancel](const nlohmann::json& args,
                                                                    Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        const std::string projectId = payload.value("projectId", std::string());
        const std::string taskId = "modpack:" + projectId;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        if (!setDownloadCancel(taskId, cancel)) {
            reply.Fail("该整合包正在安装中，请等待完成或先在任务列表取消它");
            return;
        }
        try {
            const nlohmann::json current = Snapshot();
            const auto progress = [this, taskId](const nlohmann::json& data) {
                nlohmann::json tagged = data;
                tagged["taskId"] = taskId;
                bridge_->Emit("game:event", EmitEnvelope("progress", tagged));
            };
            reply.Ok(voxel::modpack::InstallOnline(
                current, voxel::ResolveGameDir(current), projectId,
                payload.value("versionId", std::string()), payload.value("name", std::string()),
                cancel.get(), progress));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
        clearDownloadCancel(taskId, cancel);
    });

    bridge_->RegisterAsync("modpack_list", [this](const nlohmann::json&, Reply reply) {
        try {
            const nlohmann::json current = Snapshot();
            reply.Ok(voxel::modpack::Installed(voxel::ResolveGameDir(current)));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    // ---- 本地内容管理：列出 / 启停 / 删除 / 打开目录 ----
    bridge_->RegisterAsync("mods_local_list", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        try {
            const nlohmann::json current = Snapshot();
            reply.Ok(voxel::mods::LocalList(current, voxel::ResolveGameDir(current), payload));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    bridge_->RegisterAsync("mods_set_enabled", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        try {
            const nlohmann::json current = Snapshot();
            reply.Ok(voxel::mods::SetEnabled(current, voxel::ResolveGameDir(current), payload));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    bridge_->RegisterAsync("mods_remove", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        try {
            const nlohmann::json current = Snapshot();
            reply.Ok(voxel::mods::Remove(current, voxel::ResolveGameDir(current), payload));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    // 打开某个内容目录（模组 / 资源包 / 光影，可指定实例）
    bridge_->Register("mods_open_folder", [this](const nlohmann::json& args) {
        const std::string projectType = args.value("projectType", std::string("mod"));
        const std::string targetId = args.value("targetVersionId", std::string());
        const nlohmann::json current = Snapshot();
        const std::wstring gameDir = voxel::ResolveGameDir(current);
        const std::string folder = voxel::mods::DirNameFor(projectType);
        std::wstring path = voxel::fs::Join(gameDir, voxel::Utf8ToWide(folder));
        if (!targetId.empty() && voxel::SafeVersionId(targetId)) {
            path = voxel::fs::Join(voxel::fs::Join(voxel::fs::Join(gameDir, L"versions"),
                                                   voxel::Utf8ToWide(targetId)),
                                   voxel::Utf8ToWide(folder));
        }
        if (!voxel::fs::EnsureDir(path)) throw std::runtime_error("无法创建目录");
        host_.OpenDirectory(path);
        return nlohmann::json::object();
    });

    bridge_->RegisterAsync("mods_icon", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json payload =
            args.contains("payload") ? args["payload"] : nlohmann::json::object();
        try {
            reply.Ok(voxel::mods::Icon(Snapshot(), payload));
        } catch (const std::exception& error) {
            reply.Fail(error.what());
        }
    });

    // ---- 版本清单（要联网，走工作线程）----
    bridge_->RegisterAsync("versions_list", [this](const nlohmann::json& args, Reply reply) {
        const bool force = args.value("force", false);
        try {
            nlohmann::json payload = voxel::ListVersions(Snapshot(), force);
            // 把自定义显示名 / 图标一并带上，前端不用再拉一次
            const nlohmann::json meta = voxel::vmeta::All();
            if (payload.contains("versions") && payload["versions"].is_array()) {
                for (auto& item : payload["versions"]) {
                    const std::string id = item.value("id", std::string());
                    if (!meta.contains(id)) continue;
                    const auto& m = meta[id];
                    const std::string name = m.value("displayName", std::string());
                    if (!name.empty()) item["displayName"] = name;
                    const std::string icon = m.value("icon", std::string());
                    if (!icon.empty()) item["icon"] = icon;
                }
            }
            reply.Ok(payload);
        } catch (const std::exception& error) {
            reply.Fail(std::string("版本清单获取失败：") + error.what());
        }
    });

    bridge_->Register("versions_open_folder", [this](const nlohmann::json& args) {
        const std::string id = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(id)) throw std::runtime_error("版本名非法");
        const std::wstring dir =
            voxel::fs::Join(voxel::fs::Join(voxel::ResolveGameDir(Snapshot()), L"versions"),
                            voxel::Utf8ToWide(id));
        if (!voxel::fs::Exists(dir)) throw std::runtime_error("该版本目录不存在");
        host_.OpenDirectory(dir);
        return nlohmann::json::object();
    });

    bridge_->Register("versions_delete", [this](const nlohmann::json& args) {
        const std::string id = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(id)) throw std::runtime_error("版本名非法");
        // 同步命令运行在界面线程上：用 try_lock 避免后台正在安装/启动准备时卡死界面；
        // 真正删除前还会检查活动会话，运行中/启动中的版本及其依赖实例一律拒绝删除。
        std::unique_lock<std::recursive_mutex> instanceLock(voxel::InstanceOperationMutex(),
                                                             std::try_to_lock);
        if (!instanceLock.owns_lock()) {
            throw std::runtime_error("正在执行安装、校验或启动准备，请稍后再删除");
        }
        auto versionActive = [](const std::string& vid) {
            const nlohmann::json state = voxel::Launcher::Instance().State();
            if (!state.is_object() || !state.contains("sessions") || !state["sessions"].is_array()) {
                return false;
            }
            for (const auto& session : state["sessions"]) {
                if (!session.is_object()) continue;
                const std::string status = session.value("status", std::string());
                if (status == "idle") continue;
                if (session.value("id", std::string()) == vid) return true;
            }
            return false;
        };
        if (versionActive(id)) {
            throw std::runtime_error("该版本正在运行或启动中，请先关闭游戏后再删除");
        }
        const std::wstring versionsDir =
            voxel::fs::Join(voxel::ResolveGameDir(Snapshot()), L"versions");
        const std::wstring dir = voxel::fs::Join(versionsDir, voxel::Utf8ToWide(id));
        if (!voxel::fs::Exists(dir)) throw std::runtime_error("该版本目录不存在");
        // 删除前先看有没有实例继承它：实例的 json 只写 inheritsFrom，
        // 父版本一删，这些实例会全部启动失败。
        std::vector<std::wstring> dependents;
        for (const auto& child : voxel::fs::ListDirs(versionsDir)) {
            if (child == voxel::Utf8ToWide(id)) continue;
            const std::string text = voxel::fs::ReadText(
                voxel::fs::Join(voxel::fs::Join(versionsDir, child), child + L".json"));
            if (text.empty()) continue;
            try {
                const nlohmann::json parsed = nlohmann::json::parse(text);
                if (parsed.value("inheritsFrom", std::string()) == id) dependents.push_back(child);
            } catch (const std::exception&) {
            }
        }
        if (!dependents.empty()) {
            if (!args.value("cascade", false)) {
                throw std::runtime_error("还有 " + std::to_string(dependents.size()) +
                                         " 个实例继承自 " + id + "（" +
                                         voxel::WideToUtf8(dependents.front()) + " 等），请先删除这些实例");
            }
            // 用户确认连依赖一起删：先删子实例，避免留下启动不了的孤儿 json
            for (const auto& child : dependents) {
                if (versionActive(voxel::WideToUtf8(child))) {
                    throw std::runtime_error("依赖实例 " + voxel::WideToUtf8(child) +
                                             " 正在运行或启动中，请先关闭游戏后再删除");
                }
            }
            for (const auto& child : dependents) {
                if (!voxel::fs::DeleteTree(voxel::fs::Join(versionsDir, child))) {
                    throw std::runtime_error("删除依赖实例 " + voxel::WideToUtf8(child) +
                                             " 失败，可能有文件被占用");
                }
            }
        }
        if (!voxel::fs::DeleteTree(dir)) throw std::runtime_error("删除失败，可能有文件被占用");
        return nlohmann::json{{"ok", true}};
    });

    // 一次性把所有"继承自别人"的实例改成自包含，之后父版本可以单独删
    bridge_->RegisterAsync("versions_make_independent", [this](const nlohmann::json&, Reply reply) {
        try {
            const nlohmann::json current = Snapshot();
            const std::wstring gameDir = voxel::ResolveGameDir(current);
            const std::wstring versionsDir = voxel::fs::Join(gameDir, L"versions");
            nlohmann::json changed = nlohmann::json::array();
            nlohmann::json failed = nlohmann::json::array();
            for (const auto& child : voxel::fs::ListDirs(versionsDir)) {
                const std::string id = voxel::WideToUtf8(child);
                if (!voxel::SafeVersionId(id)) continue;
                const std::string text = voxel::fs::ReadText(
                    voxel::fs::Join(voxel::fs::Join(versionsDir, child), child + L".json"));
                if (text.empty()) continue;
                const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
                if (parsed.is_discarded() || !parsed.is_object()) continue;
                if (!parsed.contains("inheritsFrom")) continue;
                std::wstring error;
                if (voxel::FlattenInstance(gameDir, current, id, &error)) {
                    changed.push_back(id);
                } else {
                    failed.push_back(
                        nlohmann::json{{"id", id}, {"error", voxel::WideToUtf8(error)}});
                }
            }
            reply.Ok(nlohmann::json{{"changed", changed}, {"failed", failed}});
        } catch (const std::exception& error) {
            reply.Fail(std::string("独立化失败：") + error.what());
        }
    });

    // ---- 离线账户 ----
    bridge_->Register("auth_offline", [](const nlohmann::json& args) {
        const std::string name = args.value("username", std::string());
        if (!voxel::ValidOfflineName(name)) {
            throw std::runtime_error("用户名需为 3–16 位字母、数字或下划线");
        }
        const voxel::Account account = voxel::MakeOfflineAccount(name);
        if (!voxel::SaveAccount(account)) throw std::runtime_error("账户信息写入失败");
        return account.ToJson();
    });

    bridge_->Register("auth_logout", [](const nlohmann::json&) {
        voxel::ClearAccount();
        return nlohmann::json(nullptr);
    });

    // ---- 第三方登录 ----
    // 浏览器授权码登录：打开微软官方 authorize 页面，浏览器登录后重定向到本机 localhost 回调，
    // 由启动器用授权码换取令牌。无需手动输入设备码。
    bridge_->RegisterAsync("auth_microsoft_browser", [this](const nlohmann::json& args, Reply reply) {
#ifdef _WIN32
        try {
            const nlohmann::json current = Snapshot();
            const std::string email = args.value("email", std::string());
            MicrosoftOAuthCallback callback;
            if (!callback.Open()) throw std::runtime_error("无法启动本机 Microsoft 登录回调服务（端口 29111–29115 被占用）");
            const std::string redirectUri = "http://localhost:" + std::to_string(callback.port()) + "/auth-response";
            std::random_device rd;
            const std::string state = std::to_string(rd()) + std::to_string(rd());
            const std::string authUrl = voxel::auth::MicrosoftAuthorizationUrl(redirectUri, email, state);
            reply.Event("game:event",
                        EmitEnvelope("log", {{"message", "请在浏览器打开 " + authUrl + " 完成 Microsoft 登录"},
                                             {"level", "INFO"}}));
            std::string code, callbackError;
            if (!callback.WaitForCode(state, code, callbackError, 300)) throw std::runtime_error(callbackError);
            std::string error;
            const voxel::Account account = voxel::auth::CompleteMicrosoftAuthorizationCodeLogin(
                current, code, redirectUri,
                [&](const std::string& status) {
                    reply.Event("game:event", EmitEnvelope("log", {{"message", status}, {"level", "INFO"}}));
                },
                &error);
            if (account.IsEmpty()) throw std::runtime_error(error);
            reply.Ok(account.ToJson());
        } catch (const std::exception& e) {
            reply.Fail(e.what());
        }
#else
        (void)args;
        reply.Fail("当前平台暂不支持浏览器授权码回调登录");
#endif
    });

    bridge_->RegisterAsync("auth_microsoft", [this](const nlohmann::json& args, Reply reply) {
        try {
            const nlohmann::json current = Snapshot();
            const std::string email = args.value("email", std::string());
            const voxel::auth::DeviceCode code =
                voxel::auth::StartMicrosoftDeviceCode(current, email);
            if (!code.ok) throw std::runtime_error(code.error);

            reply.Event("game:event",
                        EmitEnvelope("log", {{"message", "请在浏览器打开 " + code.verifyUrl +
                                                              " 并输入代码 " + code.userCode},
                                             {"level", "INFO"}}));

            std::string error;
            const voxel::Account account = voxel::auth::CompleteMicrosoftLogin(
                current, code,
                [&](const std::string& status) {
                    reply.Event("game:event",
                                EmitEnvelope("log", {{"message", status}, {"level", "INFO"}}));
                },
                &error);
            if (account.IsEmpty()) throw std::runtime_error(error);
            reply.Ok(account.ToJson());
        } catch (const std::exception& e) {
            reply.Fail(e.what());
        }
    });

    bridge_->RegisterAsync("auth_yggdrasil", [this](const nlohmann::json& args, Reply reply) {
        const nlohmann::json creds =
            args.contains("credentials") ? args["credentials"] : nlohmann::json::object();
        try {
            const nlohmann::json current = Snapshot();
            std::string error;
            const voxel::Account account = voxel::auth::YggdrasilLogin(
                current, creds.value("server", std::string()),
                creds.value("username", std::string()), creds.value("password", std::string()),
                &error);
            if (account.IsEmpty()) throw std::runtime_error(error);
            reply.Ok(account.ToJson());
        } catch (const std::exception& e) {
            reply.Fail(e.what());
        }
    });

    bridge_->Register("skin_get", [](const nlohmann::json&) { return voxel::SkinInfo(); });

    bridge_->Register("skin_set_model", [](const nlohmann::json& args) {
        const std::string model = args.value("model", std::string());
        if (!voxel::SetSkinModel(model)) {
            throw std::runtime_error("皮肤模型只能是 steve 或 alex");
        }
        return voxel::SkinInfo();
    });

    bridge_->RegisterAsync("skin_face", [this](const nlohmann::json&, Reply reply) {
        // 在线账户的皮肤需要联网取，所以是异步命令。
        voxel::Account account;
        if (!voxel::LoadAccount(account) || account.IsEmpty() || account.type == "crack") {
            reply.Ok(nlohmann::json(nullptr));
            return;
        }
        try {
            const std::string data = voxel::skin::OnlineSkinDataUrl(Snapshot(), account);
            reply.Ok(data.empty() ? nlohmann::json(nullptr) : nlohmann::json(data));
        } catch (const std::exception&) {
            reply.Ok(nlohmann::json(nullptr));
        }
    });

    bridge_->Register("skin_upload", [this](const nlohmann::json&) {
        // 自定义皮肤文件只对离线账户生效：在线账户使用 Microsoft / Yggdrasil 官方皮肤，
        // 在打开文件选择器之前先校验，界面置灰之外后端也拒绝越权调用。
        voxel::Account account;
        if (!voxel::LoadAccount(account) || account.IsEmpty()) {
            throw std::runtime_error("请先登录离线账户后再上传皮肤");
        }
        if (account.type != "crack") {
            throw std::runtime_error("仅离线账户可以上传自定义皮肤");
        }
        const std::wstring file = voxel::PickPngFile(host_.Window());
        if (file.empty()) return nlohmann::json(nullptr);
        std::string error;
        if (!voxel::ApplySkin(file, &error)) {
            throw std::runtime_error(error.empty() ? "皮肤文件无效" : error);
        }
        std::wstring name = file;
        const size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name = name.substr(slash + 1);
        return nlohmann::json{{"name", voxel::WideToUtf8(name)},
                              {"dataUrl", voxel::SkinDataUrl()}};
    });

    bridge_->Register("skin_clear", [](const nlohmann::json&) {
        voxel::Account account;
        if (!voxel::LoadAccount(account) || account.IsEmpty()) {
            throw std::runtime_error("请先登录离线账户");
        }
        if (account.type != "crack") {
            throw std::runtime_error("仅离线账户可以清除自定义皮肤");
        }
        voxel::ClearSkin();
        return nlohmann::json{{"ok", true}};
    });

    // ---- 目录选择 ----
    bridge_->Register("directories_choose_game", [this](const nlohmann::json&) {
        const std::wstring chosen =
            voxel::PickFolder(host_.Window(), voxel::ResolveGameDir(Snapshot()));
        return nlohmann::json(voxel::WideToUtf8(chosen));
    });

    bridge_->Register("directories_set_game_dir", [this](const nlohmann::json& args) {
        const std::string raw = args.value("value", std::string());
        std::lock_guard<std::mutex> lock(settingsMutex_);
        if (raw.empty()) {
            settings_["gameDir"] = "";
        } else {
            const std::wstring dir = voxel::Utf8ToWide(raw);
            if (dir.empty()) throw std::runtime_error("路径无效");
            // 网络路径（\\主机\共享）会让启动器主动向该主机发起连接；
            // 下载内容也可能落在别人的机器上，一律拒绝。
            if (dir.rfind(L"\\\\", 0) == 0 || dir.rfind(L"//", 0) == 0) {
                throw std::runtime_error("不支持网络路径，请选择本机文件夹");
            }
            if (!voxel::fs::Exists(dir)) {
                if (!voxel::fs::EnsureDir(dir)) throw std::runtime_error("无法创建该目录");
            } else if (!voxel::fs::IsDirectory(dir)) {
                throw std::runtime_error("该路径不是文件夹");
            }
            settings_["gameDir"] = raw;
        }
        if (!voxel::SaveSettings(settings_)) throw std::runtime_error("配置写入失败");
        return nlohmann::json{{"settings", settings_},
                              {"appInfo", BuildAppInfo(settings_, host_)}};
    });

    bridge_->Register("dialog_choose_java", [this](const nlohmann::json&) {
        const std::wstring file = voxel::PickJavaFile(host_.Window());
        return nlohmann::json(voxel::WideToUtf8(file));
    });

    bridge_->Register("mods_choose_dir", [this](const nlohmann::json& args) {
        const std::string current = args.value("currentDir", std::string());
        const std::wstring initial =
            current.empty() ? voxel::fs::Join(voxel::ResolveGameDir(Snapshot()), L"mods")
                            : voxel::Utf8ToWide(current);
        const std::wstring chosen = voxel::PickFolder(host_.Window(), initial);
        return nlohmann::json(voxel::WideToUtf8(chosen));
    });

    bridge_->Register("app_open_path", [this](const nlohmann::json& args) {
        std::string target = args.value("target", std::string());
        if (target.empty()) throw std::runtime_error("缺少目标路径");
        // 前端传的是命名目标，在这里解析成真实路径，避免落到进程 CWD 下
        const std::wstring gameDir = voxel::ResolveGameDir(Snapshot());
        std::wstring path;
        if (target == "game") {
            path = gameDir;
        } else if (target == "versions") {
            path = voxel::fs::Join(gameDir, L"versions");
        } else if (target == "mods") {
            path = voxel::fs::Join(gameDir, L"mods");
        } else if (target == "saves") {
            path = voxel::fs::Join(gameDir, L"saves");
        } else if (target == "resourcepacks") {
            path = voxel::fs::Join(gameDir, L"resourcepacks");
        } else if (target == "shaderpacks") {
            path = voxel::fs::Join(gameDir, L"shaderpacks");
        } else if (target == "crash-reports") {
            path = voxel::fs::Join(gameDir, L"crash-reports");
        } else if (target == "logs" || target == "latest-log") {
            path = voxel::fs::Join(voxel::UserDataDir(), L"logs");
        } else if (target == "userData") {
            path = voxel::UserDataDir();
        } else {
            path = voxel::Utf8ToWide(target);
        }
        if (!voxel::fs::Exists(path)) {
            if (!voxel::fs::EnsureDir(path)) throw std::runtime_error("目录不存在且无法创建");
        }
        // 只允许打开目录：打开文件会变成任意程序执行入口，一律拒绝。
        if (!voxel::fs::IsDirectory(path)) throw std::runtime_error("只支持打开文件夹");
        host_.OpenDirectory(path);
        return nlohmann::json::object();
    });

    // 以已安装版本为模板新建一个同配置实例。
    bridge_->Register("versions_create_instance", [this](const nlohmann::json& args) {
        const std::string source = args.value("source", std::string());
        if (!voxel::SafeVersionId(source)) throw std::runtime_error("版本名非法");
        const std::string requested = args.value("name", std::string());
        if (!requested.empty() && !voxel::SafeVersionId(requested)) {
            throw std::runtime_error("实例名包含非法字符（\\ / : * ? \" < > |）");
        }

        const nlohmann::json current = Snapshot();
        const std::wstring gameDir = voxel::ResolveGameDir(current);
        const std::wstring versionsDir = voxel::fs::Join(gameDir, L"versions");

        std::wstring error;
        const voxel::ResolvedVersion resolved =
            voxel::ResolveVersion(gameDir, current, source, &error);
        if (resolved.levels.empty()) {
            throw std::runtime_error(error.empty() ? "源版本不可用：" + source
                                                   : voxel::WideToUtf8(error));
        }

        const std::string base = requested.empty() ? source : requested;
        std::string id = base;
        for (int n = 2; voxel::fs::Exists(voxel::fs::Join(versionsDir, voxel::Utf8ToWide(id)));
             ++n) {
            id = base + "-" + std::to_string(n);
        }

        std::string type = "release";
        const std::wstring sourceJson =
            voxel::fs::Join(voxel::fs::Join(versionsDir, voxel::Utf8ToWide(source)),
                            voxel::Utf8ToWide(source) + L".json");
        const nlohmann::json sourceProfile =
            nlohmann::json::parse(voxel::fs::ReadText(sourceJson), nullptr, false);
        if (sourceProfile.is_object() && sourceProfile["type"].is_string()) {
            type = sourceProfile["type"].get<std::string>();
        }

        const std::wstring dir = voxel::fs::Join(versionsDir, voxel::Utf8ToWide(id));
        if (!voxel::fs::EnsureDir(dir)) {
            throw std::runtime_error("无法创建实例目录：" + voxel::WideToUtf8(dir));
        }
        nlohmann::json profile = nlohmann::json::object();
        profile["id"] = id;
        profile["inheritsFrom"] = source;
        profile["type"] = type;
        if (!voxel::fs::WriteTextAtomic(
                voxel::fs::Join(dir, voxel::Utf8ToWide(id) + L".json"), profile.dump(2))) {
            throw std::runtime_error("写入实例配置失败");
        }
        // 新实例一律自包含：清单合并进自己的 json，jar 也复制一份，
        // 之后删掉源版本不影响这个实例
        std::wstring flattenError;
        if (!voxel::FlattenInstance(gameDir, current, id, &flattenError)) {
            throw std::runtime_error("实例创建成功但独立化失败：" +
                                     voxel::WideToUtf8(flattenError));
        }
        return nlohmann::json{{"id", id}, {"source", source}};
    });

    // ---- 版本显示名与自定义图标 ----
    bridge_->Register("versions_meta", [](const nlohmann::json&) { return voxel::vmeta::All(); });

    bridge_->Register("versions_rename", [](const nlohmann::json& args) {
        const std::string id = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(id)) throw std::runtime_error("版本名非法");
        voxel::vmeta::Meta meta = voxel::vmeta::Load(id);
        if (args.contains("displayName") && args["displayName"].is_string()) {
            std::string name = args["displayName"].get<std::string>();
            // 按 UTF-8 字符边界截断，避免把汉字从中间切断
            if (name.size() > 64) {
                size_t cut = 64;
                while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) --cut;
                name.resize(cut);
            }
            meta.displayName = name;
        }
        if (args.contains("icon") && args["icon"].is_string()) {
            meta.icon = args["icon"].get<std::string>();
        }
        if (!voxel::vmeta::Save(id, meta)) throw std::runtime_error("保存失败");
        return nlohmann::json{{"versionId", id},
                              {"displayName", meta.displayName},
                              {"icon", meta.icon}};
    });

    // 单版本隔离覆盖（PCL 的「单独版本隔离」）：mode = default / on / off
    bridge_->Register("versions_set_isolation", [this](const nlohmann::json& args) {
        const std::string id = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(id)) throw std::runtime_error("版本名非法");
        const std::string mode = args.value("mode", std::string("default"));
        if (mode != "default" && mode != "on" && mode != "off") {
            throw std::runtime_error("隔离模式非法");
        }
        voxel::vmeta::Meta meta = voxel::vmeta::Load(id);
        meta.isolation = mode == "default" ? std::string() : mode;
        if (!voxel::vmeta::Save(id, meta)) throw std::runtime_error("保存失败");
        const nlohmann::json current = Snapshot();
        return nlohmann::json{
            {"versionId", id},
            {"isolation", meta.isolation},
            {"isolated", voxel::InstanceIsolated(current, voxel::ResolveGameDir(current), id)},
        };
    });

    bridge_->Register("versions_set_icon", [this](const nlohmann::json& args) {
        const std::string id = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(id)) throw std::runtime_error("版本名非法");
        const std::wstring file = voxel::PickIconFile(host_.Window());
        if (file.empty()) return nlohmann::json{{"cancelled", true}};
        const std::string bytes = voxel::fs::ReadText(file);
        std::string error;
        if (!voxel::vmeta::SaveIcon(id, bytes, &error)) {
            throw std::runtime_error(error.empty() ? "图标保存失败" : error);
        }
        return nlohmann::json{{"ok", true}, {"icon", "custom"}};
    });

    bridge_->Register("versions_icon", [](const nlohmann::json& args) {
        const std::string id = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(id)) return nlohmann::json(nullptr);
        const std::string bytes = voxel::vmeta::LoadIcon(id);
        if (bytes.empty()) return nlohmann::json(nullptr);
        return nlohmann::json("data:image/png;base64," + voxel::crypto::Base64Encode(bytes));
    });

    // ---- 启动与校验 ----
    bridge_->Register("game_state",
                      [](const nlohmann::json&) { return voxel::Launcher::Instance().State(); });

    bridge_->RegisterAsync("game_launch", [this, emitGame](const nlohmann::json&, Reply reply) {
        voxel::Account account;
        if (!voxel::LoadAccount(account) || account.IsEmpty()) {
            reply.Fail("请先登录账户");
            return;
        }
        const nlohmann::json current = Snapshot();
        const std::string launchVersion = current.value("version", std::string());
        // 后端兜底：该版本正在下载/校验/安装加载器时拒绝启动，避免界面状态滞后或重复调用
        // 让游戏进程在文件尚未写入完整时启动。任务结束（含取消真正生效）后自动放行。
        if (!launchVersion.empty()) {
            bool versionBusy = false;
            {
                std::lock_guard<std::mutex> lock(downloadCancelsMutex_);
                versionBusy = downloadCancels_.count("install:" + launchVersion) != 0 ||
                              downloadCancels_.count("verify:" + launchVersion) != 0 ||
                              downloadCancels_.count("loader:" + launchVersion) != 0;
            }
            if (versionBusy) {
                reply.Fail("版本 " + launchVersion + " 正在下载或校验中，请等待完成后再启动");
                return;
            }
        }

        // 正版登录的令牌一般 24 小时后失效：临近过期就先在后台续一次，
        // 免得用户隔一天点启动才被踢回来重登。
        if (account.NeedsRefresh()) {
            std::string refreshError;
            if (voxel::auth::RefreshMicrosoftAccount(current, account, &refreshError)) {
                emitGame("game:event",
                         nlohmann::json{{"type", "log"},
                                        {"data", nlohmann::json{{"level", "INFO"},
                                                                {"message", "登录状态已自动续期"}}}});
            } else if (refreshError.find("重新登录") != std::string::npos) {
                // 凭据彻底失效，再拿旧令牌启动也只会进游戏被踢，不如直接说清楚
                reply.Fail(refreshError);
                return;
            } else {
                emitGame("game:event",
                         nlohmann::json{
                             {"type", "log"},
                             {"data", nlohmann::json{
                                          {"level", "WARN"},
                                          {"message",
                                           "自动续期失败，继续用当前登录启动：" + refreshError}}}});
            }
        }

        const std::wstring gameDir = voxel::ResolveGameDir(current);

        // 本地皮肤：统一用资源包替换游戏默认贴图，原版和装模组的版本走同一条路，
// 不额外装任何东西。代价是只在自己屏幕上生效。
        if (!launchVersion.empty()) {
            const std::wstring runtimeDir =
                voxel::RuntimeDirFor(current, gameDir, launchVersion);
            if (voxel::skin::WriteLocalSkinPack(runtimeDir, gameDir, launchVersion, account)) {
                emitGame("game:event",
                         nlohmann::json{
                             {"type", "log"},
                             {"data", nlohmann::json{
                                          {"level", "INFO"},
                                          {"message",
                                           "已用资源包替换游戏默认皮肤，本次进游戏即可看到"
                                           "（只在自己屏幕上生效）"}}}});
            }
        }

        reply.Ok(voxel::Launcher::Instance().Start(current, account, gameDir, emitGame));
    });

    bridge_->Register("game_cancel", [](const nlohmann::json&) {
        voxel::Launcher::Instance().Cancel();
        return voxel::Launcher::Instance().State();
    });

    // 关掉某个正在运行的游戏：启动中的中止流程，已跑起来的直接结束进程
    bridge_->Register("game_close", [](const nlohmann::json& args) {
        const int sessionId = args.value("sessionId", 0);
        const bool ok = sessionId > 0 && voxel::Launcher::Instance().CancelSession(sessionId);
        return nlohmann::json{{"ok", ok}, {"state", voxel::Launcher::Instance().State()}};
    });

    // 版本下载：一次装完（jar / 库 / 资源 / natives），而不是等点启动才补。
    bridge_->RegisterAsync("versions_install", [this, setDownloadCancel,
                                               clearDownloadCancel](const nlohmann::json& args,
                                                                    Reply reply) {
        const std::string versionId = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(versionId)) {
            reply.Fail("版本名非法");
            return;
        }
        const std::string taskId = "install:" + versionId;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        if (!setDownloadCancel(taskId, cancel)) {
            reply.Fail("该版本正在下载安装中，请等待完成或先在任务列表取消它");
            return;
        }
        const nlohmann::json current = Snapshot();
        const std::wstring gameDir = voxel::ResolveGameDir(current);
        std::wstring error;
        auto progress = [this, taskId](const nlohmann::json& data) {
            nlohmann::json tagged = data;
            tagged["taskId"] = taskId;
            bridge_->Emit("game:event", EmitEnvelope("progress", tagged));
        };
        const bool ok = voxel::EnsureInstance(gameDir, current, versionId, cancel.get(), progress,
                                              &error);
        clearDownloadCancel(taskId, cancel);
        if (!ok) {
            reply.Fail(cancel->load() ? "下载已取消"
                                      : (error.empty() ? "安装失败" : voxel::WideToUtf8(error)));
            return;
        }
        reply.Ok(nlohmann::json{{"ok", true}, {"id", versionId}});
    });

    bridge_->RegisterAsync("game_verify", [this, setDownloadCancel,
                                           clearDownloadCancel](const nlohmann::json& args,
                                                                Reply reply) {
        const std::string versionId = args.value("versionId", std::string());
        if (!voxel::SafeVersionId(versionId)) {
            reply.Fail("版本名非法");
            return;
        }
        const std::string taskId = "verify:" + versionId;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        if (!setDownloadCancel(taskId, cancel)) {
            reply.Fail("该版本正在校验中，请等待完成或先在任务列表取消它");
            return;
        }
        const nlohmann::json current = Snapshot();
        const std::wstring gameDir = voxel::ResolveGameDir(current);
        std::wstring error;
        auto progress = [this, taskId](const nlohmann::json& data) {
            nlohmann::json tagged = data;
            tagged["taskId"] = taskId;
            bridge_->Emit("game:event", EmitEnvelope("progress", tagged));
        };
        const nlohmann::json result =
            voxel::VerifyVersion(gameDir, current, versionId, cancel.get(), progress, &error);
        clearDownloadCancel(taskId, cancel);
        if (result.is_null()) {
            reply.Fail(cancel->load() ? "下载已取消"
                                      : (error.empty() ? "校验失败" : voxel::WideToUtf8(error)));
            return;
        }
        reply.Ok(result);
    });

    bridge_->Register("download_cancel", [this](const nlohmann::json& args) {
        const std::string taskId = args.value("taskId", std::string());
        if (taskId == "launch") {
            voxel::Launcher::Instance().Cancel();
        } else if (!taskId.empty()) {
            std::lock_guard<std::mutex> lock(downloadCancelsMutex_);
            const auto it = downloadCancels_.find(taskId);
            if (it != downloadCancels_.end()) it->second->store(true);
        }
        return nlohmann::json{{"ok", true}};
    });

    // ---- 窗口控制 ----
    bridge_->Register("window_minimize", [this](const nlohmann::json&) {
        host_.Minimize();
        return nlohmann::json::object();
    });

    bridge_->Register("window_toggle_maximize", [this](const nlohmann::json&) {
        const bool maximized = host_.ToggleMaximize();
        bridge_->Emit("window:state", nlohmann::json{{"maximized", maximized}});
        return nlohmann::json{{"maximized", maximized}};
    });

    bridge_->Register("window_close", [this](const nlohmann::json&) {
        host_.Close();
        return nlohmann::json::object();
    });

    bridge_->Register("window_drag", [this](const nlohmann::json& args) {
        host_.BeginDrag(args.value("button", 0), args.value("x", 0.0), args.value("y", 0.0));
        return nlohmann::json::object();
    });

    bridge_->Register("window_toggle_fullscreen", [this](const nlohmann::json&) {
        const bool fullscreen = host_.ToggleFullscreen();
        bridge_->Emit("window:state", nlohmann::json{{"fullscreen", fullscreen}});
        return nlohmann::json{{"fullscreen", fullscreen}};
    });
}

}  // namespace voxel::app
