#include "shell.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>

#include "app/bridge.h"

#pragma comment(lib, "shell32.lib")

namespace voxel::native {
namespace {

// ---------------------------------------------------------------- JSON 安全读取
// 后端字段经常缺失或为 null（版本条目、加载器信息尤其明显），这里统一兜底，
// 避免 nlohmann 的 type_error 直接把界面打断。

std::string JStr(const Json& j, const char* key, const std::string& fallback = std::string()) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    if (it->is_number_float()) {
        char buffer[64]{};
        sprintf_s(buffer, "%.0f", it->get<double>());
        return buffer;
    }
    return fallback;
}

bool JBool(const Json& j, const char* key, bool fallback = false) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

long long JInt(const Json& j, const char* key, long long fallback = 0) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_number_integer()) return it->get<long long>();
    if (it->is_number_float()) return static_cast<long long>(it->get<double>());
    if (it->is_string()) {
        try {
            return std::stoll(it->get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

double JNum(const Json& j, const char* key, double fallback = 0) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_number()) return it->get<double>();
    if (it->is_string()) {
        try {
            return std::stod(it->get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

Json JObj(const Json& j, const char* key) {
    if (!j.is_object()) return Json::object();
    auto it = j.find(key);
    if (it == j.end() || !it->is_object()) return Json::object();
    return *it;
}

Json JArr(const Json& j, const char* key) {
    if (!j.is_object()) return Json::array();
    auto it = j.find(key);
    if (it == j.end() || !it->is_array()) return Json::array();
    return *it;
}

std::string TrimNumber(const std::string& value) {
    // 下载量 "1,234,567" 这种展示形式
    std::string digits = value;
    std::string out;
    int group = 0;
    for (auto it = digits.rbegin(); it != digits.rend(); ++it) {
        out.push_back(*it);
        if (++group % 3 == 0 && it + 1 != digits.rend()) out.push_back(',');
    }
    std::reverse(out.begin(), out.end());
    return out;
}

std::string LoaderLabel(const std::string& loader) {
    if (loader == "fabric") return "Fabric";
    if (loader == "forge") return "Forge";
    if (loader == "neoforge") return "NeoForge";
    if (loader == "quilt") return "Quilt";
    if (loader == "liteloader") return "LiteLoader";
    return "原版";
}

std::string VersionTypeLabel(const std::string& type) {
    if (type == "snapshot") return "快照";
    if (type == "old_beta") return "旧 Beta";
    if (type == "old_alpha") return "旧 Alpha";
    return "正式版";
}

std::string NowClock() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char buffer[16]{};
    strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return buffer;
}

// 诊断输出统一走 json_util.h 的 voxel::native::DebugLog（不再是本文件里的同名转发，
// 否则匿名命名空间里的 DebugLog 会遮蔽 inline 版本造成无限递归/栈溢出）。

// Windows 宿主：窗口操作 + 系统对话框外链
class NativeHost final : public voxel::app::Host {
  public:
    explicit NativeHost(HWND hwnd) : hwnd_(hwnd) {}

    voxel::platform::WindowHandle Window() override { return hwnd_; }
    const char* Platform() const override { return "win32"; }
    const char* Arch() const override {
#if defined(_M_ARM64) || defined(__aarch64__)
        return "arm64";
#else
        return sizeof(void*) == 8 ? "x64" : "x86";
#endif
    }

    // 原生界面按 DPI 自绘，不存在网页缩放这回事
    void ApplyZoom(int) override {}
    void Minimize() override { ShowWindow(hwnd_, SW_MINIMIZE); }

    bool ToggleMaximize() override {
        ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
        return IsZoomed(hwnd_) != 0;
    }

    void Close() override { PostMessageW(hwnd_, WM_CLOSE, 0, 0); }

    void ApplyLauncherScale(int percent) override {
        percent = std::clamp(percent, 70, 150);
        constexpr double baseW = 1240.0, baseH = 800.0;
        double w = baseW * percent / 100.0;
        double h = baseH * percent / 100.0;
        RECT work{};
        const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(monitor, &mi)) work = mi.rcWork;
        else { work.left = 0; work.top = 0; work.right = GetSystemMetrics(SM_CXSCREEN); work.bottom = GetSystemMetrics(SM_CYSCREEN); }
        const double workW = std::max(1L, work.right - work.left);
        const double workH = std::max(1L, work.bottom - work.top);
        if (w > workW) { w = workW; h = w * baseH / baseW; }
        if (h > workH) { h = workH; w = h * baseW / baseH; }
        const int targetW = static_cast<int>(std::lround(w));
        const int targetH = static_cast<int>(std::lround(h));
        RECT current{};
        GetWindowRect(hwnd_, &current);
        const int cx = (current.left + current.right) / 2;
        const int cy = (current.top + current.bottom) / 2;
        int x = cx - targetW / 2;
        int y = cy - targetH / 2;
        x = std::clamp(x, static_cast<int>(work.left), std::max(static_cast<int>(work.left), static_cast<int>(work.right) - targetW));
        y = std::clamp(y, static_cast<int>(work.top), std::max(static_cast<int>(work.top), static_cast<int>(work.bottom) - targetH));
        if (fullscreen_) {
            // 全屏期间只记录普通窗口的新尺寸，退出全屏时恢复
            windowed_.left = x; windowed_.top = y; windowed_.right = x + targetW; windowed_.bottom = y + targetH;
            return;
        }
        if (IsIconic(hwnd_)) return;
        SetWindowPos(hwnd_, nullptr, x, y, targetW, targetH, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    bool ToggleFullscreen() override {        const LONG_PTR style = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        if (!fullscreen_) {
            GetWindowRect(hwnd_, &windowed_);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
            SetWindowLongPtrW(hwnd_, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_THICKFRAME));
            SetWindowPos(hwnd_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOZORDER | SWP_FRAMECHANGED);
            fullscreen_ = true;
        } else {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, style | WS_THICKFRAME);
            SetWindowPos(hwnd_, nullptr, windowed_.left, windowed_.top,
                         windowed_.right - windowed_.left, windowed_.bottom - windowed_.top,
                         SWP_NOZORDER | SWP_FRAMECHANGED);
            fullscreen_ = false;
        }
        return fullscreen_;
    }

    void BeginDrag(int, double, double) override {
        ReleaseCapture();
        SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }

    void OpenUrl(const std::wstring& url) override {
        ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void OpenDirectory(const std::wstring& path) override {
        ShellExecuteW(nullptr, L"explore", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

  private:
    HWND hwnd_ = nullptr;
    bool fullscreen_ = false;
    RECT windowed_{};
};

}  // namespace

Shell::Shell(HWND hwnd, std::shared_ptr<Bridge> bridge, LocalTransport* transport)
    : hwnd_(hwnd), bridge_(std::move(bridge)), transport_(transport) {
    api_ = std::make_unique<Api>();
    theme_ = nui::MakeTheme(true, JStr(settings_, "accentColor"));
    statusText_ = "未登录";
    gfx_.Init(hwnd_);
    cpuHistory_.reserve(48);
    gpuHistory_.reserve(48);
    InitHardwareInfo();
    selectedVersion_ = "";
}

Shell::~Shell() { Shutdown(); }

void Shell::Start() {
    api_->Init(bridge_, transport_);
    api_->SetEventHandler([this](const std::string& name, const Json& payload) {
        OnEvent(name, payload);
    });

    host_ = std::make_unique<NativeHost>(hwnd_);
    commands_ = std::make_unique<voxel::app::Commands>(bridge_, *host_);
    commands_->Register();

    AddLog("INFO", "原生界面已启动（Direct2D 渲染）");
    Bootstrap();
}

void Shell::Shutdown() {
    // 先请求取消所有后台下载/安装，再断开 API 回调；commands_/host_ 保持存活到进程退出，
    // 避免仍在内核/网络调用中的 worker 访问已释放的 Commands（进程由 main_native ExitProcess 结束）。
    if (commands_) commands_->CancelAll();
    if (api_) api_->Detach();
    if (nativeLogFile_) { fflush(nativeLogFile_); fclose(nativeLogFile_); nativeLogFile_ = nullptr; }
    gfx_.Shutdown();
}

void Shell::Invalidate() { InvalidateRect(hwnd_, nullptr, FALSE); }

void Shell::Bootstrap() {
    booting_ = true;
    bootError_.clear();
    api_->Call("app_bootstrap", Json::object(), [this](bool ok, const Json& data,
                                                       const std::string& error) {
        booting_ = false;
        if (!ok) {
            bootError_ = error;
            return;
        }
        settings_ = JObj(data, "settings");
        agreementAccepted_ = JBool(settings_, "agreementAccepted", false);
        if (hwnd_) {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            Resize(rc.right - rc.left, rc.bottom - rc.top);
        }
        account_ = data.contains("account") ? data["account"] : Json();
        gameState_ = JObj(data, "gameState");
        appInfo_ = JObj(data, "appInfo");
        booted_ = true;

        const bool dark = JStr(settings_, "themeMode", "dark") != "light";
        theme_ = nui::MakeTheme(dark, JStr(settings_, "accentColor"));
        selectedVersion_ = JStr(settings_, "version");
        statusText_ = account_.is_object() && account_.contains("name")
                          ? JStr(account_, "name")
                          : "未登录";

        RefreshVersions(false);
        RefreshModpacks();
        RefreshSkin();
        RefreshGameState();
        AddLog("INFO", "已连接命令层，配置与账户载入完成");
    });
}

// ------------------------------------------------------------------ 数据加载

void Shell::RefreshVersions(bool force) {
    // 快速连点按钮/切页时只保留一个在途版本清单请求，避免把后台 worker 占满；
    // 但 force 刷新（安装/删除完成）若撞上在途请求，必须在本轮结束后补刷，否则删除的版本会残留在 versions_。
    if (versionsLoading_) {
        if (force) versionsReloadPending_ = true;
        return;
    }
    versionsLoading_ = true;
    api_->Call("versions_list", Json{{"force", force}}, [this](bool ok, const Json& data,
                                                              const std::string& error) {
        versionsLoading_ = false;
        if (!ok) {
            versionsReloadPending_ = false;
            ShowToast("版本清单获取失败：" + error, true);
            return;
        }
        versions_.clear();
        for (const auto& item : JArr(data, "versions")) {
            VersionRow row;
            row.id = JStr(item, "id");
            row.type = JStr(item, "type", "release");
            row.releaseTime = JStr(item, "releaseTime");
            row.baseVersion = JStr(item, "baseVersion");
            row.loader = JStr(item, "loader", "vanilla");
            row.loaderVersion = JStr(item, "loaderVersion");
            row.isolation = JStr(item, "isolation");
            row.displayName = JStr(item, "displayName");
            row.icon = JStr(item, "icon");
            row.installed = JBool(item, "installed");
            row.local = JBool(item, "local");
            row.isolated = JBool(item, "isolated");
            versions_.push_back(std::move(row));
        }

        const std::string wanted = selectedVersion_.empty() ? JStr(settings_, "version")
                                                            : selectedVersion_;
        if (wanted.empty() || FindVersion(wanted) == nullptr) {
            // 当前选择已不存在（典型场景：删除了当前选中的已安装版本）：只回退到仍然安装着的版本。
            // 官方远端清单里同 id 的条目仍存在但 installed=false，不能拿它充数；一个都没装就保持未选择。
            selectedVersion_.clear();
            for (const auto& row : versions_) {
                if (row.installed) {
                    selectedVersion_ = row.id;
                    break;
                }
            }
        } else {
            selectedVersion_ = wanted;
        }
        // 回退结果同步落盘，避免设置里长期残留已删除的版本 id（否则下次刷新又把它当首选）
        if (selectedVersion_ != JStr(settings_, "version")) {
            SaveSetting("version", selectedVersion_);
        }

        // 已选中的已安装版本若已不在列表里（比如刚被删除），同步清掉，避免面板继续指向旧行
        if (!installedSelected_.empty()) {
            const VersionRow* picked = FindVersion(installedSelected_);
            if (!picked || !picked->installed) installedSelected_.clear();
        }
        RefreshLoaders();
        RefreshInstalled();
        Invalidate();
        if (versionsReloadPending_) {
            versionsReloadPending_ = false;
            RefreshVersions(true);
        }
    });
}

void Shell::RefreshLoaders() {
    const VersionRow* row = CurrentVersion();
    if (!row) {
        ++loaderRequest_;
        loaderInFlightKey_.clear();
        loaders_.clear();
        loadersKey_.clear();
        loadersLoading_ = false;
        loaderVersionPickerOpen_ = false;
        return;
    }

    std::string mcVersion = row->local && !row->baseVersion.empty() ? row->baseVersion : row->id;
    if (mcVersion.empty()) {
        ++loaderRequest_;
        loaderInFlightKey_.clear();
        loaders_.clear();
        loadersKey_.clear();
        loadersLoading_ = false;
        return;
    }
    // 切到另一个 Minecraft 版本：旧版本的加载器清单立即作废，界面先显示骨架，
    // 等本次请求返回后再填入新版本的 Fabric/Forge/NeoForge 等选项。
    if (loadersKey_ != mcVersion) {
        loaders_.clear();
        loadersKey_ = mcVersion;
        loaderVersionPickerOpen_ = false;
    }
    loadersLoading_ = true;
    // 同一个 mcVersion 的加载器清单请求还在执行时不重复发起（同时允许切换版本后并行各一个）
    if (loaderInFlightKey_ == mcVersion) return;
    loaderInFlightKey_ = mcVersion;
    const unsigned request = ++loaderRequest_;

    api_->Call(
        "loaders_list",
        Json{{"mcVersion", mcVersion}, {"versionType", row->type}},
        [this, request, mcVersion](bool ok, const Json& data, const std::string& error) {
            if (loaderInFlightKey_ == mcVersion) loaderInFlightKey_.clear();
            // 连续切版本时，只接受最后一次请求的响应；旧结果直接丢弃
            if (request != loaderRequest_) return;
            loadersLoading_ = false;
            if (!ok || !data.is_object()) {
                loaders_.clear();
                ShowToast("加载器信息获取失败：" + error, true);
                Invalidate();
                return;
            }
            std::vector<LoaderRow> nextLoaders;
            struct KeyLabel {
                const char* key;
                const char* label;
            };
            const KeyLabel keys[] = {{"vanilla", "原版"}, {"fabric", "Fabric"},
                                     {"forge", "Forge"}, {"neoforge", "NeoForge"},
                                     {"quilt", "Quilt"}, {"liteloader", "LiteLoader"}};
            for (const auto& entry : keys) {
                auto it = data.find(entry.key);
                if (it == data.end() || !it->is_object()) continue;
                LoaderRow loader;
                loader.key = entry.key;
                loader.label = entry.label;
                loader.version = JStr(*it, "version");
                loader.detail = JStr(*it, "detail");
                loader.available = JBool(*it, "available", false);
                for (const auto& verItem : JArr(*it, "versions")) {
                    const std::string ver = JStr(verItem, "version");
                    if (!ver.empty()) loader.versions.push_back(ver);
                }
                if (!loader.version.empty() && std::find(loader.versions.begin(), loader.versions.end(), loader.version) == loader.versions.end()) {
                    loader.versions.insert(loader.versions.begin(), loader.version);
                }
                nextLoaders.push_back(std::move(loader));
            }
            loaders_ = std::move(nextLoaders);
            // 保持选中项有效：换版本后若原加载器不可用，回退到第一个可用项（一般是原版）
            const LoaderRow* chosen = nullptr;
            for (const auto& item : loaders_) {
                if (item.key == selectedLoader_) { chosen = &item; break; }
            }
            if (!chosen || !chosen->available) {
                selectedLoader_ = "vanilla";
                selectedLoaderVersion_.clear();
                for (const auto& item : loaders_) {
                    if (item.available) { selectedLoader_ = item.key; break; }
                }
            } else if (!selectedLoaderVersion_.empty() &&
                       std::find(chosen->versions.begin(), chosen->versions.end(), selectedLoaderVersion_) == chosen->versions.end()) {
                selectedLoaderVersion_.clear();
            }
            Invalidate();
        });
}

const LoaderRow* Shell::SelectedLoader() const {
    for (const auto& item : loaders_) {
        if (item.key == selectedLoader_) return &item;
    }
    return nullptr;
}

void Shell::RefreshInstalled() {
    const std::string versionId = contentTarget_.empty() ? CurrentVersionId() : contentTarget_;
    if (versionId.empty()) {
        // 当前版本被删除/清空时让旧请求失效，避免它晚到后把上一个版本的内容重新灌回列表
        ++installedRequest_;
        installedInFlightKey_.clear();
        installedReloadPending_ = false;
        contentLoading_ = false;
        content_.clear();
        Invalidate();
        return;
    }
    // 同一个实例 + 内容类型已有请求在途：复用那次结果，反复点标签/版本不会叠请求；
    // 但若期间发生启停/安装等写操作，必须标记补拉，否则复用的旧响应会把刚改的状态覆盖回去。
    const std::string key = contentTab_ + "|" + versionId;
    if (installedInFlightKey_ == key) {
        installedReloadPending_ = true;
        return;
    }
    installedReloadPending_ = false;
    installedInFlightKey_ = key;
    const unsigned request = ++installedRequest_;
    contentLoading_ = true;
    api_->Call("mods_local_list",
               Json{{"payload", Json{{"projectType", contentTab_}, {"targetVersionId", versionId}}}},
               [this, key, request](bool ok, const Json& data, const std::string& error) {
        if (installedInFlightKey_ == key) installedInFlightKey_.clear();
        if (request != installedRequest_) return;  // 已有更新的请求，丢弃过期结果
        contentLoading_ = false;
        content_.clear();
        if (!ok) {
            Invalidate();
            ShowToast("读取本地内容失败：" + error, true);
            if (installedReloadPending_) {
                installedReloadPending_ = false;
                RefreshInstalled();
            }
            return;
        }
        for (const auto& item : JArr(data, "items")) {
            ContentRow row;
            row.name = JStr(item, "name");
            row.fileName = JStr(item, "name");
            row.loader = JStr(item, "loader");
            row.scope = JStr(item, "scope");
            row.disabled = JBool(item, "disabled");
            row.enabled = JBool(item, "enabled", !row.disabled);
            row.size = JInt(item, "size");
            content_.push_back(std::move(row));
        }
        // 关键：异步列表结果回来后必须立即重绘，关联的本地内容/按钮状态才不用等用户移动鼠标或 1s Tick
        Invalidate();
        if (installedReloadPending_) {
            installedReloadPending_ = false;
            RefreshInstalled();
        }
    });
}

// ------------------------------------------------------------------ 实例内容管理（独立面板）

void Shell::OpenContentManager(const std::string& versionId) {
    contentManagerOpen_ = true;
    contentManagerVersion_ = versionId;
    contentManagerTab_ = "mod";
    managedContent_.clear();
    managedContentLoading_ = true;
    ++managedContentRequest_;
    RefreshManagedContent();
}

void Shell::RefreshManagedContent() {
    if (contentManagerVersion_.empty()) return;
    const std::string versionId = contentManagerVersion_;
    const std::string tab = contentManagerTab_;
    const unsigned request = ++managedContentRequest_;
    managedContentLoading_ = true;
    api_->Call("mods_local_list",
               Json{{"payload", Json{{"projectType", tab}, {"targetVersionId", versionId}}}},
               [this, request](bool ok, const Json& data, const std::string& error) {
        if (request != managedContentRequest_) return;
        managedContentLoading_ = false;
        managedContent_.clear();
        if (!ok) {
            Invalidate();
            ShowToast("读取实例内容失败：" + error, true);
            return;
        }
        for (const auto& item : JArr(data, "items")) {
            ContentRow row;
            row.name = JStr(item, "name");
            row.fileName = JStr(item, "name");
            row.loader = JStr(item, "loader");
            row.scope = JStr(item, "scope");
            row.disabled = JBool(item, "disabled");
            row.enabled = JBool(item, "enabled", !row.disabled);
            row.size = JInt(item, "size");
            managedContent_.push_back(std::move(row));
        }
        Invalidate();
    });
}

void Shell::ToggleManagedItem(const ContentRow& row, bool enabled) {
    Json payload{{"projectType", contentManagerTab_},
                 {"targetVersionId", contentManagerVersion_},
                 {"name", row.name},
                 {"enabled", enabled}};
    api_->Call("mods_set_enabled", Json{{"payload", payload}},
               [this](bool ok, const Json&, const std::string& error) {
        if (!ok) {
            ShowToast(error, true);
            return;
        }
        RefreshManagedContent();
    });
}

void Shell::RemoveManagedItem(const ContentRow& row) {
    Json payload{{"projectType", contentManagerTab_},
                 {"targetVersionId", contentManagerVersion_},
                 {"names", Json::array({row.name})}};
    api_->Call("mods_remove", Json{{"payload", payload}},
               [this](bool ok, const Json&, const std::string& error) {
        if (!ok) {
            ShowToast("删除失败：" + error, true);
            return;
        }
        ShowToast("已删除");
        RefreshManagedContent();
    });
}

void Shell::RefreshModpacks() {
    if (modpacksLoading_) {
        // 导入/安装完成可能在上一轮 modpack_list 尚未返回时触发刷新：记下来，本轮结束后补拉
        modpacksReloadPending_ = true;
        return;
    }
    modpacksLoading_ = true;
    modpacksReloadPending_ = false;
    api_->Call("modpack_list", Json::object(), [this](bool ok, const Json& data,
                                                      const std::string&) {
        modpacksLoading_ = false;
        packs_.clear();
        if (ok && data.is_array()) {
            for (const auto& item : data) {
                PackRow row;
                row.id = JStr(item, "id");
                row.name = JStr(item, "name", row.id);
                row.gameVersion = JStr(item, "gameVersion");
                row.loader = JStr(item, "loader");
                row.source = JStr(item, "source");
                row.files = static_cast<int>(JInt(item, "files"));
                row.fromManifest = JBool(item, "fromManifest");
                packs_.push_back(std::move(row));
            }
        }
        // 列表更新/清空后立即重绘整合包卡片与首页相关计数
        Invalidate();
        if (modpacksReloadPending_) {
            modpacksReloadPending_ = false;
            RefreshModpacks();
        }
    });
}

ID2D1Bitmap* Shell::AvatarBitmap() {
    // 优先级与 WebView 版 applyAvatar 一致：上传的本地皮肤 > 在线皮肤 > 内置默认
    const std::string custom = JBool(skin_, "custom") ? JStr(skin_, "dataUrl") : std::string();
    const std::string url = !custom.empty() ? custom : onlineFace_;
    if (!url.empty()) {
        if (auto* bmp = gfx_.DataUrlImage(url)) return bmp;
    }
    return gfx_.ResourceImage(JStr(skin_, "model") == "alex" ? 107 : 106);
}

void Shell::DrawAvatarHead(nui::Rect dst) {
    // 与 WebView 版 headFromSkinUrl 一致：<=8px 的小图整张放大；标准皮肤取头 (8,8,8,8)
    // 作底层，再把头盔层 (40,8,8,8) 带 alpha 叠上去（不能只画底层，否则看不到头盔/发型）
    ID2D1Bitmap* bmp = AvatarBitmap();
    if (!bmp) return;
    const D2D1_SIZE_F size = bmp->GetSize();
    if (size.width <= 0 || size.height <= 0) return;
    if (size.width <= 8.0f && size.height <= 8.0f) {
        gfx_.Image(bmp, dst);
        return;
    }
    gfx_.ImagePart(bmp, nui::Rect{8, 8, 8, 8}, dst);
    if (size.width >= 64.0f && size.height >= 32.0f) {
        gfx_.ImagePart(bmp, nui::Rect{40, 8, 8, 8}, dst);
    }
}

void Shell::RefreshSkin() {
    const unsigned request = ++skinRequest_;
    const std::string requestedUuid = JStr(account_, "uuid");
    api_->Call("skin_get", Json::object(), [this, request](bool ok, const Json& data,
                                                           const std::string&) {
        if (request != skinRequest_) return;
        if (ok && data.is_object()) skin_ = data;
        Invalidate();
    });
    // 在线头像：Microsoft 走 Crafatar，Yggdrasil 走认证站签名纹理（skin_face 为异步命令）
    api_->Call("skin_face", Json::object(), [this, request, requestedUuid](bool ok, const Json& data,
                                                                           const std::string&) {
        if (request != skinRequest_ || requestedUuid != JStr(account_, "uuid")) return;
        onlineFace_ = ok && data.is_string() ? data.get<std::string>() : std::string();
        if (onlineFace_.rfind("data:image/", 0) != 0) onlineFace_.clear();
        Invalidate();
    });
}

void Shell::RefreshGameState() {
    api_->Call("game_state", Json::object(), [this](bool ok, const Json& data,
                                                    const std::string&) {
        if (!ok || !data.is_object()) return;
        gameState_ = data;
        sessions_.clear();
        for (const auto& item : JArr(data, "sessions")) {
            SessionRow row;
            row.sessionId = JInt(item, "sessionId");
            row.id = JStr(item, "id");
            row.name = JStr(item, "name", JStr(item, "id"));
            row.loader = JStr(item, "loader");
            row.status = JStr(item, "status");
            sessions_.push_back(std::move(row));
        }
        // game_state 异步返回后立即重绘：首页运行状态、侧栏指示与启动按钮都与 sessions_ 关联
        Invalidate();
    });
}

void Shell::SaveSettings(const Json& patch) {
    // 乐观更新：像切换壁纸模式/场景、配色色块、开关这类设置必须在本帧就反映到界面上，
    // 不能等后台线程写完配置返回后才变（那会明显慢半拍甚至卡顿）。
    // 先用 patch 更新内存中的 settings_ 并立即重绘；服务端成功返回后以最终配置为准。
    const Json previous = settings_;
    if (settings_.is_object() && patch.is_object()) {
        for (auto it = patch.begin(); it != patch.end(); ++it) settings_[it.key()] = it.value();
    }
    const unsigned revision = ++settingsSaveRevision_;
    const bool darkNow = JStr(settings_, "themeMode", "dark") != "light";
    theme_ = nui::MakeTheme(darkNow, JStr(settings_, "accentColor"));
    if ((patch.contains("uiScale") || patch.contains("fontScale")) && hwnd_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        Resize(rc.right - rc.left, rc.bottom - rc.top);
    }
    Invalidate();
    api_->Call("settings_save", Json{{"patch", patch}},
               [this, patch, previous, revision](bool ok, const Json& data, const std::string& error) {
        if (!ok) {
            // 只有最后一次保存失败才回滚，避免旧请求的失败覆盖后续已经成功的修改
            if (revision == settingsSaveRevision_) {
                settings_ = previous;
                const bool dark = JStr(settings_, "themeMode", "dark") != "light";
                theme_ = nui::MakeTheme(dark, JStr(settings_, "accentColor"));
                if ((patch.contains("uiScale") || patch.contains("fontScale")) && hwnd_) {
                    RECT rc{};
                    GetClientRect(hwnd_, &rc);
                    Resize(rc.right - rc.left, rc.bottom - rc.top);
                }
                Invalidate();
            }
            ShowToast("配置保存失败：" + error, true);
            return;
        }
        // 连续快速点击时可能旧请求后返回：只接受最后一次保存的最终配置
        if (revision != settingsSaveRevision_) return;
        if (data.is_object()) settings_ = data;
        const bool dark = JStr(settings_, "themeMode", "dark") != "light";
        theme_ = nui::MakeTheme(dark, JStr(settings_, "accentColor"));
        if ((patch.contains("uiScale") || patch.contains("fontScale")) && hwnd_) {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            Resize(rc.right - rc.left, rc.bottom - rc.top);
        }
        // 改完立刻重画，首页仪表盘、卡片里的数值都读同一份 settings_
        Invalidate();
    });
}

void Shell::SaveSetting(const std::string& key, const Json& value) {
    SaveSettings(Json{{key, value}});
}

// ------------------------------------------------------------------ 动作

bool Shell::IsVersionBusy(const std::string& id) const {
    return !id.empty() && busyVersions_.count(id) != 0;
}

void Shell::SelectVersion(const std::string& id) {
    if (IsVersionBusy(id)) {
        ShowToast("版本 " + id + " 正在下载或校验中，请等待完成后再选择", true);
        return;
    }
    selectedVersion_ = id;
    contentTarget_ = id;
    SaveSetting("version", id);
    RefreshLoaders();
    RefreshInstalled();
}

void Shell::Launch() {
    if (launchPending_) return;  // 启动准备进行中，重复点击不再重复发起
    if (!loaderInstallPendingId_.empty()) {
        ShowToast("正在安装加载器 " + loaderInstallPendingId_ + "，请稍候再试", true);
        return;
    }

    if (!booted_) return;
    if (!account_.is_object() || account_.empty()) {
        ShowToast("请先登录账户", true);
        page_ = Page::Account;
        return;
    }
    const std::string id = CurrentVersionId();
    if (id.empty()) {
        ShowToast("请先选择一个 Minecraft 版本", true);
        return;
    }
    if (IsVersionBusy(id)) {
        ShowToast("版本 " + id + " 正在下载或校验中，请等待完成后再启动", true);
        return;
    }

    dismissedTaskIds_.erase("launch");
    launchPending_ = true;
    launchProgress_ = 0.0;
    launchVersion_ = id;
    launchPhase_ = "准备启动…";
    // game_launch 只读磁盘上的配置，必须先落盘再启动
    api_->Call("settings_save", Json{{"patch", Json{{"version", id}}}},
               [this](bool ok, const Json& data, const std::string& error) {
        if (!ok) {
            launchPending_ = false;
            launchProgress_ = 0.0;
            launchPhase_.clear();
            ShowToast("配置保存失败：" + error, true);
            return;
        }
        if (data.is_object()) settings_ = data;
        api_->Call("game_launch", Json::object(), [this](bool launched, const Json& payload,
                                                         const std::string& launchError) {
            if (!launched) {
                launchPending_ = false;
                launchProgress_ = 0.0;
                launchPhase_.clear();
                ShowToast(launchError, true);
                AddLog("ERROR", "启动失败：" + launchError);
                return;
            }
            AddLog("INFO", "启动请求已受理（会话 " +
                               std::to_string(JInt(payload, "sessionId")) + "）");
            RefreshGameState();
        });
    });
}

void Shell::InstallSelected() {
    if (!loaderInstallPendingId_.empty()) {
        ShowToast("正在安装加载器 " + loaderInstallPendingId_ + "，请稍候再试", true);
        return;
    }

    const VersionRow* row = CurrentVersion();
    if (!row) return;
    const std::string id = row->id;
    if (IsVersionBusy(id)) {
        ShowToast("版本 " + id + " 正在下载或校验中，请等待完成", true);
        return;
    }
    busyVersions_.insert(id);
    dismissedTaskIds_.erase("install:" + id);
    BeginTask("install:" + id);
    ShowToast("开始下载 " + id);
    api_->Call("versions_install", Json{{"versionId", id}},
               [this, id](bool ok, const Json&, const std::string& error) {
        // 只有后台安装真正结束（成功、失败或取消已生效）才解除占用。
        busyVersions_.erase(id);
        FinishTask("install:" + id, ok, error);
        if (!ok) {
            ShowToast("安装失败：" + error, true);
            AddLog("ERROR", "安装失败：" + error);
            Invalidate();
            return;
        }
        ShowToast("安装完成");
        RefreshVersions(false);
        Invalidate();
    });
    Invalidate();
}

void Shell::VerifySelected() {
        if (!loaderInstallPendingId_.empty()) {
        ShowToast("正在安装加载器 " + loaderInstallPendingId_ + "，请稍候再试", true);
        return;
    }

    const VersionRow* row = CurrentVersion();
    if (!row) return;
    VerifyVersion(row->id);
}

void Shell::VerifyVersion(const std::string& id) {
    if (id.empty()) return;
    if (IsVersionBusy(id)) {
        ShowToast("版本 " + id + " 正在下载或校验中，请等待完成", true);
        return;
    }
    busyVersions_.insert(id);
    dismissedTaskIds_.erase("verify:" + id);
    dismissedTaskIds_.erase("install:" + id);
    BeginTask("verify:" + id, "等待校验…");
    ShowToast("开始校验 " + id);
    api_->Call("game_verify", Json{{"versionId", id}},
               [this, id](bool ok, const Json& data, const std::string& error) {
        busyVersions_.erase(id);
        FinishTask("verify:" + id, ok, error);
        Invalidate();
        if (!ok) {
            ShowToast("校验失败：" + error, true);
            return;
        }
        const bool clean = JBool(data, "ok");
        const Json summary = JObj(data, "summary");
        ShowToast(clean ? "校验通过，文件完整"
                        : ("已修复 " + std::to_string(JInt(data, "repaired")) + " 个、仍缺 " +
                           std::to_string(JInt(data, "remaining")) + " 个文件"),
                  !clean);
    });
}

void Shell::InstallLoader(const std::string& loaderKey) {
    const VersionRow* row = CurrentVersion();
    if (!row) return;

    const LoaderRow* loader = nullptr;
    for (const auto& item : loaders_) {
        if (item.key == loaderKey) {
            loader = &item;
            break;
        }
    }
    if (!loader || !loader->available) {
        ShowToast("该加载器当前不可用", true);
        return;
    }
    if (loaderKey == "vanilla") {
        InstallSelected();
        return;
    }
    if (!loaderInstallPendingId_.empty()) {
        ShowToast("正在安装 " + loaderInstallPendingId_ + "，请等待当前安装完成", true);
        return;
    }

    // 必须挂在最底层的原版版本上，避免实例套实例
    std::string gameVersion = row->local && !row->baseVersion.empty() ? row->baseVersion : row->id;
    if (IsVersionBusy(row->id) || IsVersionBusy(gameVersion)) {
        ShowToast("版本 " + (IsVersionBusy(row->id) ? row->id : gameVersion) +
                      " 正在下载或校验中，请等待完成", true);
        return;
    }
    Json payload{{"gameVersion", gameVersion},
                 {"loader", loaderKey},
                 {"loaderVersion", selectedLoaderVersion_.empty() ? loader->version : selectedLoaderVersion_},
                 {"customName", row->id + "-" + loaderKey}};

    dismissedTaskIds_.erase("loader:" + gameVersion);
    loaderInstallPendingId_ = JStr(payload, "customName");
    if (loaderInstallPendingId_.empty()) loaderInstallPendingId_ = gameVersion + "-" + loaderKey;
    busyVersions_.insert(gameVersion);
    BeginTask("loader:" + gameVersion);
    ShowToast("开始安装 " + loader->label + " 加载器");
    api_->Call("loader_install", Json{{"payload", payload}},
               [this, gameVersion](bool ok, const Json& data, const std::string& error) {
        busyVersions_.erase(gameVersion);
        FinishTask("loader:" + gameVersion, ok, error);
        loaderInstallPendingId_.clear();
        if (!ok) {
            ShowToast("加载器安装失败：" + error, true);
            AddLog("ERROR", "加载器安装失败：" + error);
            Invalidate();
            return;
        }
        const std::string id = JStr(data, "id");
        ShowToast("加载器安装完成：" + id);
        RefreshVersions(true);
        if (!id.empty()) SelectVersion(id);
        Invalidate();
    });
    Invalidate();
}

void Shell::InstallProject(const SearchRow& row, const std::string& fixedVersionId) {
    if (row.projectId.empty()) return;
    // 内容页可以把「游戏版本 / 加载器 / 安装到实例」改成别的目标，这里以页面选择为准
    const std::string target = ContentTarget();
    const std::string gameVersion = ContentGameVersion();
    std::string loader = row.projectType == "mod" ? ContentLoader()
                         : row.projectType == "shader" ? contentLoader_ : std::string();
    if (loader == "vanilla") loader.clear();
    std::string versionId = fixedVersionId;
    if (versionId.empty()) {
        // 兼容旧调用：没有指定版本时走版本选择弹窗（默认最新版等待用户确认）
        OpenModVersions(row);
        return;
    }
    searchLoading_ = true;
    Json payload{{"projectId", row.projectId},
                 {"projectType", row.projectType},
                 {"source", row.source},
                 {"versionId", versionId},
                 {"targetVersionId", target},
                 {"gameVersion", gameVersion},
                 {"loader", loader}};
    const std::string taskId = "mod:" + row.projectId;
    const std::string displayName = !row.title.empty() ? row.title : (!row.slug.empty() ? row.slug : row.projectId);
    taskDisplayNames_[taskId] = displayName;
    dismissedTaskIds_.erase(taskId);
    BeginTask(taskId);
    api_->Call("mods_install", Json{{"payload", payload}},
               [this, row](bool installed, const Json& data, const std::string& err) {
        FinishTask("mod:" + row.projectId, installed, err);
        searchLoading_ = false;
        if (!installed) {
            ShowToast("安装失败：" + err, true);
            AddLog("ERROR", "内容安装失败：" + err);
            return;
        }
        // 必需前置未装成功时明确提醒，而不是假装全部安装完成
        std::string skipped;
        for (const auto& item : JArr(data, "skippedDependencies")) {
            if (!item.is_string()) continue;
            const std::string name = item.get<std::string>();
            if (name.empty()) continue;
            if (!skipped.empty()) skipped += "、";
            skipped += name;
        }
        int installedDeps = 0;
        for (const auto& item : JArr(data, "dependencies")) {
            if (item.is_string() && !item.get<std::string>().empty()) ++installedDeps;
        }
        if (!skipped.empty()) {
            ShowToast("已安装 " + row.title + "，但前置模组未装成功：" + skipped + "，请稍后重试安装前置", true);
            AddLog("WARN", "前置模组未安装成功：" + skipped + "（主内容 " + row.title + "）");
        } else if (installedDeps > 0) {
            ShowToast("已安装 " + row.title + "，并安装了 " + std::to_string(installedDeps) + " 个前置模组");
            AddLog("INFO", "已为 " + row.title + " 安装 " + std::to_string(installedDeps) + " 个前置模组");
        } else {
            ShowToast("已安装 " + row.title);
        }
        RefreshInstalled();
        // 如果这次安装的是从前置跳转过来的项目，成功后自动回到上一个项目的版本弹窗，
        // 让用户能接着安装原来的模组；普通安装没有返回栈，不会弹出额外窗口。
        if (!modPickerBack_.empty()) {
            const SearchRow parent = modPickerBack_.back();
            modPickerBack_.pop_back();
            OpenModVersions(parent, true);
        }
    });
}


void Shell::OpenModVersions(const SearchRow& row, bool keepHistory) {
    if (row.projectId.empty()) return;
    if (!keepHistory) modPickerBack_.clear();
    modPickerRow_ = row;
    modPickerTitle_ = row.title.empty() ? row.projectId : row.title;
    modPickerOpen_ = true;
    modPickerLoadingProject_ = row.projectId;
    const unsigned request = ++modPickerRequest_;
    modVersions_.clear();
    modSelectedVersion_.clear();
    modDepsConfirm_ = false;
    const std::string gameVersion = ContentGameVersion();
    std::string loader = row.projectType == "mod" ? ContentLoader()
                         : row.projectType == "shader" ? contentLoader_ : std::string();
    if (loader == "vanilla") loader.clear();
    api_->Call("mods_versions",
               Json{{"payload", Json{{"projectId", row.projectId},
                                     {"source", row.source},
                                     {"targetVersionId", ContentTarget()},
                                     {"gameVersion", gameVersion},
                                     {"loader", loader}}}},
               [this, request](bool ok, const Json& data, const std::string& error) {
        if (request != modPickerRequest_ || !modPickerOpen_) return;
        modPickerLoadingProject_.clear();
        if (!ok) {
            modPickerOpen_ = false;
            ShowToast("获取版本列表失败：" + error, true);
            Invalidate();
            return;
        }
        for (const auto& item : JArr(data, "versions")) {
            ModVersionRow v;
            v.id = JStr(item, "id");
            v.name = JStr(item, "name");
            v.versionNumber = JStr(item, "versionNumber");
            v.gameVersions = JStr(item, "gameVersions");
            v.loaders = JStr(item, "loaders");
            v.datePublished = JStr(item, "datePublished");
            v.dependencies = JArr(item, "dependencies");
            if (!v.id.empty()) modVersions_.push_back(std::move(v));
        }
        if (!modVersions_.empty()) modSelectedVersion_ = modVersions_.front().id;
        if (modVersions_.empty()) ShowToast("该项目没有适配当前版本的文件", true);
        Invalidate();
    });
}

void Shell::ConfirmModDependencies() {
    modDepsConfirm_ = true;
    Invalidate();
}

void Shell::StartModInstall() {
    const std::string versionId = modSelectedVersion_;
    const SearchRow row = modPickerRow_;
    modPickerOpen_ = false;
    modDepsConfirm_ = false;
    Invalidate();
    if (!versionId.empty()) InstallProject(row, versionId);
}

void Shell::ToggleLocalItem(const ContentRow& row, bool enabled) {
    Json payload{{"projectType", contentTab_},
                 {"targetVersionId", contentTarget_.empty() ? CurrentVersionId() : contentTarget_},
                 {"name", row.name},
                 {"enabled", enabled}};
    api_->Call("mods_set_enabled", Json{{"payload", payload}},
               [this](bool ok, const Json&, const std::string& error) {
        if (!ok) {
            ShowToast(error, true);
            return;
        }
        RefreshInstalled();
    });
}

void Shell::RemoveLocalItem(const ContentRow& row) {
    Json payload{{"projectType", contentTab_},
                 {"targetVersionId", contentTarget_.empty() ? CurrentVersionId() : contentTarget_},
                 {"names", Json::array({row.name})}};
    api_->Call("mods_remove", Json{{"payload", payload}},
               [this](bool ok, const Json&, const std::string& error) {
        if (!ok) {
            ShowToast("删除失败：" + error, true);
            return;
        }
        ShowToast("已删除");
        RefreshInstalled();
    });
}

void Shell::ImportModpack(const std::string& path) {
    if (path.empty()) return;
    Json payload{{"path", path}};
    if (!importName_.empty()) payload["name"] = importName_;
    const std::string taskId = "modpack:" + path;
    std::string packLabel = importName_;
    if (packLabel.empty()) {
        const size_t slash = path.find_last_of("\\/");
        packLabel = slash == std::string::npos ? path : path.substr(slash + 1);
    }
    taskDisplayNames_[taskId] = packLabel;
    dismissedTaskIds_.erase(taskId);
    BeginTask(taskId);
    ShowToast("开始导入整合包");
    api_->Call("modpack_import", Json{{"payload", payload}},
               [this, path](bool ok, const Json& data, const std::string& error) {
        FinishTask("modpack:" + path, ok, error);
        if (!ok) {
            ShowToast("整合包导入失败：" + error, true);
            AddLog("ERROR", "整合包导入失败：" + error);
            return;
        }
        ShowToast("整合包已导入：" + JStr(data, "id"));
        importName_.clear();
        pendingPackPath_.clear();
        RefreshVersions(true);
        RefreshModpacks();
    });
}

void Shell::LoginOffline() {
    if (offlineName_.empty()) {
        ShowToast("请先填写用户名", true);
        return;
    }
    api_->Call("auth_offline", Json{{"username", offlineName_}},
               [this](bool ok, const Json& data, const std::string& error) {
        if (!ok) {
            ShowToast(error, true);
            return;
        }
        account_ = data;
        statusText_ = JStr(account_, "name");
        ShowToast("离线登录成功");
        RefreshSkin();
    });
}

void Shell::LoginMicrosoft(bool useEmail) {
    if (authPending_) return;
    authPending_ = true;
    deviceUrl_.clear();
    deviceCode_.clear();
    deviceUrlOpened_ = false;
    ShowToast("正在申请 Microsoft 设备码，请稍候…");
    // 邮箱可选：作为 login_hint 在官方授权页预填正版账户邮箱；浏览器登录不提交邮箱。
    // 密码与验证码永远只在微软官方页面输入，启动器不接触密码。
    api_->Call("auth_microsoft", Json{{"email", useEmail ? msEmail_ : std::string()}}, [this](bool ok, const Json& data,
                                                                    const std::string& error) {
        authPending_ = false;
        if (!ok) {
            ShowToast(error, true);
            Invalidate();
            return;
        }
        account_ = data;
        statusText_ = JStr(account_, "name");
        deviceUrl_.clear();
        deviceCode_.clear();
        ShowToast("微软账户登录成功");
        RefreshSkin();
        Invalidate();
    });
    Invalidate();
}

void Shell::LoginMicrosoftBrowser() {
    if (authPending_) return;
    authPending_ = true;
    deviceUrl_.clear();
    deviceCode_.clear();
    deviceUrlOpened_ = false;
    ShowToast("正在打开微软官方登录页…");
    api_->Call("auth_microsoft_browser", Json{{"email", msEmail_}}, [this](bool ok, const Json& data,
                                                                          const std::string& error) {
        authPending_ = false;
        if (!ok) {
            ShowToast(error, true);
            Invalidate();
            return;
        }
        account_ = data;
        statusText_ = JStr(account_, "name");
        deviceUrl_.clear();
        deviceCode_.clear();
        ShowToast("微软账户登录成功");
        RefreshSkin();
        Invalidate();
    });
    Invalidate();
}

void Shell::LoginExternal() {
    if (extUser_.empty() || extPass_.empty()) {
        ShowToast("请填写账号和密码", true);
        return;
    }
    Json payload{{"server", extServer_}, {"username", extUser_}, {"password", extPass_}};
    ShowToast("正在登录外置账户…");
    api_->Call("auth_yggdrasil", Json{{"credentials", payload}},
               [this](bool ok, const Json& data, const std::string& error) {
        if (!ok) {
            ShowToast("外置登录失败：" + error, true);
            return;
        }
        account_ = data;
        statusText_ = JStr(account_, "name");
        ShowToast("外置账户登录成功");
        RefreshSkin();
    });
}

void Shell::ShowToast(const std::string& message, bool error) {
    toast_ = message;
    toastError_ = error;
    toastAt_ = GetTickCount64();
    AddLog(error ? "ERROR" : "INFO", message);
    Invalidate();
}

// ------------------------------------------------------------------ 事件

void Shell::OnEvent(const std::string& name, const Json& payload) {
    if (name == "game:event") {
        OnGameEvent(JStr(payload, "type"), JObj(payload, "data"));
    }
}

void Shell::OnGameEvent(const std::string& type, const Json& data) {
    if (type == "state") {
        gameState_ = data;
        sessions_.clear();
        for (const auto& item : JArr(data, "sessions")) {
            SessionRow row;
            row.sessionId = JInt(item, "sessionId");
            row.id = JStr(item, "id");
            row.name = JStr(item, "name", JStr(item, "id"));
            row.loader = JStr(item, "loader");
            row.status = JStr(item, "status");
            sessions_.push_back(std::move(row));
        }
        if (sessions_.empty()) {
            launchPending_ = false;
            launchProgress_ = 0.0;
        }
        Invalidate();
    } else if (type == "progress") {
        UpdateTask(data);
    } else if (type == "phase") {
        const std::string label = JStr(data, "label");
        const std::string detail = JStr(data, "detail");
        const int step = JInt(data, "step", -1);
        const bool done = JBool(data, "done");
        launchPhase_ = detail.empty() ? label : label + " · " + detail;
        if (launchPending_) {
            if (done) {
                if (step >= 3) {
                    launchProgress_ = 1.0;
                    launchPending_ = false;
                } else if (step == 0) {
                    launchProgress_ = std::max(launchProgress_, 0.03);
                } else if (step == 1) {
                    launchProgress_ = std::max(launchProgress_, 0.06);
                } else if (step == 2) {
                    launchProgress_ = std::max(launchProgress_, 0.84);
                }
            } else if (step == 1) {
                launchProgress_ = std::max(launchProgress_, 0.06);
            } else if (step == 2) {
                launchProgress_ = std::max(launchProgress_, 0.84);
            } else if (step >= 3) {
                launchProgress_ = std::max(launchProgress_, 0.94);
            }
        }
        if (done) launchPhase_.clear();
        Invalidate();
    } else if (type == "log") {
        const std::string message = JStr(data, "message");
        AddLog(JStr(data, "level", "INFO"), message);
        // 设备码流程没有结构化返回，只能从日志文本里取验证地址与代码
        if (message.find("请在浏览器打开") != std::string::npos) {
            const size_t urlPos = message.find("http");
            if (urlPos != std::string::npos) {
                size_t end = message.find_first_of(" \t\r\n", urlPos);
                deviceUrl_ = message.substr(urlPos, end == std::string::npos ? std::string::npos
                                                                             : end - urlPos);
            }
            const size_t codePos = message.find("代码 ");
            if (codePos != std::string::npos) {
                size_t end = message.find_first_of(" \t\r\n", codePos + 9);
                deviceCode_ = message.substr(codePos + 9, end == std::string::npos
                                                              ? std::string::npos
                                                              : end - (codePos + 9));
            }
            // 设备码就绪后直接唤起系统浏览器，用户无需再手动点击“打开页面”。
            if (!deviceUrlOpened_ && !deviceUrl_.empty() && host_) {
                deviceUrlOpened_ = true;
                // 自动复制本次新生成的设备码，避免用户误输入上一次已失效的旧代码。
                if (!deviceCode_.empty() && OpenClipboard(hwnd_)) {
                    EmptyClipboard();
                    const std::wstring code = nui::Widen(deviceCode_);
                    const size_t bytes = (code.size() + 1) * sizeof(wchar_t);
                    if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                        if (void* ptr = GlobalLock(memory)) {
                            memcpy(ptr, code.c_str(), bytes);
                            GlobalUnlock(memory);
                            SetClipboardData(CF_UNICODETEXT, memory);
                        } else {
                            GlobalFree(memory);
                        }
                    }
                    CloseClipboard();
                }
                host_->OpenUrl(nui::Widen(deviceUrl_));
                if (deviceCode_.empty()) {
                    ShowToast("已打开微软官方登录页，请在浏览器完成登录");
                } else {
                    ShowToast("已复制本次设备码并打开微软官方登录页，请粘贴设备码 " + deviceCode_);
                }
            }
        }
        Invalidate();
    } else if (type == "error") {
        const std::string message = JStr(data, "message");
        launchPending_ = false;
        launchProgress_ = 0.0;
        launchPhase_.clear();
        AddLog("ERROR", message);
        ShowToast(message, true);
    } else if (type == "crash") {
        AddLog("ERROR", "游戏异常退出，代码 " + std::to_string(JInt(data, "code")));
        RefreshGameState();
        Invalidate();
    } else if (type == "closed" || type == "cancelled") {
        launchPhase_.clear();
        launchPending_ = false;
        launchProgress_ = 0.0;
        RefreshGameState();
        Invalidate();
    }
}

void Shell::BeginTask(const std::string& taskId, const std::string& detail) {
    if (taskId.empty()) return;
    auto it = std::find_if(tasks_.begin(), tasks_.end(),
                           [&](const TaskRow& row) { return row.taskId == taskId; });
    if (it == tasks_.end()) {
        TaskRow row;
        row.taskId = taskId;
        if (taskId.rfind("install:", 0) == 0) {
            row.name = "安装版本 " + taskId.substr(8);
        } else if (taskId.rfind("verify:", 0) == 0) {
            row.name = "校验版本 " + taskId.substr(7);
        } else if (taskId.rfind("loader:", 0) == 0) {
            row.name = "安装加载器 " + taskId.substr(7);
        } else if (taskId.rfind("mod:", 0) == 0) {
            auto nameIt = taskDisplayNames_.find(taskId);
            row.name = (nameIt != taskDisplayNames_.end() && !nameIt->second.empty())
                           ? "安装 " + nameIt->second
                           : std::string("安装模组内容");
        } else if (taskId.rfind("modpack:", 0) == 0) {
            auto nameIt = taskDisplayNames_.find(taskId);
            row.name = (nameIt != taskDisplayNames_.end() && !nameIt->second.empty())
                           ? "安装 " + nameIt->second
                           : std::string("导入整合包");
        } else if (taskId.rfind("launch:", 0) == 0) {
            row.name = "启动游戏";
        } else {
            row.name = taskId;
        }
        tasks_.push_back(std::move(row));
        it = tasks_.end() - 1;
    }
    // 同一任务重新发起时清掉上一次的完成/失败状态，回到等待队列。
    it->detail = detail.empty() ? std::string("等待下载…") : detail;
    it->error.clear();
    it->percent = 0;
    it->speed = 0;
    it->finished = false;
    it->failed = false;
    it->touchedAt = GetTickCount64();
    Invalidate();
}

void Shell::UpdateTask(const Json& data) {
    const std::string taskId = JStr(data, "taskId");
    if (taskId.empty()) return;
    // 启动游戏不是“下载任务”：它的文件检查/下载进度只驱动首页启动进度条，
    // 不再混进左侧下载任务列表（否则会出现「下载任务：启动游戏 / 解压文件 / 完成 / 移除」的错位显示）。
    if (taskId.rfind("launch:", 0) == 0) {
        if (launchPending_) {
            const double percent = JNum(data, "percent", 0);
            const double p = std::clamp(percent, 0.0, 99.0) / 99.0;
            launchProgress_ = std::max(launchProgress_, 0.06 + p * 0.74);
            Invalidate();
        }
        return;
    }
    // 用户已经清除/取消过的任务：忽略迟到与收尾的进度事件，避免方框又跳出来
    if (dismissedTaskIds_.count(taskId)) return;

    auto it = std::find_if(tasks_.begin(), tasks_.end(),
                           [&](const TaskRow& row) { return row.taskId == taskId; });
    if (it == tasks_.end()) {
        TaskRow row;
        row.taskId = taskId;
        if (taskId.rfind("install:", 0) == 0) {
            row.name = "安装版本 " + taskId.substr(8);
        } else if (taskId.rfind("verify:", 0) == 0) {
            row.name = "校验版本 " + taskId.substr(7);
        } else if (taskId.rfind("loader:", 0) == 0) {
            row.name = "安装加载器 " + taskId.substr(7);
        } else if (taskId.rfind("mod:", 0) == 0) {
            // 优先使用用户看到的项目标题；只有拿不到标题时才退回“安装内容”
            auto nameIt = taskDisplayNames_.find(taskId);
            row.name = (nameIt != taskDisplayNames_.end() && !nameIt->second.empty())
                           ? "安装 " + nameIt->second
                           : std::string("安装模组内容");
        } else if (taskId.rfind("modpack:", 0) == 0) {
            auto nameIt = taskDisplayNames_.find(taskId);
            row.name = (nameIt != taskDisplayNames_.end() && !nameIt->second.empty())
                           ? "安装 " + nameIt->second
                           : std::string("导入整合包");
        } else if (taskId.rfind("loading:", 0) == 0) {
            row.name = "加载器";
        } else if (taskId.rfind("launch:", 0) == 0) {
            row.name = "启动游戏";
        } else {
            row.name = taskId;
        }
        tasks_.push_back(row);
        it = tasks_.end() - 1;
    }

    const double percent = JNum(data, "percent", 0);
    it->percent = std::max(it->percent, percent);  // 进度只增不减，避免抖动
    it->speed = JNum(data, "speed", 0);
    it->touchedAt = GetTickCount64();

    const std::string stage = JStr(data, "stage");
    const std::string fileName = JStr(data, "fileName");
    std::string detail;
    if (stage == "download") {
        detail = fileName.empty() ? "下载中" : fileName;
        if (JBool(data, "waitingForSharedFile", false)) detail = "等待同一文件下载完成…";
        const long long total = JInt(data, "totalBytes");
        if (total > 0) detail += "  " + FormatBytes(JInt(data, "downloadedBytes")) + " / " +
                                 FormatBytes(total);
    } else if (stage == "extract") {
        detail = "解压文件";
    } else if (stage == "dependency") {
        detail = "依赖 " + fileName;
    } else if (stage == "prepare") {
        detail = "准备整合包";
    } else if (stage == "done") {
        detail = "完成";
    }
    if (!detail.empty()) it->detail = detail;
    if (JBool(data, "finished") || percent >= 100.0) it->finished = true;
    Invalidate();
}

void Shell::FinishTask(const std::string& taskId, bool ok, const std::string& error) {
    auto it = std::find_if(tasks_.begin(), tasks_.end(), [&](const TaskRow& row) { return row.taskId == taskId; });
    if (it == tasks_.end()) {
        if (taskId.rfind("mod:", 0) == 0) taskDisplayNames_.erase(taskId);
        return;
    }
    it->touchedAt = GetTickCount64();
    it->speed = 0;
    it->finished = true;
    it->failed = !ok;
    if (ok) {
        it->percent = 100.0;
        it->error.clear();
        it->detail = "完成";
    } else {
        it->error = error.empty() ? "失败" : error;
        it->detail = error.empty() ? "操作失败" : error;
    }
    if (taskId.rfind("mod:", 0) == 0) taskDisplayNames_.erase(taskId);
    Invalidate();
}

void Shell::AddLog(const std::string& level, const std::string& message) {
    if (message.empty()) return;
    // 完整保留原始消息，不截断、不省略；界面折行由 PageLogs 按宽度动态排版决定
    std::string line = "[" + NowClock() + "] " + level + "  " + message;
    logs_.push_back(std::move(line));
    ++logsRevision_;  // 让运行日志页的排版缓存失效（只重算新增后的内容）
    // 本次会话日志只留最近 20000 行，防止长时间运行被极端刷屏拖垮内存
    if (logs_.size() > 20000) logs_.erase(logs_.begin(), logs_.begin() + 2000);
    // 镜像到原生诊断日志文件 %TEMP%\\voxel-native.log：只打开一次并复用缓冲句柄，
    // 不再每条游戏输出都 fopen/fclose（旧实现刷日志时磁盘元数据开销很大）。
    if (!nativeLogOpened_) {
        nativeLogOpened_ = true;
        char temp[MAX_PATH]{};
        const DWORD tempLen = GetTempPathA(MAX_PATH, temp);
        if (tempLen > 0 && tempLen + 20 < MAX_PATH) {
            strcat_s(temp, "voxel-native.log");
            fopen_s(&nativeLogFile_, temp, "a");
            if (nativeLogFile_) setvbuf(nativeLogFile_, nullptr, _IOFBF, 64 * 1024);
        }
    }
    if (nativeLogFile_) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        fprintf(nativeLogFile_, "%02u:%02u:%02u.%03u [%lu] [session][%s] %s\n", now.wHour, now.wMinute,
                now.wSecond, now.wMilliseconds, static_cast<unsigned long>(GetCurrentThreadId()),
                level.c_str(), message.c_str());
        fflush(nativeLogFile_);
    }
    Invalidate();
}

// ------------------------------------------------------------------ 帮助

const VersionRow* Shell::FindVersion(const std::string& id) const {
    if (id.empty()) return nullptr;
    for (const auto& row : versions_) {
        if (row.id == id) return &row;
    }
    return nullptr;
}

const VersionRow* Shell::CurrentVersion() const {
    return FindVersion(selectedVersion_.empty() ? JStr(settings_, "version") : selectedVersion_);
}

std::string Shell::CurrentVersionId() const {
    const VersionRow* row = CurrentVersion();
    return row ? row->id : std::string();
}

std::string Shell::CurrentGameVersion() const {
    const VersionRow* row = CurrentVersion();
    if (!row) return std::string();
    return row->local && !row->baseVersion.empty() ? row->baseVersion : row->id;
}

std::string Shell::CurrentLoader() const {
    const VersionRow* row = CurrentVersion();
    if (!row) return std::string();
    return row->loader.empty() ? "vanilla" : row->loader;
}

std::string Shell::ContentGameVersion() const {
    // "*" = 不限游戏版本；目标实例选「不限」且未单独指定游戏版本时同样不限制版本。
    if (contentGameVersion_ == "*") return std::string();
    if (!contentGameVersion_.empty()) return contentGameVersion_;
    if (contentTarget_ == "*") return std::string();
    return CurrentGameVersion();
}

std::string Shell::ContentLoader() const {
    // "*" = 不限加载器；空值仍然表示跟随当前实例。
    if (contentLoader_ == "*") return std::string();
    return contentLoader_.empty() ? CurrentLoader() : contentLoader_;
}

std::string Shell::ContentTarget() const {
    // 「不限」用于浏览筛选；真正安装必须落到一个实例，此时回退到当前正在使用的实例。
    if (contentTarget_.empty() || contentTarget_ == "*") return CurrentVersionId();
    return contentTarget_;
}

std::string Shell::DisplayNameOf(const VersionRow& row) const {
    if (!row.displayName.empty()) return row.displayName;
    return row.id;
}

std::string Shell::FormatSpeed(double bytesPerSecond) const {
    if (bytesPerSecond <= 0) return std::string();
    char buffer[64]{};
    if (bytesPerSecond >= 1024.0 * 1024.0) {
        sprintf_s(buffer, "%.1f MB/s", bytesPerSecond / (1024.0 * 1024.0));
    } else if (bytesPerSecond >= 1024.0) {
        sprintf_s(buffer, "%.0f KB/s", bytesPerSecond / 1024.0);
    } else {
        sprintf_s(buffer, "%.0f B/s", bytesPerSecond);
    }
    return buffer;
}

std::string Shell::FormatBytes(long long bytes) const {
    char buffer[64]{};
    if (bytes >= 1024LL * 1024 * 1024) {
        sprintf_s(buffer, "%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= 1024LL * 1024) {
        sprintf_s(buffer, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024) {
        sprintf_s(buffer, "%.0f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        sprintf_s(buffer, "%lld B", bytes);
    }
    return buffer;
}

void Shell::EnsureBooted() {
    if (!booted_ && !booting_ && !bootError_.empty()) Bootstrap();
}

}  // namespace voxel::native
