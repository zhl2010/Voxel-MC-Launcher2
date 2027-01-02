// 界面绘制与输入：Direct2D 立即模式，一帧之内完成布局、命中与绘制。
//
// 规则：
// 1. 列表里只记录「点中了第几行」，滚动区关闭后再执行动作，避免动作把容器清空后
//    继续使用悬空引用。
// 2. 所有尺寸都是 DIP，鼠标坐标在输入层就已换算，绘制层不碰 DPI。
#include "shell.h"

#include <imm.h>
#include <windowsx.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <cstdio>
#include <set>

#include "json_util.h"

#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "advapi32.lib")

namespace voxel::native {
namespace {

constexpr float kTitleH = 46.0f;
constexpr float kSideW = 228.0f;
constexpr float kPad = 28.0f;
constexpr float kSidePad = 32.0f;
// 与 main_native.cpp 里的 kTickTimer 共用同一个定时器 ID：动画期间把间隔压到 16ms
constexpr UINT_PTR kRepaintTimer = 1;

nui::Rect RowAt(nui::Rect view, float contentTop, int index, float rowH) {
    return nui::Rect{view.x, contentTop + rowH * static_cast<float>(index), view.w - 10, rowH};
}

// 版本图标：icon 字段存的是 images/xxx 键，对应 resources.rc 里的 108..120
int IconResOf(const std::string& key) {
    if (key == "images/grass") return 108;
    if (key == "images/dirt") return 109;
    if (key == "images/cobblestone") return 110;
    if (key == "images/coal-ore") return 111;
    if (key == "images/iron-ore") return 112;
    if (key == "images/diamond-ore") return 113;
    if (key == "images/copper-ore") return 114;
    if (key == "images/iron-block") return 115;
    if (key == "images/gold-block") return 116;
    if (key == "images/lapis-block") return 117;
    if (key == "images/emerald-block") return 118;
    if (key == "images/ice") return 119;
    if (key == "images/netherite-block") return 120;
    if (key == "images/forge") return 121;
    if (key == "images/neoforge") return 122;
    if (key == "images/fabric") return 123;
    if (key == "images/quilt") return 124;
    if (key == "images/liteloader") return 125;
    return 108;  // 默认草方块
}

// 未显式选择图标时的默认：普通版本草方块，模组加载器版本用对应加载器图片
int VersionIconRes(const VersionRow& row) {
    if (!row.icon.empty()) return IconResOf(row.icon);
    if (row.loader == "fabric") return 123;
    if (row.loader == "forge") return 121;
    if (row.loader == "neoforge") return 122;
    if (row.loader == "quilt") return 124;
    if (row.loader == "liteloader") return 125;
    return 108;
}

// 内存按 GB 显示：整 GB 不带小数，否则保留一位（2.5 GB），避免 2560MB 显示成 2GB 看不出变化
std::string GbText(int mb) {
    if (mb % 1024 == 0) return std::to_string(mb / 1024);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.1f", static_cast<float>(mb) / 1024.0f);
    return buf;
}

}  // namespace

// ------------------------------------------------------------------ 输入

void Shell::Resize(int width, int height) {
    const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    const float safe = scale <= 0 ? 1.0f : scale;
    // 「显示大小」缩放逻辑坐标：窗口不变，但界面元素/图片在逻辑坐标下按 1/uiScale 换算，再经 Gfx 变换放大显示
    const int uiPercent = std::clamp(static_cast<int>(JInt(settings_, "uiScale", 100)), 70, 150);
    const float ui = static_cast<float>(uiPercent) / 100.0f;
    width_ = std::max(240, static_cast<int>(width / safe / ui));
    height_ = std::max(180, static_cast<int>(height / safe / ui));
    gfx_.Resize(static_cast<UINT>(width), static_cast<UINT>(height));
    Invalidate();
}

void Shell::Mouse(UINT message, WPARAM wparam, LPARAM lparam) {
    const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    const float safe = scale <= 0 ? 1.0f : scale;
    const int uiPercent = std::clamp(static_cast<int>(JInt(settings_, "uiScale", 100)), 70, 150);
    const float unit = safe * static_cast<float>(uiPercent) / 100.0f;
    const float x = static_cast<float>(GET_X_LPARAM(lparam)) / unit;
    const float y = static_cast<float>(GET_Y_LPARAM(lparam)) / unit;

    switch (message) {
        case WM_MOUSEMOVE:
            input_.mx = x;
            input_.my = y;
            break;
        case WM_LBUTTONDOWN:
            input_.mx = x;
            input_.my = y;
            input_.down = true;
            input_.pressed = true;
            // 标题栏空白处按住即拖动窗口；四个窗口按钮区域留给自绘按钮
            if (y < kTitleH && x < width_ - 3 * 45.0f) {
                input_.pressed = false;
                ReleaseCapture();
                SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return;
            }
            break;
        case WM_LBUTTONUP:
            input_.mx = x;
            input_.my = y;
            input_.down = false;
            input_.released = true;
            break;
        case WM_MOUSEWHEEL: {
            POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            ScreenToClient(hwnd_, &point);
            // 与 WM_MOUSEMOVE / 点击保持同一套逻辑坐标：DPI 缩放 ×「显示大小」uiScale
            input_.mx = static_cast<float>(point.x) / unit;
            input_.my = static_cast<float>(point.y) / unit;
            input_.wheel += static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam)) / 120.0f;
            break;
        }
        default:
            return;
    }
    Invalidate();
}

void Shell::Key(UINT message, WPARAM wparam, LPARAM) {
    if (message != WM_KEYDOWN) return;
    input_.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    input_.keys.push_back(static_cast<UINT>(wparam));

    if (wparam == VK_F12) {
        // 诊断模式：F12 开关调试叠层
        if (debug_) ToggleDebugOverlay();
        input_.keys.clear();
    } else if (wparam == VK_F11) {
        if (host_) host_->ToggleFullscreen();
        input_.keys.clear();
    } else if (wparam == VK_ESCAPE) {
        ui_.ClearFocus();
        input_.keys.clear();
    }
    Invalidate();
}

void Shell::Characters(const std::wstring& text) {
    if (text.empty()) return;
    if (!ui_.AnyFocus()) return;
    input_.chars += text;
    Invalidate();
}

void Shell::Ime(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_IME_STARTCOMPOSITION: {
            HIMC context = ImmGetContext(hwnd_);
            if (context) {
                COMPOSITIONFORM form{};
                form.dwStyle = CFS_POINT;
                const nui::Rect caret = gfx_.caret;
                const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
                form.ptCurrentPos.x = static_cast<LONG>(caret.x * scale);
                form.ptCurrentPos.y = static_cast<LONG>(caret.y * scale);
                ImmSetCompositionWindow(context, &form);
                ImmReleaseContext(hwnd_, context);
            }
            break;
        }
        case WM_IME_COMPOSITION: {
            if (lparam & GCS_RESULTSTR) {
                HIMC context = ImmGetContext(hwnd_);
                if (context) {
                    const LONG bytes = ImmGetCompositionStringW(context, GCS_RESULTSTR, nullptr, 0);
                    if (bytes > 0) {
                        std::wstring text(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
                        ImmGetCompositionStringW(context, GCS_RESULTSTR, text.data(), bytes);
                        Characters(text);
                    }
                    ImmReleaseContext(hwnd_, context);
                }
            }
            break;
        }
        default:
            break;
    }
}

void Shell::Tick() {
    // 最小化/隐藏期间不做任何采样或重绘；恢复时 OnWindowActivationChanged / WM_SIZE 会立即唤醒。
    if (!hwnd_ || IsIconic(hwnd_) || !IsWindowVisible(hwnd_)) return;
    const ULONGLONG now = GetTickCount64();
    // 完成的任务留 8 秒让用户看到结果，失败的不自动清
    tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(),
                                [&](const TaskRow& row) {
                                    return row.finished && !row.failed &&
                                           now - row.touchedAt > 8000;
                                }),
                 tasks_.end());

    if (toastAt_ != 0 && now - toastAt_ > 5000) {
        toast_.clear();
        toastAt_ = 0;
    }
    SampleCpuUsage();
    SampleGpuUsage();
    Invalidate();
}

// 系统总体 CPU 占用：用内核累计的 idle/kernel/user 时间做差分（与任务管理器口径接近）。
// 由 Tick 驱动，约每秒采样一次；第一次只建立基线，所以刚启动的一瞬间显示 --%。
void Shell::SampleCpuUsage() {
    const ULONGLONG now = GetTickCount64();
    if (cpuLastSample_ != 0 && now - cpuLastSample_ < 900) return;
    FILETIME ftIdle{}, ftKernel{}, ftUser{};
    if (!GetSystemTimes(&ftIdle, &ftKernel, &ftUser)) return;
    auto toU64 = [](const FILETIME& ft) {
        return (static_cast<unsigned long long>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    };
    const unsigned long long idle = toU64(ftIdle);
    const unsigned long long kernel = toU64(ftKernel);
    const unsigned long long user = toU64(ftUser);
    if (cpuLastSample_ != 0) {
        const unsigned long long dIdle = idle - cpuPrevIdle_;
        const unsigned long long dTotal = (kernel - cpuPrevKernel_) + (user - cpuPrevUser_);
        if (dTotal > 0) {
            const double busy = static_cast<double>(dTotal > dIdle ? dTotal - dIdle : 0);
            cpuPercent_ = std::clamp(busy * 100.0 / static_cast<double>(dTotal), 0.0, 100.0);
            cpuHistory_.push_back(static_cast<float>(cpuPercent_));
            if (cpuHistory_.size() > 48) cpuHistory_.erase(cpuHistory_.begin());
        }
    }
    cpuPrevIdle_ = idle;
    cpuPrevKernel_ = kernel;
    cpuPrevUser_ = user;
    cpuLastSample_ = now;
}

namespace {
std::string TrimAscii(std::string value) {
    const auto notSpace = [](unsigned char c) { return c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != 0; };
    while (!value.empty() && !notSpace(static_cast<unsigned char>(value.front()))) value.erase(value.begin());
    while (!value.empty() && !notSpace(static_cast<unsigned char>(value.back()))) value.pop_back();
    std::string out;
    bool prevSpace = false;
    for (unsigned char c : value) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!prevSpace && !out.empty()) out.push_back(' ');
            prevSpace = true;
        } else { out.push_back(static_cast<char>(c)); prevSpace = false; }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
std::string WideToUtf8Best(const wchar_t* text) {
    if (!text || !*text) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
    return out;
}
}  // namespace

void Shell::InitHardwareInfo() {
    // CPU 型号：注册表 ProcessorNameString 是最稳定且无需启动 WMI 的方式。
    wchar_t cpuBuf[256]{};
    DWORD cpuSize = sizeof(cpuBuf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, cpuBuf, &cpuSize) == ERROR_SUCCESS) {
        std::string name = TrimAscii(WideToUtf8Best(cpuBuf));
        if (!name.empty()) cpuName_ = name;
    }

    // GPU 型号：DXGI 枚举真实显示适配器（跳过 Microsoft Basic Render Driver 等软件适配器），多卡用 / 连接。
    IDXGIFactory1* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory) {
        std::string names;
        std::set<std::string> seenNames;  // DXGI 可能为同一块显卡枚举出多个输出，按型号去重
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1* adapter = nullptr;
            if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            if (!adapter) continue;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                std::string name = TrimAscii(WideToUtf8Best(desc.Description));
                if (!name.empty() && seenNames.insert(name).second) {
                    if (!names.empty()) names += " / ";
                    names += name;
                }
            }
            adapter->Release();
        }
        factory->Release();
        if (!names.empty()) gpuName_ = names;
    }
}

// GPU 总体利用率：Windows 性能计数器按进程+引擎给出使用率，这里每秒汇总所有有效引擎实例并限制在 0~100%。
// 若系统没有 GPU Engine 计数器（远程桌面/极老驱动），自动保持 --% 空状态，不影响其他功能。
void Shell::SampleGpuUsage() {
    const ULONGLONG now = GetTickCount64();
    if (gpuLastSample_ != 0 && now - gpuLastSample_ < 900) return;
    PDH_HQUERY query = static_cast<PDH_HQUERY>(gpuQuery_);
    PDH_HCOUNTER counter = static_cast<PDH_HCOUNTER>(gpuCounter_);
    if (!query) {
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS || !query) { gpuLastSample_ = now; gpuQuery_ = nullptr; return; }
        if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) != ERROR_SUCCESS || !counter) {
            PdhCloseQuery(query);
            gpuQuery_ = nullptr; gpuCounter_ = nullptr;
            gpuLastSample_ = now;
            return;
        }
        gpuQuery_ = query;
        gpuCounter_ = counter;
        PdhCollectQueryData(query);   // 第一次只建立基线
        gpuLastSample_ = now;
        return;
    }
    if (PdhCollectQueryData(query) != ERROR_SUCCESS) return;
    DWORD bufferSize = 0;
    DWORD itemCount = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufferSize, &itemCount, nullptr);
    if (status == PDH_MORE_DATA && bufferSize > 0) {
        gpuSampleBuffer_.assign(bufferSize, 0);  // 复用容量，稳定后不再每秒堆分配
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(gpuSampleBuffer_.data());
        status = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufferSize, &itemCount, items);
        if (status == ERROR_SUCCESS) {
            double total = 0.0;
            for (DWORD i = 0; i < itemCount; ++i) {
                const auto& value = items[i].FmtValue;
                if (value.CStatus != PDH_CSTATUS_VALID_DATA && value.CStatus != PDH_CSTATUS_NEW_DATA) continue;
                if (value.doubleValue > 0.0) total += value.doubleValue;
            }
            gpuPercent_ = std::clamp(total, 0.0, 100.0);
            gpuHistory_.push_back(static_cast<float>(gpuPercent_));
            if (gpuHistory_.size() > 48) gpuHistory_.erase(gpuHistory_.begin());
        }
    }
    gpuLastSample_ = now;
}

// ------------------------------------------------------------------ 主绘制

void Shell::SetDebugMode(bool enabled) {
    debug_ = enabled;
    voxel::native::DebugLog("native shell debug mode %s", enabled ? "enabled" : "disabled");
    Invalidate();
}

void Shell::ToggleDebugOverlay() {
    debugOverlay_ = !debugOverlay_;
    voxel::native::DebugLog("debug overlay %s", debugOverlay_ ? "on" : "off");
    Invalidate();
}

void Shell::Paint() {
    const ULONGLONG paintStart = GetTickCount64();
    PAINTSTRUCT ps{};
    BeginPaint(hwnd_, &ps);

    const float scale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    gfx_.SetDpi(96.0f * (scale <= 0 ? 1.0f : scale));
    int fontPercent = static_cast<int>(JInt(settings_, "fontScale", 100));
    fontPercent = std::clamp(fontPercent, 70, 150);
    gfx_.SetFontScale(static_cast<float>(fontPercent) / 100.0f);
    int uiPercent = static_cast<int>(JInt(settings_, "uiScale", 100));
    uiPercent = std::clamp(uiPercent, 70, 150);
    gfx_.SetUiScale(static_cast<float>(uiPercent) / 100.0f);
    gfx_.Begin();
    gfx_.caretVisible = false;
    // 先按液态玻璃设置刷新主题色，再绘制背景（壁纸关闭时为纯色/多段渐变+网格）
    ApplyGlassTheme();
    // 每帧只推进一次壁纸时钟：本帧的离屏模糊底图与主画面共享同一时刻，暂停时冻结
    AdvanceSceneryClock();
    glassBackdropUsed_ = false;
    glassBlurMs_ = 0;
    gfx_.DisableGlassBackdrop();
    // H-1a 真模糊：只有「前台窗口 + 模糊强度>0 + 方框可透出背景 + 未开性能模式」才计算；
    // 最小化、失焦、性能模式或模糊为 0 时一律走原来的清晰背景 + 半透明乳白玻璃，不产生额外开销。
    const bool glassForeground = GetForegroundWindow() == hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
    const bool glassPerformance = JBool(settings_, "glassPerformanceMode", false);
    const bool wantGlassBlur = glassBlurPx_ > 0 && glassTranslucent_ && !glassPerformance &&
                               glassForeground && !glassFallbackLogged_;
    if (debug_ && !glassDiagLogged_) {
        glassDiagLogged_ = true;
        voxel::native::DebugLog(
            "glass state: dark=%d blur=%dpx translucent=%d performance=%d foreground=%d fg=%p hwnd=%p "
            "raw(themeMode=%s glassBlur=%lld opacityDark=%lld wallpaperDark=%s settingsKeys=%zu)",
            theme_.dark ? 1 : 0, glassBlurPx_, glassTranslucent_ ? 1 : 0, glassPerformance ? 1 : 0,
            glassForeground ? 1 : 0, static_cast<void*>(GetForegroundWindow()), static_cast<void*>(hwnd_),
            JStr(settings_, "themeMode", "<none>").c_str(), JInt(settings_, "glassBlur", -1),
            JInt(settings_, "glassOpacityDark", -1),
            JStr(settings_, "wallpaperModeDark", "<none>").c_str(), settings_.size());
    }
    if (wantGlassBlur) {
        // 底图缓存策略：
        //  · 关闭 / 静态壁纸：同一尺寸+设置下背景不会动，模糊底图只算一次。
        //  · 动态壁纸（单页走马灯）：底图按“未滚动的基准场景”缓存一次，之后只按当前滚动像素做水平环绕采样，
        //    不再每 50ms 重绘离屏场景 + CPU 模糊 + 上传位图，拖慢动态壁纸和 CPU/GPU 折线图的周期卡顿随之消失。
        const std::string cacheKey = std::to_string(width_) + "x" + std::to_string(height_) + "|blur=" +
                                    std::to_string(glassBlurPx_) + "|" + settings_.dump();
        const ULONGLONG nowTick = GetTickCount64();
        const bool cacheMatches = glassCacheValid_ && gfx_.HasGlassBackdrop() && cacheKey == glassCacheKey_;
        if (cacheMatches) {
            glassBackdropUsed_ = true;
            glassBlurMs_ = 0;
        } else {
            const ULONGLONG blurStart = nowTick;
            bool captured = gfx_.BeginGlassCapture();
            if (captured) {
                // 这次只把“未滚动、静态的基准场景”画进低分辨率离屏位图，不显示到窗口
                DrawScenery(true);
                captured = gfx_.EndGlassCapture(glassBlurPx_);
            }
            glassBlurMs_ = static_cast<double>(GetTickCount64() - blurStart);
            if (captured) {
                glassBackdropUsed_ = true;
                glassCacheValid_ = true;
                glassCacheKey_ = cacheKey;
                glassCacheTime_ = GetTickCount64();
                if (!glassActiveLogged_) {
                    glassActiveLogged_ = true;
                    voxel::native::DebugLog("glass blur active: strength=%dpx captureScale=%.3f firstCompute=%.0fms (cached thereafter)",
                                            glassBlurPx_, gfx_.GlassCaptureScale(), glassBlurMs_);
                }
            } else {
                // 7A：离屏/WIC/位图任一环节不可用 → 自动回退到原有半透明乳白玻璃，并写一次日志
                glassCacheValid_ = false;
                glassFallbackLogged_ = true;
                voxel::native::DebugLog("glass blur unavailable (offscreen capture/blur failed); falling back to translucent glass");
            }
        }
    }
    // 主目标始终保留清晰背景：玻璃方框在 Fill 时只把方框内换成模糊底图，方框外保持清晰
    DrawScenery();
    if (glassBackdropUsed_) {
        gfx_.SetGlassBackdropShift(sceneryShiftPx_);
        gfx_.EnableGlassBackdrop(static_cast<float>(width_), static_cast<float>(height_), theme_.panel);
    }
    gfx_.Fill(nui::Rect{0, 0, static_cast<float>(width_), static_cast<float>(height_)}, nui::Color{0, 0, 0, 0});

    ui_.g = &gfx_;
    ui_.in = &input_;
    ui_.t = &theme_;

    // 首次启动协议弹层是严格模态：底层界面仍作为背景绘制，但暂时屏蔽其点击/滚轮/键盘事件，
    // 避免弹层出现时误触首页、下载或输入框；弹层自身绘制前再恢复真实输入。
    const bool agreementPending = booted_ && !agreementAccepted_;
    // 图标/加载器版本/模组前置/内容管理等弹层同样是严格模态：底层页面仍然绘制作为背景，
    // 但不能再响应滚轮、点击或键盘，否则会出现“弹层打开着，后面的版本列表还跟着上下滚动”。
    const bool overlayModalOpen = !iconPickerVersion_.empty() || loaderVersionPickerOpen_ ||
                                  modPickerOpen_ || contentManagerOpen_;
    nui::Input savedInput;
    if (agreementPending || overlayModalOpen) {
        savedInput = input_;
        input_.pressed = false;
        input_.released = false;
        input_.down = false;
        input_.wheel = 0;
        input_.keys.clear();
        input_.chars.clear();
    }

    DrawTitlebar(nui::Rect{0, 0, static_cast<float>(width_), kTitleH});
    DrawSidebar(nui::Rect{0, kTitleH, kSideW, static_cast<float>(height_) - kTitleH});

    nui::Rect content{kSideW, kTitleH, static_cast<float>(width_) - kSideW,
                      static_cast<float>(height_) - kTitleH};

    // 切页缓动：新页面在内容区内从侧方滑入并轻微淡入，背景保持不动。
    // 与旧版叠整页底色的遮罩不同，这里不会把整屏盖住再亮起，因此不会闪屏；
    // 同时标题栏、侧栏不参与位移，只有页面内容平滑落位。
    const ULONGLONG nowTick = GetTickCount64();
    if (page_ != paintedPage_) {
        auto pageRank = [](Page page) {
            switch (page) {
                case Page::Home: return 0;
                case Page::Versions:
                case Page::Content:
                case Page::Modpacks: return 1;
                case Page::Settings: return 2;
                case Page::Logs: return 3;
                case Page::Account: return 4;
            }
            return 0;
        };
        pageTransitionDir_ = pageRank(page_) >= pageRank(paintedPage_) ? 1.0f : -1.0f;
        pageTransitionStart_ = nowTick;
        paintedPage_ = page_;
    }
    constexpr double kPageTransitionMs = 230.0;
    bool pageTransitionActive = false;
    if (pageTransitionStart_ != 0) {
        const double raw = static_cast<double>(nowTick - pageTransitionStart_) / kPageTransitionMs;
        if (raw >= 1.0) {
            pageTransitionStart_ = 0;
        } else {
            const float t = static_cast<float>(std::max(0.0, raw));
            const float remaining = 1.0f - t;
            // easeOutCubic：起步快、收尾柔，避免线性动画的机械感
            const float eased = 1.0f - remaining * remaining * remaining;
            const float dx = pageTransitionDir_ * (1.0f - eased) * 26.0f;
            const float dy = (1.0f - eased) * 5.0f;
            const float opacity = 0.55f + 0.45f * eased;
            pageTransitionActive = gfx_.PushContentTransition(content, dx, dy, opacity);
            ui_.RequestFrames();
        }
    }
    switch (page_) {
        case Page::Home: debugPage_ = "home"; PageHome(content); break;
        case Page::Versions: debugPage_ = "versions"; PageVersions(content); break;
        case Page::Content:
            // 内容与整合包都收进「下载」页的三个标签里
            versionsTab_ = 2;
            debugPage_ = "content";
            PageVersions(content);
            break;
        case Page::Modpacks:
            versionsTab_ = 2;
            contentTab_ = "modpack";
            debugPage_ = "modpacks";
            PageVersions(content);
            break;
        case Page::Account: debugPage_ = "account"; PageAccount(content); break;
        case Page::Settings: debugPage_ = "settings"; PageSettings(content); break;
        case Page::Logs: debugPage_ = "logs"; PageLogs(content); break;
    }
    if (pageTransitionActive) gfx_.PopContentTransition();

    // 弹层自身需要真实输入（滚动列表、关闭按钮、滚轮）；在绘制弹层前恢复，
    // 底层页面已经按无输入状态绘制完毕，因此不会发生滚动/点击穿透。
    if (overlayModalOpen) input_ = savedInput;
    if (!iconPickerVersion_.empty()) DrawIconPicker(content);
    if (loaderVersionPickerOpen_) DrawLoaderVersionPicker(content);
    if (modPickerOpen_) DrawModPicker(content);
    if (contentManagerOpen_) DrawContentManager(content);
    // 下载/安装任务统一显示在左侧栏（DrawSidebarTasks），不再使用右下角悬浮任务面板。
    DrawToasts(content);
    if (debug_ && debugOverlay_) DrawDebugOverlay(content);
    if (!booted_) DrawBoot();
    if (agreementPending) {
        if (!overlayModalOpen) input_ = savedInput;
        DrawAgreementModal(nui::Rect{0, 0, static_cast<float>(width_), static_cast<float>(height_)});
    }

    gfx_.End();
    EndPaint(hwnd_, &ps);

    // 诊断叠层用的帧耗时；开着叠层时也保持 16ms 刷新做实时监视
    const ULONGLONG paintEnd = GetTickCount64();
    frameMs_ = static_cast<double>(paintEnd - paintStart);
    if (lastPaintAt_ != 0) frameIntervalMs_ = static_cast<double>(paintEnd - lastPaintAt_);
    lastPaintAt_ = paintEnd;
    if (debug_ && glassBackdropUsed_ && glassPerfSamples_ < 10) {
        ++glassPerfSamples_;
        voxel::native::DebugLog("glass perf sample %d: paint=%.0fms interval=%.0fms blurCompute=%.0fms",
                                glassPerfSamples_, frameMs_, frameIntervalMs_, glassBlurMs_);
    }

    // 有动画在跑就把重绘定时器压到 16ms（实际帧间隔约 30fps 左右），停下来回到 1s 省电
    const bool animating = ui_.Animating();
    ui_.EndFrame();
    // 场景动画：仅当 AdvanceSceneryClock 判定前台/未最小化/dynamic/允许动画时用 16ms 刷新；
    // 失焦、最小化、静态/关闭或系统减少动画时只保留 1s 的普通重绘，且绘制使用冻结的时钟。
    const UINT nextTimer = animating || (debug_ && debugOverlay_) ? 16 : (sceneryAnimating_ ? 16 : 1000);
    if (nextTimer != timerMs_) {
        timerMs_ = nextTimer;
        SetTimer(hwnd_, kRepaintTimer, timerMs_, nullptr);
    }

    // 输入是「一次性事件」，绘制消费完就清，避免同一次点击被两个控件各算一遍
    input_.pressed = false;
    input_.released = false;
    input_.wheel = 0;
    input_.keys.clear();
    input_.chars.clear();
}

void Shell::DrawTitlebar(nui::Rect bar) {
    gfx_.Fill(bar, theme_.chrome);
    gfx_.HLine(bar.x, bar.Right(), bar.Bottom() - 1, theme_.lineStrong);

    // 品牌标记：新的方块坐标系 logo（资源 105 = assets/icon.png），后接等宽小字的 VOXEL
    nui::Rect mark{14, (kTitleH - 26) / 2, 26, 26};
    if (auto* brand = gfx_.ResourceImage(105)) {
        gfx_.Image(brand, mark);
    } else {
        gfx_.Frame(mark, theme_.lineStrong);
        nui::DrawIcon(gfx_, nui::Icon::Cube, mark.Deflate(4.5f), theme_.text, 1.5f);
    }
    gfx_.Text(L"VOXEL", nui::Rect{46, 0, 70, kTitleH}, theme_.text, 9.0f, 0, false, false, true);

    // 面包屑：当前页 / JAVA EDITION
    const wchar_t* crumb = L"首页";
    switch (page_) {
        case Page::Versions:
        case Page::Content:
        case Page::Modpacks: crumb = L"下载"; break;
        case Page::Settings: crumb = L"设置"; break;
        case Page::Logs: crumb = L"运行日志"; break;
        case Page::Account: crumb = L"账户中心"; break;
        default: crumb = L"首页"; break;
    }
    const float nameW = gfx_.Measure(L"VOXEL", 9.0f, false, true);
    float x = 48 + nameW + 22;
    gfx_.Text(crumb, nui::Rect{x, 0, 140, kTitleH}, theme_.text, 9.5f, 0, false, false, true);
    x += gfx_.Measure(crumb, 9.5f, false, true) + 8;
    gfx_.Text(L"/", nui::Rect{x, 0, 12, kTitleH}, theme_.muted2, 9.5f, 0, false, false, true);
    x += 8;
    gfx_.Text(L"JAVA EDITION", nui::Rect{x, 0, 160, kTitleH}, theme_.muted2, 9.5f, 0, false, false,
              true);
    x += gfx_.Measure(L"JAVA EDITION", 9.5f, false, true) + 12;

    // 诊断模式：面包屑后挂一枚 DEBUG 胶囊，并提示 F12 可开关调试叠层
    if (debug_) {
        const float pillW = gfx_.Measure(L"DEBUG", 8.5f, true, true) + 14.0f;
        const float tapW = gfx_.Measure(L"F12", 8.0f, false, true);
        nui::Rect pill{x, (kTitleH - 18) / 2, pillW, 18};
        gfx_.Fill(pill, theme_.accentDeep);
        gfx_.Frame(pill, theme_.accent);
        gfx_.Text(L"DEBUG", nui::Rect{pill.x + 6, pill.y + 3, pill.w - 12, pill.h - 6},
                  theme_.accentBright, 8.0f, 0, true, false, true);
        gfx_.Text(L"F12", nui::Rect{pill.Right() + 8, 0, tapW + 4, kTitleH}, theme_.muted2, 8.0f, 0,
                  false, false, true);
    }

    // 右：登录来源（网页版是 ▪ LITTLESKIN 这样的大写小字）+ 三个窗口按钮（最小化 / 全屏 / 关闭）
    const float btnW = 45.0f;
    const float controlsX = bar.Right() - 3 * btnW;
    const bool online = account_.is_object() && account_.contains("type") &&
                        JStr(account_, "type") != "crack";
    const std::string accountType = JStr(account_, "type");
    const std::string statusLine = accountType == "yggdrasil" ? "LITTLESKIN"
                                  : accountType == "msa"     ? "MICROSOFT"
                                  : online                   ? "OFFLINE"
                                                             : "未登录";
    const float chipW = gfx_.Measure8(statusLine, 9.0f);
    gfx_.Text8(statusLine, nui::Rect{controlsX - 24 - chipW, 0, chipW + 2, kTitleH}, theme_.muted,
               9.0f, 2, false, false, true);
    ui_.Dot(controlsX - 24 - chipW - 13, bar.y + kTitleH / 2, 3.0f,
            online ? theme_.accent : theme_.muted2);

    const nui::Icon icons[3] = {nui::Icon::Minimize, nui::Icon::Expand, nui::Icon::Close};
    for (int i = 0; i < 3; ++i) {
        nui::Rect rect{controlsX + i * btnW, bar.y, btnW, kTitleH};
        const bool hover = rect.In(input_.mx, input_.my);
        const bool closeButton = i == 2;
        const std::string btnId = "win-btn-" + std::to_string(i);
        const float k = ui_.Animate("hv-" + btnId, hover ? 1.0f : 0.0f);
        const float p = ui_.Animate("ps-" + btnId, ui_.Held(btnId) && hover ? 1.0f : 0.0f, 32.0f);
        const nui::Color hoverBgColor = closeButton ? theme_.danger
                                                    : (theme_.dark ? theme_.accent : nui::Rgb(0x151714));
        if (k > 0.01f) gfx_.Fill(rect, nui::WithAlpha(hoverBgColor, k));
        gfx_.VLine(rect.x, rect.y + 1, rect.Bottom() - 1, theme_.line);
        const nui::Color hoverFg = closeButton ? nui::Rgb(0x090a0a)
                                               : (theme_.dark ? theme_.accentInk : nui::Rgb(0xf4f5f1));
        const nui::Color fg = nui::Mix(theme_.muted, hoverFg, k);
        nui::DrawIcon(gfx_, icons[i],
                      nui::Rect{rect.x + (btnW - 14) / 2, rect.y + 16 + p, 14, 14}, fg, 1.5f);
        if (ui_.ClickArea(btnId, rect)) {
            if (i == 0) {
                if (host_) host_->Minimize();
            } else if (i == 1) {
                if (host_) host_->ToggleFullscreen();
            } else {
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            }
        }
    }
}

void Shell::DrawSidebar(nui::Rect bar) {
    gfx_.Fill(bar, theme_.side);
    gfx_.VLine(bar.Right() - 1, bar.y, bar.Bottom(), theme_.lineStrong);

    const float pad = 14.0f;
    nui::Rect inner{bar.x + pad, bar.y, bar.w - pad * 2, bar.h};

    // 品牌区：应用图标 + VOXEL / LAUNCHER + 右下角 SYS / 01
    nui::Rect logo{inner.x + 8, bar.y + 23, 38, 38};
    if (auto* icon = gfx_.ResourceImage(105)) {
        gfx_.Image(icon, logo);
    } else {
        gfx_.Frame(logo, theme_.lineStrong);
        nui::DrawIcon(gfx_, nui::Icon::Cube, logo.Deflate(6), theme_.text, 1.5f);
    }
    gfx_.Text(L"VOXEL", nui::Rect{logo.Right() + 13, bar.y + 22, 140, 26}, theme_.text, 19.0f, 0,
              true);
    gfx_.Text(L"LAUNCHER", nui::Rect{logo.Right() + 14, bar.y + 47, 140, 12}, theme_.muted, 7.5f,
              0, false, false, true);
    gfx_.Text(L"SYS / 01", nui::Rect{inner.Right() - 62, bar.y + 50, 62, 12}, theme_.muted2, 7.5f,
              2, false, false, true);

    const float brandBottom = bar.y + 81;
    gfx_.HLine(inner.x + 8, inner.Right() - 8, brandBottom, theme_.line);

    // 四个主导航项（与网页版一致：首页 / 下载 / 设置 / 运行日志）
    struct Item {
        const wchar_t* label;
        nui::Icon icon;
        Page page;
        Page alsoFor;
    };
    const Item items[] = {{L"首页", nui::Icon::Home, Page::Home, Page::Home},
                          {L"下载", nui::Icon::Layers, Page::Versions, Page::Content},
                          {L"设置", nui::Icon::Sliders, Page::Settings, Page::Settings},
                          {L"运行日志", nui::Icon::Terminal, Page::Logs, Page::Logs}};
    float y = brandBottom + 17;
    for (int i = 0; i < 4; ++i) {
        nui::Rect row{inner.x, y, inner.w, 43};
        const std::string navId = "nav-" + std::to_string(i);
        const bool active = page_ == items[i].page || page_ == items[i].alsoFor;
        const bool hover = row.In(input_.mx, input_.my);
        const float hk = ui_.Animate("nav-hover-" + std::to_string(i), hover ? 1.0f : 0.0f);
        const float pk = ui_.Animate("ps-" + navId, ui_.Held(navId) && hover ? 1.0f : 0.0f, 32.0f);
        nui::Rect box{row.x, row.y - hk + 2.0f * pk, row.w, row.h};
        if (active) {
            gfx_.Fill(box, theme_.panel);
            gfx_.Fill(nui::Rect{box.x, box.y, 3, box.h}, theme_.accent);
        } else if (hk > 0.01f) {
            gfx_.Fill(box, nui::WithAlpha(theme_.panelSoft, hk));
            gfx_.Fill(nui::Rect{box.x, box.y, 3, box.h},
                      nui::WithAlpha(theme_.lineStrong, hk));
        }
        gfx_.HLine(box.x, box.Right(), box.Bottom() - 1, theme_.line);
        const nui::Color fg = active ? theme_.text : nui::Mix(theme_.muted, theme_.text, hk * 0.8f);
        nui::DrawIcon(gfx_, items[i].icon, nui::Rect{box.x + 12, box.y + 13, 17, 17},
                      active ? theme_.accent : nui::Mix(theme_.muted, theme_.accent, hk * 0.6f), 1.5f);
        gfx_.Text(items[i].label, nui::Rect{box.x + 39, box.y, box.w - 45, box.h}, fg, 11.0f, 0,
                   false, false, true);
        if (ui_.ClickArea(navId, row)) {
            if (page_ != items[i].page) {
                page_ = items[i].page;
                if (page_ == Page::Versions) RefreshVersions(false);
                if (page_ == Page::Logs) {
                }
            }
        }
        y += 43;
    }

    // 底部：状态卡 + 账户卡 + 版本脚注
    const float footH = 30.0f;
    nui::Rect foot{inner.x, bar.Bottom() - 12 - footH + 8, inner.w, footH};
    gfx_.HLine(inner.x + 4, inner.Right() - 4, foot.y + 1, theme_.line);
    gfx_.Text(L"Voxel Launcher", nui::Rect{inner.x + 4, foot.y + 9, inner.w - 8, 14}, theme_.muted2,
              7.5f, 0, false, false, true);

    const float accountH = 54.0f;
    nui::Rect account{inner.x, foot.y - 9 - accountH, inner.w, accountH};
    const bool accountHover = account.In(input_.mx, input_.my);
    const float accountK = ui_.Animate("hv-side-account", accountHover ? 1.0f : 0.0f);
    const float accountP = ui_.Animate("ps-side-account", ui_.Held("side-account") && accountHover ? 1.0f : 0.0f, 32.0f);
    account.y += -accountK + 2.0f * accountP;
    gfx_.Fill(account, nui::Mix(theme_.sideCard, nui::Mix(theme_.sideCard, theme_.panel, 0.6f), accountK));
    gfx_.Frame(account, nui::Mix(theme_.sideLine, theme_.lineStrong, accountK));
    const std::string name = account_.is_object() && account_.contains("name")
                                 ? JStr(account_, "name")
                                 : "未登录";
    const std::string type = JStr(account_, "type");
    const std::string typeLabel = name == "未登录" ? "点击登录账户"
                                  : type == "msa" ? "Microsoft 账户"
                                  : type == "yggdrasil" ? "Littleskin · Yggdrasil"
                                                        : "离线账户";
    nui::Rect avatar{account.x + 8, account.y + 11, 32, 32};
    gfx_.Fill(avatar, theme_.panel);
    DrawAvatarHead(avatar);
    gfx_.Frame(avatar, theme_.sideLine);
    gfx_.Text8(name, nui::Rect{avatar.Right() + 10, account.y + 10, account.w - 76, 18},
               theme_.text, 11.5f, 0, true);
    gfx_.Text8(typeLabel, nui::Rect{avatar.Right() + 10, account.y + 28, account.w - 76, 14},
               theme_.muted, 8.0f, 0, false, false, true);
    nui::DrawIcon(gfx_, nui::Icon::Chevron,
                  nui::Rect{account.Right() - 22, account.y + 20, 12, 12},
                  nui::Mix(theme_.muted, theme_.text, accountK), 1.5f);
    if (ui_.ClickArea("side-account", account)) page_ = Page::Account;

    // 红色标注区域：左侧栏用于查看和管理当前的下载/安装/校验任务（取代原来的底部状态卡）。
    DrawSidebarTasks(nui::Rect{inner.x, y + 14, inner.w, account.y - 12 - (y + 14)});
}

void Shell::DrawSidebarTasks(nui::Rect area) {
    if (area.h < 64.0f) return;
    gfx_.Fill(area, theme_.sideCard);
    gfx_.Frame(area, theme_.sideLine);

    // 标题栏：任务数量 + 清除按钮
    const int total = static_cast<int>(tasks_.size());
    int activeCount = 0;
    for (const auto& task : tasks_) {
        if (!task.finished) ++activeCount;
    }
    gfx_.Text8("下载任务" + (total > 0 ? " · " + std::to_string(total) : std::string()),
               nui::Rect{area.x + 11, area.y + 7, area.w - 60, 18}, theme_.text, 10.0f, 0, true);
    if (total > 0) {
        nui::Rect clearBtn{area.Right() - 44, area.y + 5, 36, 20};
        const bool clearHover = clearBtn.In(input_.mx, input_.my);
        const float clearK = ui_.Animate("hv-sidebar-tasks-clear", clearHover ? 1.0f : 0.0f);
        const float clearP = ui_.Animate("ps-sidebar-tasks-clear", ui_.Held("sidebar-tasks-clear") && clearHover ? 1.0f : 0.0f, 32.0f);
        nui::Rect clearBox{clearBtn.x, clearBtn.y - clearK + 2.0f * clearP, clearBtn.w, clearBtn.h};
        if (clearK > 0.01f) gfx_.Fill(clearBox, nui::WithAlpha(theme_.hover, clearK));
        gfx_.Text8("清除", clearBox, nui::Mix(theme_.muted, theme_.text, clearK), 8.5f, 1);
        if (ui_.ClickArea("sidebar-tasks-clear", clearBtn)) {
            std::vector<std::string> cancelIds;
            for (const auto& task : tasks_) {
                if (!task.finished) {
                    std::string id = task.taskId;
                    if (id.rfind("launch:", 0) == 0) id = "launch";
                    cancelIds.push_back(id);
                }
            }
            for (const auto& task : tasks_) dismissedTaskIds_.insert(task.taskId);
            tasks_.clear();
            Invalidate();
            for (const auto& id : cancelIds) {
                api_->Call("download_cancel", Json{{"taskId", id}}, [this](bool, const Json&, const std::string&) {
                    ShowToast("已请求取消");
                });
            }
            return;
        }
    }
    gfx_.HLine(area.x + 1, area.Right() - 1, area.y + 31, theme_.sideLine);

    nui::Rect view{area.x + 1, area.y + 33, area.w - 2, area.h - 34};
    if (tasks_.empty()) {
        // 空态：居中显示两行白话提示
        gfx_.FillCircle(view.x + view.w * 0.5f, view.y + view.h * 0.5f - 22, 13.0f, theme_.panelSoft);
        nui::DrawIcon(gfx_, nui::Icon::Download, nui::Rect{view.x + view.w * 0.5f - 8, view.y + view.h * 0.5f - 30, 16, 16},
                      theme_.muted2, 1.4f);
        gfx_.Text8("暂无下载任务", nui::Rect{view.x, view.y + view.h * 0.5f - 2, view.w, 16}, theme_.muted, 9.5f, 1, false, false, true);
        gfx_.Text8("下载与安装进度会显示在这里", nui::Rect{view.x + 6, view.y + view.h * 0.5f + 17, view.w - 12, 13}, theme_.muted2, 7.8f, 1);
        return;
    }

    const float rowH = 64.0f;
    const float contentH = rowH * static_cast<float>(total) + 4.0f;
    const float startY = ui_.BeginScroll("sidebar-tasks-scroll", view, contentH);
    int actionIndex = -1;   // 取消进行中的任务
    int dismissIndex = -1;  // 移除已结束（失败/取消）的任务
    int order = 0;
    for (size_t rev = tasks_.size(); rev-- > 0;) {
        TaskRow& task = tasks_[rev];
        nui::Rect row{view.x + 6, startY + 2 + rowH * static_cast<float>(order), view.w - 15, rowH - 5};
        ++order;
        gfx_.Fill(row, theme_.panelSoft);
        gfx_.Frame(row, task.failed ? theme_.danger : theme_.sideLine);
        const float rightPad = row.Right() - 5;
        gfx_.Text8(task.name, nui::Rect{row.x + 7, row.y + 5, row.w - 68, 17}, theme_.text, 9.5f, 0, true);
        gfx_.Text8(task.detail.empty() ? "处理中…" : task.detail,
                   nui::Rect{row.x + 7, row.y + 23, row.w - 14, 14}, task.failed ? theme_.danger : theme_.muted, 8.0f);
        const std::string speed = task.finished ? std::string() : FormatSpeed(task.speed);
        gfx_.Text8(speed, nui::Rect{row.x + 7, row.y + 38, row.w - 70, 12}, theme_.muted2, 7.5f);
        const bool waiting = !task.finished && task.percent <= 0.0 &&
                             task.detail.rfind("等待", 0) == 0;
        const std::string status = task.failed ? (task.error.find("取消") != std::string::npos ? std::string("已取消") : std::string("失败"))
                                               : (task.finished ? std::string("完成")
                                                                : (waiting ? std::string("等待中")
                                                                           : PercentText(task.percent)));
        gfx_.Text8(status, nui::Rect{rightPad - 58, row.y + 37, 56, 13}, task.failed ? theme_.danger : theme_.textSoft, 8.0f, 2, false, false, true);
        nui::Rect bar{row.x + 7, row.Bottom() - 7, row.w - 14, 3};
        gfx_.Fill(bar, theme_.line);
        const float pct = task.finished && !task.failed ? 1.0f : static_cast<float>(std::clamp(task.percent, 0.0, 100.0) / 100.0);
        if (pct > 0.0f) {
            gfx_.Fill(nui::Rect{bar.x, bar.y, bar.w * pct, bar.h}, task.failed ? theme_.danger : (task.finished ? theme_.textSoft : theme_.accent));
        }
        nui::Rect action{row.Right() - 54, row.y + 5, 47, 20};
        if (ui_.GhostButton("sidebar-task-action-" + task.taskId, action, task.finished ? "移除" : "取消", false, nui::Icon::None, 8.5f)) {
            if (task.finished) dismissIndex = static_cast<int>(rev);
            else actionIndex = static_cast<int>(rev);
        }
    }
    ui_.EndScroll();

    if (dismissIndex >= 0 && dismissIndex < static_cast<int>(tasks_.size())) {
        dismissedTaskIds_.insert(tasks_[static_cast<size_t>(dismissIndex)].taskId);
        tasks_.erase(tasks_.begin() + dismissIndex);
        Invalidate();
    }
    if (actionIndex >= 0 && actionIndex < static_cast<int>(tasks_.size())) {
        TaskRow& task = tasks_[static_cast<size_t>(actionIndex)];
        std::string taskId = task.taskId;
        if (taskId.rfind("launch:", 0) == 0) taskId = "launch";
        // 先在本界面标记为已取消，后台取消请求异步发出；失败/取消的任务保留到用户点「移除」或「清除」。
        task.finished = true;
        task.failed = true;
        task.error = "已取消";
        task.detail = "已取消";
        task.speed = 0;
        task.touchedAt = GetTickCount64();
        api_->Call("download_cancel", Json{{"taskId", taskId}}, [this](bool, const Json&, const std::string&) {
            ShowToast("已请求取消");
        });
        Invalidate();
    }
}

// ------------------------------------------------------------------ 首页

void Shell::PageHome(nui::Rect area) {
    area = area.Pad(kSidePad, kPad, kSidePad, 34);

    const VersionRow* row = CurrentVersion();
    const std::string title = row ? DisplayNameOf(*row) : "尚未选择版本";
    std::string loaderLabel = row ? LoaderLabel(row->loader) : "原版";
    if (row && row->loader != "vanilla" && !row->loaderVersion.empty()) {
        loaderLabel += " " + row->loaderVersion;
    }
    // 多开规则：不同实例可以同时运行；同一个实例在运行/启动/取消中时按钮只管理这一个会话。
    const std::string currentId = CurrentVersionId();
    const SessionRow* currentSession = nullptr;
    int runningCount = 0;
    int startingCount = 0;
    for (const auto& session : sessions_) {
        if (session.status == "idle") continue;
        if (session.status == "running") ++runningCount;
        else ++startingCount;
        if (!currentSession && !currentId.empty() && session.id == currentId) {
            currentSession = &session;
        }
    }
    const bool currentRunning = currentSession && currentSession->status == "running";
    const bool currentCancelling = currentSession && currentSession->status == "cancelling";
    const bool currentPending = (launchPending_ && launchVersion_ == currentId) ||
                                (currentSession && (currentSession->status == "launching" ||
                                                    currentSession->status == "cancelling"));
    const bool online = account_.is_object() && account_.contains("type") &&
                        JStr(account_, "type") != "crack";
    // 内存与 Java 信息仍供下方「运行环境」卡使用（启动面板里的三行展示已移除）。
    const int maxMemMb = static_cast<int>(JInt(settings_, "maxMemory", 2048));
    const bool javaAuto = JStr(settings_, "javaMode") == "auto";
    const std::string javaVersion = JStr(appInfo_, "javaVersion");

    // ---- 启动面板 -------------------------------------------------------
    // 启动面板只保留账户与启动按钮；Java/内存/目录已移除，卡片随之收紧，下方两张卡获得更多空间。
    const float cardH = std::min(area.h - 246.0f, 230.0f);
    nui::Rect card{area.x, area.y, area.w, cardH};
    ui_.Card(card);

    nui::Rect topline = card.CutTop(36);
    gfx_.HLine(topline.x, topline.Right(), topline.Bottom() - 1, theme_.line);
    gfx_.Text8("启动面板", nui::Rect{topline.x + 20, topline.y, 200, topline.h}, theme_.textSoft,
               10.5f);
    const std::string stateLabel =
        runningCount > 0 ? (runningCount > 1 ? "运行中 ×" + std::to_string(runningCount) : "运行中")
                         : ((startingCount > 0 || launchPending_) ? "启动中" : "待命");
    const float stateW = gfx_.Measure8(stateLabel, 9.0f, false, true);
    ui_.Dot(topline.Right() - 20 - stateW - 11, topline.y + topline.h / 2, 3.0f,
            (runningCount > 0 || startingCount > 0 || launchPending_) ? theme_.accent : theme_.muted2);
    gfx_.Text8(stateLabel, nui::Rect{topline.Right() - 20 - stateW - 1, topline.y, stateW + 1,
                                     topline.h},
               theme_.muted2, 9.0f, 2, false, false, true);

    nui::Rect body = card.Deflate(1).Pad(20, 16, 20, 18);
    const float sideW = 230.0f;
    nui::Rect main{body.x, body.y, body.w - sideW - 24, body.h};
    nui::Rect side{body.Right() - sideW, body.y, sideW, body.h};

    // 当前账户卡
    nui::Rect accountRow{main.x, main.y, main.w, 58};
    const bool accountHover = accountRow.In(input_.mx, input_.my);
    const float accountK = ui_.Animate("hv-home-account", accountHover ? 1.0f : 0.0f);
    const float accountP = ui_.Animate("ps-home-account", ui_.Held("home-account") && accountHover ? 1.0f : 0.0f, 32.0f);
    accountRow.y += -accountK + 2.0f * accountP;
    gfx_.Fill(accountRow, nui::Mix(theme_.sideCard, nui::Mix(theme_.panel, theme_.sideCard, 0.5f), accountK));
    gfx_.Frame(accountRow, nui::Mix(theme_.line, theme_.lineStrong, accountK));
    nui::Rect avatar{accountRow.x + 16, accountRow.y + 11, 36, 36};
    gfx_.Fill(avatar, theme_.panel);
    DrawAvatarHead(avatar);
    gfx_.Frame(avatar, theme_.sideLine);
    const std::string accName = account_.is_object() && account_.contains("name")
                                    ? JStr(account_, "name")
                                    : "未登录";
    gfx_.Text8("当前账户", nui::Rect{avatar.Right() + 14, accountRow.y + 8, 200, 12},
               theme_.muted, 8.5f, 0, false, false, true);
    gfx_.Text8(accName, nui::Rect{avatar.Right() + 14, accountRow.y + 21, 260, 20}, theme_.text,
               12.5f, 0, true);
    gfx_.Text8(JStr(account_, "type") == "yggdrasil" ? "Littleskin · Yggdrasil"
               : JStr(account_, "type") == "msa"      ? "Microsoft 账户"
                                                      : "点击选择登录方式",
               nui::Rect{avatar.Right() + 14, accountRow.y + 41, 300, 12}, theme_.muted2, 8.0f,
               0, false, false, true);
    nui::Rect editBox{accountRow.Right() - 44, accountRow.y + 15, 28, 28};
    gfx_.Frame(editBox, nui::Mix(theme_.line, theme_.lineStrong, accountK));
    nui::DrawIcon(gfx_, nui::Icon::Chevron, editBox.Deflate(8), nui::Mix(theme_.muted, theme_.text, accountK), 1.5f);
    if (ui_.ClickArea("home-account", accountRow)) page_ = Page::Account;
    (void)online;

    // 版本下载/校验期间不可启动；若该实例已在运行则仍优先让按钮用于关闭会话。
    const bool launchBlockedByBusy = IsVersionBusy(currentId) && !currentRunning && !currentPending;
    // 启动按钮：网页版用强调色实心块 + 反色文字，悬停时反相
    nui::Rect launchBtn{main.x, main.Bottom() - 96, main.w, 66};
    const bool launchHover = !launchBlockedByBusy && launchBtn.In(input_.mx, input_.my);
    const float lk = ui_.Animate("home-launch", launchHover ? 1.0f : 0.0f, 16.0f);
    const nui::Color launchBg =
        launchBlockedByBusy ? nui::Mix(theme_.panelSoft, theme_.muted2, 0.45f)
                            : nui::Mix(theme_.accent, theme_.dark ? nui::Rgb(0xffffff)
                                                                  : nui::Rgb(0x151714), lk);
    const nui::Color launchFg =
        launchBlockedByBusy ? theme_.muted
                            : nui::Mix(theme_.accentInk, theme_.dark ? theme_.accentInk
                                                                     : nui::Rgb(0xf4f5f1), lk);
    const nui::Color launchSoft{launchFg.r, launchFg.g, launchFg.b, 0.62f};
    const float lp = ui_.Animate("ps-home-launch", ui_.Held("home-launch") && launchHover ? 1.0f : 0.0f, 32.0f);
    nui::Rect launchBox = launchBtn;
    launchBox.y += -lk + 2.0f * lp;
    gfx_.Fill(launchBox, launchBg);
    gfx_.Frame(launchBox, launchBg);
    nui::Rect playBox{launchBox.x + 14, launchBox.y + 14, 38, 38};
    gfx_.Frame(playBox, nui::Color{launchFg.r, launchFg.g, launchFg.b, 0.55f});
    const bool activeForCurrent = currentRunning || currentPending;
    nui::DrawIcon(gfx_, activeForCurrent ? nui::Icon::Close : nui::Icon::Play,
                  playBox.Deflate(11), launchFg, 1.6f);
    gfx_.Text8(currentCancelling ? "正在取消…"
               : currentRunning ? "关闭游戏"
               : currentPending ? "取消启动"
               : launchBlockedByBusy ? "正在下载或校验…"
                                     : "开始游戏",
               nui::Rect{playBox.Right() + 14, launchBox.y + 12, 260, 26}, launchFg, 15.0f, 0, true);
    gfx_.Text8(title + " · " + loaderLabel,
               nui::Rect{playBox.Right() + 14, launchBox.y + 38, 320, 16}, launchSoft, 9.0f, 0,
               false, false, true);
    nui::Rect keyBox{launchBox.Right() - 44, launchBox.y + 20, 26, 26};
    gfx_.Frame(keyBox, nui::Color{launchFg.r, launchFg.g, launchFg.b, 0.28f});
    gfx_.Text(L"↵", keyBox, launchSoft, 11.0f, 1);
    if (!launchBlockedByBusy && ui_.ClickArea("home-launch", launchBtn)) {
        if (activeForCurrent) {
            if (currentSession && currentSession->sessionId > 0) {
                const long long sid = currentSession->sessionId;
                api_->Call("game_close", Json{{"sessionId", sid}},
                           [this](bool, const Json&, const std::string&) {
                    RefreshGameState();
                });
            } else {
                api_->Call("game_cancel", Json::object(), [this](bool, const Json&, const std::string&) {
                    RefreshGameState();
                });
            }
        } else {
            Launch();
        }
    }
    if (currentPending) {
        // 启动进度条：把文件检查/下载进度与阶段事件合并为 0..100%，文本与百分比并行显示。
        const float target = static_cast<float>(std::clamp(launchProgress_, 0.0, 1.0));
        const float shown = std::clamp(ui_.Animate("home-launch-progress", target, 14.0f), 0.0f, 1.0f);
        const nui::Rect phaseRect{main.x, launchBox.Bottom() + 1, main.w - 46, 14};
        if (!launchPhase_.empty() && launchVersion_ == currentId) {
            gfx_.Text8(launchPhase_, phaseRect, theme_.muted, 8.5f, 0, false, true);
        }
        gfx_.Text8(std::to_string(static_cast<int>(shown * 100.0f + 0.5f)) + "%",
                   nui::Rect{main.x + main.w - 44, launchBox.Bottom() + 1, 44, 14}, theme_.textSoft,
                   8.5f, 2, false, false, true);
        const nui::Rect track{main.x, launchBox.Bottom() + 19, main.w, 4};
        gfx_.Fill(track, theme_.line);
        if (shown > 0.0f) {
            gfx_.Fill(nui::Rect{track.x, track.y, std::max(2.0f, track.w * shown), track.h},
                      launchPending_ ? theme_.accent : theme_.textSoft);
        }
    }

    // 右列：当前版本 + 切换版本
    gfx_.Text8("当前版本", nui::Rect{side.x, side.y, side.w, 14}, theme_.muted, 8.5f, 0, false,
               false, true);
    const std::string versionLabel = row ? DisplayNameOf(*row) : "—";
    gfx_.Text8(versionLabel, nui::Rect{side.x, side.y + 18, side.w - 70, 34}, theme_.text, 24.0f,
               0, true);
    const float vw = std::min(gfx_.Measure8(versionLabel, 24.0f, true), side.w - 70);
    const float pillW = std::max(46.0f, gfx_.Measure8(loaderLabel, 8.5f, false) + 18.0f);
    nui::Rect pill{side.x + vw + 10, side.y + 26, pillW, 18};
    gfx_.Frame(pill, theme_.lineStrong);
    gfx_.Text8(loaderLabel, pill, theme_.textSoft, 8.5f, 1, false, false, true);

    nui::Rect switchBtn{side.x, side.y + 70, side.w, 36};
    if (ui_.GhostButton("home-switch", switchBtn, "切换版本", false, nui::Icon::None)) {
        page_ = Page::Versions;
        RefreshVersions(false);
    }
    nui::DrawIcon(gfx_, nui::Icon::Chevron,
                  nui::Rect{switchBtn.Right() - 22, switchBtn.y + 12, 12, 12}, theme_.muted, 1.5f);

    // ---- 底部两张卡 -----------------------------------------------------
    nui::Rect bottom{area.x, card.Bottom() + 14, area.w, area.Bottom() - card.Bottom() - 14};
    if (bottom.h > 60) {
        const float gap = 14.0f;
        nui::Rect left{bottom.x, bottom.y, (bottom.w - gap) * 0.5f, bottom.h};
        nui::Rect right{bottom.x + left.w + gap, bottom.y, (bottom.w - gap) * 0.5f, bottom.h};

        ui_.Card(left);
        nui::Rect lh{left.x + 18, left.y + 14, left.w - 36, 34};
        nui::Rect iconBox{lh.x, lh.y, 32, 32};
        gfx_.Frame(iconBox, theme_.lineStrong);
        nui::DrawIcon(gfx_, nui::Icon::Cube, iconBox.Deflate(8), theme_.textSoft, 1.5f);
        gfx_.Text(L"运行环境", nui::Rect{iconBox.Right() + 12, lh.y, 200, 18}, theme_.text, 13.0f, 0,
                  true);
        gfx_.Text8("由启动器自动准备", nui::Rect{iconBox.Right() + 12, lh.y + 19, 220, 13},
                   theme_.muted2, 8.0f, 0, false, false, true);
        nui::Rect ready{left.Right() - 76, lh.y + 4, 58, 24};
        gfx_.Frame(ready, theme_.lineStrong);
        ui_.Dot(ready.x + 9, ready.y + 12, 3.0f, theme_.accent);
        gfx_.Text8("就绪", nui::Rect{ready.x + 16, ready.y, ready.w - 16, ready.h}, theme_.muted,
                   9.0f, 0, false, false, true);

        // 内存饼图：已使用（系统已用 + 本次分配）与空闲，逆时针从 12 点铺开
        MEMORYSTATUSEX sysMem{};
        sysMem.dwLength = sizeof(sysMem);
        GlobalMemoryStatusEx(&sysMem);
        int sysTotalMb = static_cast<int>(sysMem.ullTotalPhys / (1024ull * 1024ull));
        const int sysFreeMb = static_cast<int>(sysMem.ullAvailPhys / (1024ull * 1024ull));
        if (sysTotalMb <= 0) {
            sysTotalMb = std::max(2048, static_cast<int>(JInt(appInfo_, "totalMemoryMB", 16384)));
        }
        const float kTwoPi = 6.2831853f;
        const float kHalfPi = 1.5707963f;

        nui::Rect pie{left.x + 18, lh.Bottom() + 12, 88, 88};
        const float pcx = pie.x + pie.w * 0.5f;
        const float pcy = pie.y + pie.h * 0.5f;
        const float pr = pie.w * 0.5f - 1.0f;
        const float colX = pie.Right() + 18;
        const float colW = left.Right() - 18 - colX;

        // 先处理滑杆：拖动当帧就拿到新值，同一帧的饼图跟着转
        nui::Rect memSlider{colX, pie.y + 44, std::min(230.0f, std::max(120.0f, colW - 70)), 16};
        const int memMax = std::max(2048, (std::min(32768, sysTotalMb) / 512) * 512);
        int memShown = std::clamp(pendingNumKey_ == "maxMemory" ? pendingNumValue_ : maxMemMb, 1024,
                                  memMax);
        int memNext = memShown;
        if (ui_.Slider("home-mem", memSlider, memNext, 1024, memMax, 128, true)) {
            pendingNumKey_ = "maxMemory";
            pendingNumValue_ = memNext;
            memShown = memNext;
        }
        if (ui_.MiniButton("home-mem-dn", nui::Rect{memSlider.Right() + 12, memSlider.y - 8, 28, 28},
                           "-", false, 1.0f, 13.0f)) {
            const int value = std::max(1024, memShown - 128);
            appliedNum_["maxMemory"] = value;
            SaveSetting("maxMemory", value);
        }
        if (ui_.MiniButton("home-mem-up", nui::Rect{memSlider.Right() + 46, memSlider.y - 8, 28, 28},
                           "+", false, 1.0f, 13.0f)) {
            const int value = std::min(memMax, memShown + 128);
            appliedNum_["maxMemory"] = value;
            SaveSetting("maxMemory", value);
        }
        // 拖完松手才写盘
        if (!pendingNumKey_.empty() && !input_.down) {
            appliedNum_[pendingNumKey_] = pendingNumValue_;
            SaveSetting(pendingNumKey_, pendingNumValue_);
            pendingNumKey_.clear();
        }

        // 三段饼图：系统已用 / 游戏分配 / 空闲，各自一种颜色，逆时针从 12 点铺开
        const int sysUsedMb = std::max(0, sysTotalMb - sysFreeMb);
        const int allocMb = std::min(memShown, std::max(0, sysTotalMb - sysUsedMb));
        const int baseUsedMb = std::clamp(sysUsedMb, 0, std::max(0, sysTotalMb - allocMb));
        const int freeMb = std::max(0, sysTotalMb - baseUsedMb - allocMb);
        const float totalF = static_cast<float>(std::max(1, sysTotalMb));
        const float baseRatio = static_cast<float>(baseUsedMb) / totalF;
        const float allocRatio = static_cast<float>(allocMb) / totalF;
        const nui::Color allocColor = theme_.dark ? nui::Rgb(0x8e9a8a) : nui::Rgb(0x9aa396);

        gfx_.FillCircle(pcx, pcy, pr, theme_.panelSoft);
        auto arc = [&](float startRatio, float spanRatio, nui::Color color) {
            if (spanRatio <= 0.0005f) return;
            const float span = kTwoPi * spanRatio;
            const int count = std::max(2, static_cast<int>(span * 18.0f));
            for (int s = 0; s < count; ++s) {
                const float a0 =
                    -kHalfPi - kTwoPi * startRatio - span * static_cast<float>(s) / count;
                const float a1 =
                    -kHalfPi - kTwoPi * startRatio - span * static_cast<float>(s + 1) / count;
                const std::vector<D2D1_POINT_2F> fan{
                    {pcx, pcy},
                    {pcx + std::cos(a0) * pr, pcy + std::sin(a0) * pr},
                    {pcx + std::cos(a1 - 0.02f) * pr, pcy + std::sin(a1 - 0.02f) * pr}};
                gfx_.FillPoly(fan, color);
            }
        };
        arc(0.0f, baseRatio, theme_.accent);
        arc(baseRatio, allocRatio, allocColor);
        gfx_.StrokeCircle(pcx, pcy, pr, theme_.lineStrong);

        gfx_.Text8("游戏内存", nui::Rect{colX, pie.y + 2, 160, 12}, theme_.muted2, 8.0f, 0, false,
                   false, true);
        const std::string memTitle = GbText(memShown) + " GB";
        gfx_.Text8(memTitle, nui::Rect{colX, pie.y + 14, 160, 22}, theme_.text, 18.0f, 0, true);
        gfx_.Text8("共 " + GbText(sysTotalMb) + " GB",
                   nui::Rect{colX + gfx_.Measure8(memTitle, 18.0f, true) + 10, pie.y + 22, 120, 14},
                   theme_.muted, 8.5f);

        // 图例：系统已用 / 空闲 / 游戏分配，三种颜色和扇形一一对应
        ui_.Dot(colX + 3, pie.y + 71, 3.0f, theme_.accent);
        gfx_.Text8("已用 " + GbText(baseUsedMb) + " GB", nui::Rect{colX + 10, pie.y + 64, 96, 14},
                   theme_.textSoft, 8.5f);
        ui_.Dot(colX + 112, pie.y + 71, 3.0f, theme_.lineStrong);
        gfx_.Text8("空闲 " + GbText(freeMb) + " GB", nui::Rect{colX + 119, pie.y + 64, 110, 14},
                   theme_.muted, 8.5f);
        ui_.Dot(colX + 3, pie.y + 85, 3.0f, allocColor);
        gfx_.Text8("游戏 " + GbText(allocMb) + " GB", nui::Rect{colX + 10, pie.y + 78, 120, 14},
                   theme_.textSoft, 8.5f);

        int installedCount = 0;
        for (const auto& v : versions_) {
            if (v.installed) ++installedCount;
        }
        gfx_.Text8(javaAuto ? "Java · 自动管理"
                            : "Java · " + (javaVersion.empty() ? std::string("手动指定")
                                                               : javaVersion),
                   nui::Rect{colX, pie.y + 100, colW, 14}, theme_.muted, 8.5f, 0, false, false,
                   true);
        gfx_.Text8("已安装 " + std::to_string(installedCount) + " 个版本",
                   nui::Rect{colX, pie.y + 116, colW, 14}, theme_.muted, 8.5f, 0, false, false,
                   true);

        // CPU / GPU 占用（任务管理器风格）：各占一行标题（含型号）+ 整行宽幅面积折线图，每秒刷新。
        const float cpuTop = std::max(pie.Bottom(), pie.y + 130.0f) + 14.0f;
        if (cpuTop + 90.0f <= left.Bottom()) {
            gfx_.HLine(left.x + 18, left.Right() - 18, cpuTop, theme_.line);
            const float cpuX = left.x + 18;
            const float sectionTop = cpuTop + 8.0f;
            const float availableH = left.Bottom() - 14.0f - sectionTop;
            constexpr float kTitleRowH = 18.0f;
            constexpr float kTitleGap = 2.0f;
            constexpr float kBetween = 10.0f;
            const float chartH = std::max(36.0f, std::min(92.0f, (availableH - 2.0f * kTitleRowH - kBetween - 2.0f * kTitleGap - 2.0f) / 2.0f));
            const float graphX = cpuX;
            const float graphW = left.Right() - 18.0f - cpuX;

            auto drawUsage = [&](const std::string& id, const std::string& label, double percent, const std::vector<float>& history,
                                 const std::string& model, float top) {
                const std::string value = percent < 0.0 ? std::string("--") : std::to_string(static_cast<int>(percent + 0.5)) + "%";
                const std::string headline = label + " " + value;
                gfx_.Text8(headline, nui::Rect{cpuX, top, 132, kTitleRowH}, theme_.text, 10.5f, 0, true);
                const float modelX = cpuX + std::max(100.0f, gfx_.Measure8(headline, 10.5f, true) + 10.0f);
                gfx_.Text8(model, nui::Rect{modelX, top + 1, std::max(10.0f, left.Right() - 18.0f - modelX), kTitleRowH - 1}, theme_.muted, 8.3f, 0, false, false, true);
                nui::Rect graph{graphX, top + kTitleRowH + kTitleGap, graphW, chartH};
                gfx_.Fill(graph, theme_.panelSoft);
                gfx_.Frame(graph, theme_.line);
                for (int g = 1; g <= 3; ++g) {
                    const float gy = graph.y + graph.h * static_cast<float>(g) / 4.0f;
                    gfx_.HLine(graph.x + 1, graph.Right() - 1, gy, theme_.line);
                }
                constexpr int kPoints = 48;
                const float innerX = graph.x + 7.0f;
                const float innerW = graph.w - 56.0f;  // 右侧留给 100%/50%/0% 刻度，不压折线
                const float step = innerW / static_cast<float>(kPoints - 1);
                const float baseY = graph.Bottom() - 4.0f;
                const float topY = graph.y + 4.0f;
                const float maxH = std::max(1.0f, baseY - topY);
                const int have = static_cast<int>(history.size());
                if (have > 0) {
                    // UI 线程专用复用缓冲：动态壁纸/悬浮动画 30fps 重绘时不再为每张图重复分配 vector。
                    static std::vector<D2D1_POINT_2F> line;
                    static std::vector<D2D1_POINT_2F> area;
                    line.clear();
                    if (line.capacity() < static_cast<size_t>(kPoints)) line.reserve(static_cast<size_t>(kPoints));
                    const int firstSlot = kPoints - have;
                    for (int i = 0; i < have; ++i) {
                        const float v = std::clamp(history[static_cast<size_t>(i)], 0.0f, 100.0f);
                        line.push_back(D2D1::Point2F(innerX + step * static_cast<float>(firstSlot + i), baseY - maxH * v / 100.0f));
                    }
                    if (line.size() >= 2) {
                        area.assign(line.begin(), line.end());
                        area.push_back(D2D1::Point2F(line.back().x, baseY));
                        area.push_back(D2D1::Point2F(line.front().x, baseY));
                        // 数据每秒才变化一次；30fps 重绘时复用缓存的路径几何，避免每帧重建折线/面积多边形
                        gfx_.FillPolyCached(id + "-area", area, nui::WithAlpha(theme_.accent, theme_.dark ? 0.20f : 0.14f));
                        gfx_.StrokePolyCached(id + "-line", line, false, theme_.accent, 1.8f);
                    }
                    const D2D1_POINT_2F last = line.back();
                    gfx_.FillCircle(last.x, last.y, 2.6f, percent >= 85.0 ? theme_.danger : theme_.accent);
                }
                const float scaleSize = chartH < 55.0f ? 6.8f : 7.2f;
                gfx_.Text8("100%", nui::Rect{graph.Right() - 42, graph.y + 3, 36, 10}, theme_.muted2, scaleSize, 2, false, false, true);
                gfx_.Text8("50%", nui::Rect{graph.Right() - 42, graph.y + graph.h * 0.5f - 4, 36, 10}, theme_.muted2, scaleSize, 2, false, false, true);
                gfx_.Text8("0%", nui::Rect{graph.Right() - 42, graph.Bottom() - 12, 36, 10}, theme_.muted2, scaleSize, 2, false, false, true);
            };

            drawUsage("cpu", "CPU 占用", cpuPercent_, cpuHistory_, cpuName_, sectionTop);
            drawUsage("gpu", "GPU 占用", gpuPercent_, gpuHistory_, gpuName_, sectionTop + kTitleRowH + kTitleGap + chartH + kBetween);
        }

        // 右列上下拆成两张卡：上方最新正式版，下方正在运行的实例
        const float rightGap = 12.0f;
        // 上半只保留一个最新正式版，高度收紧；其余空间全部让给运行中的实例列表。
        const float rightTopH = std::min(104.0f, std::max(88.0f, right.h - rightGap - 90.0f));
        nui::Rect latestCard{right.x, right.y, right.w, rightTopH};
        nui::Rect runningCard{right.x, right.y + rightTopH + rightGap, right.w,
                              right.h - rightTopH - rightGap};

        // 上半：最新正式版
        ui_.Card(latestCard);
        nui::Rect rh{latestCard.x + 18, latestCard.y + 14, latestCard.w - 36, 34};
        nui::Rect latestIcon{rh.x, rh.y, 32, 32};
        gfx_.Frame(latestIcon, theme_.lineStrong);
        nui::DrawIcon(gfx_, nui::Icon::Layers, latestIcon.Deflate(8), theme_.textSoft, 1.5f);
        gfx_.Text(L"最新正式版", nui::Rect{latestIcon.Right() + 12, rh.y, 200, 18}, theme_.text,
                  13.0f, 0, true);
        gfx_.Text8("来自 MOJANG 版本清单", nui::Rect{latestIcon.Right() + 12, rh.y + 19, 220, 13},
                   theme_.muted2, 8.0f, 0, false, false, true);
        nui::Rect allBtn{latestCard.Right() - 62, rh.y + 6, 44, 20};
        if (ui_.TextButton("home-all-versions", allBtn, "全部 ›")) {
            page_ = Page::Versions;
            RefreshVersions(false);
        }

        float ly = rh.Bottom() + 6;
        int shown = 0;
        for (const auto& v : versions_) {
            if (shown >= 1 || ly + 34 > latestCard.Bottom() - 6) break;
            if (v.type != "release" || v.local) continue;
            nui::Rect lineRow{latestCard.x + 18, ly, latestCard.w - 36, 34};
            gfx_.HLine(lineRow.x, lineRow.Right(), lineRow.y, theme_.line);
            gfx_.Fill(nui::Rect{lineRow.x + 2, lineRow.y + 15, 5, 5}, theme_.muted2);
            gfx_.Text8(v.id, nui::Rect{lineRow.x + 16, lineRow.y + 8, lineRow.w - 80, 18},
                       theme_.text, 11.5f, 0, true);
            gfx_.Text8("正式版", nui::Rect{lineRow.Right() - 54, lineRow.y + 8, 54, 18},
                       theme_.muted2, 8.5f, 2, false, false, true);
            ly += 34;
            ++shown;
        }
        if (shown == 0) {
            gfx_.Text8("正在同步版本清单…", nui::Rect{latestCard.x + 18, rh.Bottom() + 22, 240, 16},
                       theme_.muted, 10.0f);
        }

        // 下半：正在运行的实例（来自实时会话状态；不同实例可同时运行，同实例后端保证唯一）
        ui_.Card(runningCard);
        nui::Rect rh2{runningCard.x + 18, runningCard.y + 14, runningCard.w - 36, 34};
        nui::Rect runIcon{rh2.x, rh2.y, 32, 32};
        gfx_.Frame(runIcon, theme_.lineStrong);
        nui::DrawIcon(gfx_, nui::Icon::Play, runIcon.Deflate(9), theme_.textSoft, 1.5f);
        int activeSessions = 0;
        for (const auto& session : sessions_) {
            if (session.status != "idle") ++activeSessions;
        }
        gfx_.Text(L"正在运行的实例", nui::Rect{runIcon.Right() + 12, rh2.y, 200, 18}, theme_.text,
                  13.0f, 0, true);
        if (activeSessions > 0) {
            gfx_.Text8(std::to_string(activeSessions) + " 个运行中",
                       nui::Rect{rh2.Right() - 96, rh2.y, 96, 18}, theme_.accent, 8.5f, 2, false,
                       false, true);
        }
        float ry = rh2.Bottom() + 8;
        int shownRunning = 0;
        long long closeSessionId = -1;
        constexpr float kRunRowH = 38.0f;
        for (const auto& session : sessions_) {
            if (session.status == "idle") continue;
            if (ry + kRunRowH > runningCard.Bottom() - 8) break;
            nui::Rect lineRow{runningCard.x + 18, ry, runningCard.w - 36, kRunRowH};
            gfx_.HLine(lineRow.x, lineRow.Right(), lineRow.y, theme_.line);
            const bool live = session.status == "running";
            const bool cancelling = session.status == "cancelling";
            ui_.Dot(lineRow.x + 5, lineRow.y + 19, 3.0f, live ? theme_.accent : theme_.muted2);
            const std::string displayName = session.name.empty() ? session.id : session.name;
            const float statusRight = lineRow.Right() - 62.0f;
            gfx_.Text8(displayName,
                       nui::Rect{lineRow.x + 16, lineRow.y + 9, statusRight - lineRow.x - 16 - 70, 20},
                       theme_.text, 10.5f, 0, true);
            const std::string statusText =
                live ? "运行中" : cancelling ? "正在取消" : "启动中";
            gfx_.Text8(statusText, nui::Rect{statusRight - 66, lineRow.y + 9, 66, 20},
                       live ? theme_.accent : (cancelling ? theme_.danger : theme_.muted), 8.5f, 2,
                       false, false, true);
            const std::string closeId = "home-instance-close-" + std::to_string(session.sessionId);
            nui::Rect closeBtn{lineRow.Right() - 58, lineRow.y + 7, 58, 24};
            const bool closeDisabled = cancelling || session.sessionId <= 0;
            if (ui_.GhostButton(closeId, closeBtn, cancelling ? "取消中" : (live ? "关闭" : "取消"),
                                closeDisabled, nui::Icon::None, 8.5f)) {
                closeSessionId = session.sessionId;
            }
            ry += kRunRowH;
            ++shownRunning;
        }
        if (shownRunning == 0) {
            gfx_.Text8("当前没有正在运行的实例",
                       nui::Rect{runningCard.x + 18, rh2.Bottom() + 18, runningCard.w - 36, 16},
                       theme_.muted, 9.5f);
        }
        if (closeSessionId > 0) {
            const long long sid = closeSessionId;
            api_->Call("game_close", Json{{"sessionId", sid}},
                       [this](bool, const Json&, const std::string&) { RefreshGameState(); });
        }
    }
}

float Shell::PageHead(nui::Rect area, const std::string& eyebrow, const std::wstring& title,
                      const std::string& subtitle) {
    gfx_.Fill(nui::Rect{area.x, area.y + 4, 4, 12}, theme_.accent);
    gfx_.Text8(eyebrow, nui::Rect{area.x + 12, area.y + 1, 420, 14}, theme_.muted, 8.0f, 0, false,
               false, true);
    gfx_.Text(title, nui::Rect{area.x, area.y + 20, area.w - 240, 42}, theme_.text, 33.0f, 0, true);
    if (subtitle.empty()) return 66.0f;
    gfx_.Text8(subtitle, nui::Rect{area.x, area.y + 64, std::min(area.w - 180, 780.0f), 16},
               theme_.muted, 9.5f);
    return 84.0f;
}

// ------------------------------------------------------------------ 版本页

void Shell::PageVersions(nui::Rect area) {
    area = area.Pad(kSidePad, kPad, kSidePad, 30);

    // 顶部页头随当前标签变化：下载/已安装显示“版本下载”，其余标签单独显示对应名称
    const bool contentView = versionsTab_ == 2;
    std::wstring headTitle = L"版本下载";
    std::string headEyebrow = "VERSION DOWNLOAD";
    std::string headSubtitle;
    if (contentView) {
        headEyebrow = "MODRINTH / CONTENT";
        if (contentTab_ == "resourcepack") headTitle = L"资源包";
        else if (contentTab_ == "shader") headTitle = L"光影包";
        else if (contentTab_ == "modpack") headTitle = L"整合包";
        else headTitle = L"模组";
    }
    const float headH = PageHead(area, headEyebrow, headTitle, headSubtitle);
    if (!contentView) {
        if (ui_.GhostButton("versions-refresh", nui::Rect{area.Right() - 114, area.y + 20, 114, 34},
                            versionsLoading_ ? "刷新中…" : "刷新清单", versionsLoading_,
                            nui::Icon::Refresh)) {
            RefreshVersions(true);
        }
    } else {
        // 内容页页头右侧动作：刷新已安装 / 导入整合包 / 打开目录
        float bx = area.Right();
        if (ui_.GhostButton("content-open", nui::Rect{bx - 108, area.y + 20, 108, 34}, "打开目录",
                            false, nui::Icon::Folder)) {
            api_->Call("mods_open_folder",
                       Json{{"projectType", contentTab_}, {"targetVersionId", CurrentVersionId()}},
                       [this](bool ok, const Json&, const std::string& error) {
                if (!ok) ShowToast(error, true);
            });
        }
        bx -= 118;
        if (ui_.GhostButton("content-import", nui::Rect{bx - 116, area.y + 20, 116, 34}, "导入整合包",
                            false, nui::Icon::Package)) {
            api_->Call("modpack_pick", Json::object(),
                       [this](bool ok, const Json& data, const std::string& error) {
                if (!ok) {
                    ShowToast(error, true);
                    return;
                }
                if (data.is_string() && !data.get<std::string>().empty()) {
                    ImportModpack(data.get<std::string>());
                }
            });
        }
        bx -= 126;
        if (ui_.GhostButton("content-reload", nui::Rect{bx - 112, area.y + 20, 112, 34}, "刷新已安装",
                            contentLoading_, nui::Icon::Refresh)) {
            RefreshInstalled();
        }
    }
    area.y += headH;
    area.h -= headH;

    // 顶部统一标签：下载 / 已安装 / 模组 / 资源包 / 光影包 / 整合包
    nui::Rect tabRow = area.CutTop(40);
    const std::vector<std::string> tabs{"下载", "已安装", "模组", "资源包", "光影包", "整合包"};
    int activeTab = versionsTab_;
    if (activeTab == 2) {
        if (contentTab_ == "resourcepack") activeTab = 3;
        else if (contentTab_ == "shader") activeTab = 4;
        else if (contentTab_ == "modpack") activeTab = 5;
        else activeTab = 2;
    }
    float tabX = tabRow.x;
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        const float tabW = gfx_.Measure8(tabs[static_cast<size_t>(i)], 12.0f, true) + 34.0f;
        nui::Rect cell{tabX, tabRow.y, tabW, tabRow.h};
        if (ui_.Tab("download-tabs-" + std::to_string(i), cell, tabs[static_cast<size_t>(i)], activeTab == i)) {
            if (i == 0) {
                const bool changed = versionsTab_ != 0;
                versionsTab_ = 0;
                if (changed) RefreshVersions(false);
            } else if (i == 1) {
                const bool changed = versionsTab_ != 1;
                versionsTab_ = 1;
                if (changed) RefreshVersions(false);
            } else {
                const char* keys[] = {"mod", "resourcepack", "shader", "modpack"};
                const std::string key = keys[i - 2];
                const bool changed = versionsTab_ != 2 || contentTab_ != key;
                versionsTab_ = 2;
                contentTab_ = key;
                if (changed) {
                    search_.clear();
                    contentField_ = -1;
                    popupRect_ = nui::Rect{};
                    if (contentTarget_.empty()) contentTarget_ = CurrentVersionId();
                    if (contentTab_ == "modpack") RefreshModpacks();
                    else RefreshInstalled();
                }
            }
        }
        tabX += tabW + 6.0f;
    }
    area.y += 18;
    area.h -= 18;
    if (area.h < 140) return;

    if (versionsTab_ == 2) {
        PageContent(area);
        return;
    }

    // ---- 已安装 ---------------------------------------------------------
    if (versionsTab_ == 1) {
        int installedCount = 0;
        for (const auto& item : versions_) {
            if (item.installed) ++installedCount;
        }
        gfx_.Text(L"本机已安装版本", nui::Rect{area.x, area.y + 2, 340, 26}, theme_.text, 19.0f, 0,
                  true);
        gfx_.Text8("共 " + std::to_string(installedCount) + " 个已安装版本",
                   nui::Rect{area.x, area.y + 28, 340, 16}, theme_.muted, 9.5f);
        if (ui_.GhostButton("installed-rescan",
                            nui::Rect{area.Right() - 114, area.y + 4, 114, 34}, "重新扫描",
                            versionsLoading_, nui::Icon::Refresh)) {
            RefreshVersions(true);
        }
        area.y += 58;
        area.h -= 58;

        const float gap2 = 16.0f;
        const float panelW = std::clamp(area.w * 0.42f, 300.0f, 360.0f);
        const float listW = std::max(320.0f, area.w - gap2 - panelW);
        nui::Rect list{area.x, area.y, listW, area.h};
        nui::Rect panel{area.x + listW + gap2, area.y, area.w - listW - gap2, area.h};
        ui_.Card(list);
        nui::Rect view = list.Deflate(1).Pad(0, 6, 6, 6);

        std::vector<int> rows;
        rows.reserve(versions_.size());
        for (size_t i = 0; i < versions_.size(); ++i) {
            if (versions_[i].installed) rows.push_back(static_cast<int>(i));
        }
        // 行只负责选中版本；所有操作都收进右侧面板，列表保持紧凑、一屏能看更多行
        const float rowH = 68.0f;
        const float top =
            ui_.BeginScroll("installed-list", view, rowH * static_cast<float>(rows.size()) + 6);
        if (versionsLoading_ && rows.empty()) {
            ui_.Skeleton(nui::Rect{view.x + 6, view.y + 6, view.w - 24, view.h - 12}, 5, 58.0f,
                         10.0f);
        }

        const std::string currentId = CurrentVersionId();
        const std::string listSelectedId =
            installedSelected_.empty() ? currentId : installedSelected_;
        int selectIndex = -1;
        for (size_t n = 0; n < rows.size(); ++n) {
            const VersionRow& row = versions_[static_cast<size_t>(rows[n])];
            nui::Rect r{view.x, top + 3 + rowH * static_cast<float>(n), view.w, rowH - 4};
            const bool hover = r.In(input_.mx, input_.my);
            const bool selected = row.id == listSelectedId;
            const float hk = ui_.Animate("ihover-" + row.id, hover ? 1.0f : 0.0f, 22.0f);
            if (selected) {
                gfx_.Fill(r, theme_.selected);
                gfx_.Fill(nui::Rect{r.x, r.y, 2, r.h}, theme_.accent);
            } else if (hk > 0.01f) {
                gfx_.Fill(r, nui::WithAlpha(theme_.hover, hk));
            }

            nui::Rect icon{r.x + 14, r.y + (r.h - 34) / 2, 34, 34};
            gfx_.Fill(icon, theme_.panelSoft);
            gfx_.Frame(icon, theme_.line);
            ID2D1Bitmap* block = gfx_.ResourceImage(VersionIconRes(row));
            if (block) {
                gfx_.Image(block, icon);
            } else {
                nui::DrawIcon(gfx_, nui::Icon::Cube, icon.Deflate(9), theme_.textSoft, 1.5f);
            }

            gfx_.Text8(DisplayNameOf(row), nui::Rect{icon.Right() + 14, r.y + 11, r.w - 108, 20},
                       theme_.text, 12.5f, 0, true);
            std::string sub = "Minecraft " + (row.baseVersion.empty() ? row.id : row.baseVersion);
            sub += " · " + LoaderLabel(row.loader);
            if (row.loader != "vanilla" && !row.loaderVersion.empty()) sub += " " + row.loaderVersion;
            sub += row.isolated ? " · 已隔离（全局策略）" : " · 未隔离";
            gfx_.Text8(sub, nui::Rect{icon.Right() + 14, r.y + 31, r.w - 108, 16}, theme_.muted,
                       9.5f);
            if (row.id == currentId) {
                gfx_.Text8("当前使用", nui::Rect{r.Right() - 78, r.y, 66, r.h}, theme_.accent, 8.5f,
                           2, false, false, true);
            }
            if (ui_.ClickArea("instsel-" + row.id, r)) selectIndex = rows[n];
        }
        ui_.EndScroll();
        if (rows.empty()) {
            gfx_.Text8("还没有安装任何版本，去「版本下载」挑一个吧",
                       nui::Rect{view.x + 18, view.y + 16, 460, 18}, theme_.muted, 10.5f);
        }

        if (selectIndex >= 0) {
            installedSelected_ = versions_[static_cast<size_t>(selectIndex)].id;
        }
        // 右侧是编辑面板：只给已安装的版本；被删掉的版本即使还在官方下载清单里也不能在这里显示
        std::string panelId = installedSelected_.empty() ? CurrentVersionId() : installedSelected_;
        const VersionRow* panelRow = FindVersion(panelId);
        if (panelRow && !panelRow->installed) panelRow = nullptr;
        if (!panelRow) {
            // 选中的已安装版本已被删：回退到第一个仍安装的版本，没有则显示空态
            panelId.clear();
            for (const auto& item : versions_) {
                if (item.installed) {
                    panelId = item.id;
                    break;
                }
            }
            panelRow = FindVersion(panelId);
        }
        VersionPanel(panel, panelRow, true);
        return;
    }

    // ---- 版本浏览 -------------------------------------------------------
    const float gap = 16.0f;
    const float leftW = std::max(380.0f, (area.w - gap) * 0.55f);
    nui::Rect left{area.x, area.y, leftW, area.h};
    nui::Rect right{area.x + leftW + gap, area.y, area.w - leftW - gap, area.h};
    ui_.Card(left);
    nui::Rect inner = left.Deflate(1).Pad(14, 14, 8, 12);

    // 工具栏：类型小标签组 + 搜索框
    nui::Rect tools = inner.CutTop(34);
    {
        const char* keys[] = {"release", "snapshot", "old", "all"};
        const char* labels[] = {"正式版", "快照", "远古", "全部"};
        float cellW = 52.0f;
        for (int i = 0; i < 4; ++i) {
            cellW = std::max(cellW, gfx_.Measure8(labels[i], 9.5f) + 22.0f);
        }
        nui::Rect group{tools.x, tools.y + 2, cellW * 4 + 4, 30};
        gfx_.Frame(group, theme_.line);
        for (int i = 0; i < 4; ++i) {
            nui::Rect cell{group.x + 2 + cellW * static_cast<float>(i), group.y + 2, cellW, 26};
            if (ui_.Tab(std::string("vtype-") + keys[i], cell, labels[i], versionType_ == keys[i])) {
                versionType_ = keys[i];
            }
        }
        ui_.InputText("version-search", nui::Rect{tools.Right() - 196, tools.y + 4, 196, 28},
                      versionFilter_, "搜索版本号…");
    }

    std::vector<int> visible;
    visible.reserve(versions_.size());
    for (size_t i = 0; i < versions_.size(); ++i) {
        const VersionRow& row = versions_[i];
        if (row.local) continue;
        if (!versionFilter_.empty()) {
            const std::string hay = row.id + " " + row.displayName;
            if (hay.find(versionFilter_) == std::string::npos) continue;
        }
        if (versionType_ == "release" && row.type != "release") continue;
        if (versionType_ == "snapshot" && row.type != "snapshot") continue;
        if (versionType_ == "old" && row.type.rfind("old", 0) != 0) continue;
        visible.push_back(static_cast<int>(i));
    }

    nui::Rect meta = inner.CutTop(26);
    int installedCount = 0;
    for (const auto& item : versions_) {
        if (item.installed) ++installedCount;
    }
    gfx_.Text8("显示 " + std::to_string(visible.size()) + " / " +
                   std::to_string(versions_.size()) + " 个版本",
               nui::Rect{meta.x + 2, meta.y + 4, 320, 16}, theme_.muted2, 8.5f);
    gfx_.Text8("已安装 " + std::to_string(installedCount) + " 个",
               nui::Rect{meta.Right() - 200, meta.y + 4, 194, 16}, theme_.muted2, 8.5f, 2);

    nui::Rect view{inner.x, inner.y, inner.w, inner.h};
    const float rowH = 52.0f;
    const float top =
        ui_.BeginScroll("version-list", view, rowH * static_cast<float>(visible.size()) + 8);
    // 下载列表里只显示官方条目（本地实例行 row.local 已过滤）；如果当前设置选中的是上次安装的本地实例，
    // 或者不在筛选结果中，右侧不应继续显示它，而是回退到当前可见列表的第一项
    const std::string configuredId = CurrentVersionId();
    const VersionRow* panelRow = CurrentVersion();
    bool visibleSelected = false;
    for (int index : visible) {
        if (versions_[static_cast<size_t>(index)].id == configuredId) { visibleSelected = true; break; }
    }
    if (!panelRow || panelRow->local || !visibleSelected) {
        panelRow = visible.empty() ? nullptr : &versions_[static_cast<size_t>(visible.front())];
    }
    const std::string selectedId = panelRow ? panelRow->id : std::string();
    int clickedRow = -1;
    if (versionsLoading_ && visible.empty()) {
        ui_.Skeleton(nui::Rect{view.x + 6, view.y + 6, view.w - 24, view.h - 12}, 7, 44.0f, 8.0f);
    }
    for (size_t n = 0; n < visible.size(); ++n) {
        const VersionRow& row = versions_[static_cast<size_t>(visible[n])];
        nui::Rect r{view.x, top + 4 + rowH * static_cast<float>(n), view.w, rowH - 2};
        const bool busy = IsVersionBusy(row.id);
        const bool active = row.id == selectedId;
        const float hk = ui_.Animate("vhover-" + row.id,
                                     (!busy && r.In(input_.mx, input_.my)) ? 1.0f : 0.0f, 22.0f);
        if (active) {
            gfx_.Fill(r, theme_.selected);
            gfx_.Fill(nui::Rect{r.x, r.y, 2, r.h}, theme_.accent);
        } else if (hk > 0.01f) {
            gfx_.Fill(r, nui::WithAlpha(theme_.hover, hk));
        }
        gfx_.HLine(r.x + 2, r.Right(), r.Bottom() - 1, theme_.line);

        // 版本名左侧统一显示草方块图标（替换原来的 12×12 选择/安装复选框）
        nui::Rect icon{r.x + 14, r.y + (r.h - 32) / 2, 32, 32};
        if (ID2D1Bitmap* grass = gfx_.ResourceImage(108)) {
            gfx_.Image(grass, icon);
        } else {
            gfx_.Fill(icon, theme_.panelSoft);
            gfx_.Frame(icon, theme_.line);
            nui::DrawIcon(gfx_, nui::Icon::Cube, icon.Deflate(8), theme_.textSoft, 1.5f);
        }
        gfx_.Text8(row.id, nui::Rect{icon.Right() + 12, r.y + 8, r.w - 158, 18},
                   busy ? theme_.muted2 : (active ? theme_.text : theme_.textSoft), 11.5f, 0, true);
        std::string sub = "Minecraft " + (row.baseVersion.empty() ? row.id : row.baseVersion);
        if (!row.releaseTime.empty()) sub += " · " + row.releaseTime.substr(0, 10);
        gfx_.Text8(sub, nui::Rect{icon.Right() + 12, r.y + 27, r.w - 158, 14}, theme_.muted, 8.5f);
        if (busy) {
            gfx_.Text8("下载中…", nui::Rect{r.Right() - 86, r.y + 8, 76, 16}, theme_.accent, 8.0f,
                       2, false, false, true);
        } else {
            gfx_.Text8(VersionTypeLabel(row.type), nui::Rect{r.Right() - 64, r.y + 8, 54, 16},
                       theme_.muted2, 8.0f, 2, false, false, true);
        }
        // 正在下载/校验的条目不可被选中为当前版本，等待后台完成后再开放。
        if (!busy && ui_.ClickArea("vitem-" + row.id, r)) clickedRow = visible[n];
    }
    ui_.EndScroll();
    if (visible.empty()) {
        gfx_.Text8(versionsLoading_ ? "正在获取版本清单…" : "没有匹配的版本",
                   nui::Rect{view.x + 18, view.y + 12, 320, 18}, theme_.muted, 10.5f);
    }

    // ---- 右侧详情：与已安装页共用同一个编辑面板
    VersionPanel(right, panelRow, false);


    if (clickedRow >= 0 && clickedRow < static_cast<int>(versions_.size())) {
        SelectVersion(versions_[static_cast<size_t>(clickedRow)].id);
    }
}

// 版本详情 / 编辑面板：下载页与已安装页共用。
// installedMode=false：从版本清单里挑一个版本，展示下载 / 安装加载器；
// installedMode=true ：编辑一个已经装好的实例，只给实例相关的设置与操作。
void Shell::VersionPanel(nui::Rect right, const VersionRow* current, bool installedMode) {
    ui_.Card(right);
    nui::Rect d = right.Deflate(1).Pad(16, 14, 16, 12);
    nui::Rect iconBox{d.x, d.y + 2, 40, 40};
    const bool iconHover = current && iconBox.In(input_.mx, input_.my);
    const float iconK = ui_.Animate("hv-panel-icon", iconHover ? 1.0f : 0.0f);
    const float iconP = ui_.Animate("ps-panel-icon", ui_.Held("panel-icon") && iconHover ? 1.0f : 0.0f, 32.0f);
    nui::Rect iconDraw{iconBox.x, iconBox.y - iconK + 2.0f * iconP, iconBox.w, iconBox.h};
    gfx_.Fill(iconDraw, nui::Mix(theme_.panelSoft, theme_.panel, iconK));
    gfx_.Frame(iconDraw, nui::Mix(theme_.line, theme_.accent, iconK));
    if (current) {
        // 换了图标的版本显示方块贴图，没设置时就是草方块
        if (ID2D1Bitmap* block = gfx_.ResourceImage(VersionIconRes(*current))) {
            nui::Rect fit = iconDraw.Deflate(3);
            const D2D1_SIZE_F bs = block->GetSize();
            if (bs.width > 0 && bs.height > 0) {
                const float k = std::min(fit.w / bs.width, fit.h / bs.height);
                const float w = bs.width * k, h = bs.height * k;
                fit = nui::Rect{fit.x + (fit.w - w) / 2, fit.y + (fit.h - h) / 2, w, h};
            }
            gfx_.Image(block, fit);
        }
        // 换图标集成进方框本身：悬停渐显高亮与框内提示，按下轻微下沉
        if (iconK > 0.01f) {
            nui::Rect tag{iconDraw.x + 2, iconDraw.y + iconDraw.h - 15, iconDraw.w - 4, 13};
            gfx_.Fill(tag, nui::WithAlpha(theme_.panel, 0.92f * iconK));
            gfx_.Text8("换图标", tag, nui::WithAlpha(theme_.accent, iconK), 6.0f, 1, false, false, true);
        }
        if (ui_.ClickArea("panel-icon", iconBox)) iconPickerVersion_ = current->id;
    } else {
        nui::DrawIcon(gfx_, nui::Icon::Cube, iconBox.Deflate(9), theme_.muted2, 1.5f);
    }
    gfx_.Text8("MINECRAFT JAVA EDITION",
               nui::Rect{iconBox.Right() + 12, d.y + 3,
                         d.w - 52 - (current && current->installed ? 66.0f : 2.0f), 12},
               theme_.muted2, 7.5f, 0, false, false, true);
    {
        // 面板变窄后长版本号会被裁掉，按可用宽度收字号
        const std::string title = current ? DisplayNameOf(*current) : std::string("选择一个版本");
        const float titleW = d.w - 52 - (current && current->installed ? 66.0f : 2.0f);
        float titleSize = 20.0f;
        while (titleSize > 11.0f && gfx_.Measure8(title, titleSize, true) > titleW) {
            titleSize -= 1.0f;
        }
        gfx_.Text8(title, nui::Rect{iconBox.Right() + 12, d.y + 16, titleW, 28}, theme_.text,
                   titleSize, 0, true);
    }
    if (current && current->installed) {
        nui::Rect pill{right.Right() - 16 - 58, d.y + 10, 58, 20};
        gfx_.Frame(pill, theme_.lineStrong);
        nui::DrawIcon(gfx_, nui::Icon::Check, nui::Rect{pill.x + 7, pill.y + 6, 9, 9},
                      theme_.accent, 1.8f);
        gfx_.Text8("已安装", nui::Rect{pill.x + 20, pill.y, 34, pill.h}, theme_.muted, 8.0f, 0,
                   false, false, true);
    }
    gfx_.HLine(d.x, d.Right(), d.y + 52, theme_.line);

    // 换版本时把名字输入框同步成这个版本的名字
    if (current && panelBufferId_ != current->id) {
        panelBufferId_ = current->id;
        renameBuffer_ = current->displayName;
    }

    nui::Rect body{d.x, d.y + 60, d.w, d.Bottom() - d.y - 60};
    if (current && body.h > 120) {
        // 面板默认不滚动：内容排进一屏；只有窗口被压得极矮时才退回滚动
        const float needed = installedMode ? 324.0f : 530.0f;
        const bool scrollable = body.h < needed;
        const float top2 = scrollable ? ui_.BeginScroll("version-detail", body, needed) : body.y;
        const float cx = body.x;
        const float cw = scrollable ? body.w - 8 : body.w;
        float y = top2;

        gfx_.Text8("显示名称", nui::Rect{cx, y, 200, 14}, theme_.muted, 8.0f, 0, false, false,
                   true);
        ui_.InputText("ver-rename", nui::Rect{cx, y + 16, cw - 78, 30}, renameBuffer_,
                      "留空则用版本号");
        if (ui_.GhostButton("ver-rename-save", nui::Rect{cx + cw - 70, y + 16, 70, 30}, "保存",
                            false, nui::Icon::None, 10.5f)) {
            const std::string versionId = current->id;
            Json args{{"versionId", versionId}};
            if (!renameBuffer_.empty()) args["displayName"] = renameBuffer_;
            api_->Call("versions_rename", args, [this](bool ok, const Json&, const std::string& error) {
                if (!ok) {
                    ShowToast(error, true);
                    return;
                }
                ShowToast("已保存显示名");
                RefreshVersions(false);
            });
        }
        y += 50;

        // 下载/安装页不展示版本隔离选项；仅已安装实例的编辑面板保留
        if (installedMode) {
        gfx_.Text8("版本隔离", nui::Rect{cx, y, 200, 14}, theme_.muted, 8.0f, 0, false, false,
                   true);
        {
            const char* modes[] = {"default", "on", "off"};
            const char* labels[] = {"跟随全局", "隔离", "不隔离"};
            const float cellW = (cw - 2) / 3.0f;
            nui::Rect group{cx, y + 16, cw, 28};
            gfx_.Frame(group, theme_.lineStrong);
            for (int i = 0; i < 3; ++i) {
                nui::Rect cell{group.x + 1 + cellW * static_cast<float>(i), group.y + 1, cellW - 1,
                               group.h - 2};
                const bool active = (current->isolation.empty() && i == 0) ||
                                    (current->isolation == modes[i]);
                if (ui_.Tab(std::string("iso-") + modes[i], cell, labels[i], active)) {
                    const std::string versionId = current->id;
                    const std::string mode = modes[i];
                    // 立即在本地列表中回显选中状态（乐观更新），不依赖列表刷新是否被合并/延迟
                    const std::string normalized = mode == "default" ? std::string() : mode;
                    for (auto& row : versions_) {
                        if (row.id == versionId) row.isolation = normalized;
                    }
                    api_->Call("versions_set_isolation",
                               Json{{"versionId", versionId}, {"mode", mode}},
                               [this, versionId, mode](bool ok, const Json& data, const std::string& error) {
                        if (!ok) {
                            ShowToast("保存版本隔离设置失败：" + error, true);
                            RefreshVersions(false);
                            return;
                        }
                        const std::string saved = data.is_object() ? JStr(data, "isolation") : std::string();
                        const std::string fallback = mode == "default" ? std::string() : mode;
                        for (auto& row : versions_) {
                            if (row.id == versionId) row.isolation = data.is_object() && data.contains("isolation") ? saved : fallback;
                        }
                        Invalidate();
                        RefreshVersions(false);
                    });
                }
            }
        }
        }
        y += 50;

        std::string dateText = "Minecraft " + (current->baseVersion.empty() ? current->id
                                                                          : current->baseVersion);
        if (!current->releaseTime.empty()) dateText += " · " + current->releaseTime.substr(0, 10);
        gfx_.Text8(dateText, nui::Rect{cx, y, cw, 16}, theme_.muted, 8.5f);
        y += 18;
        gfx_.HLine(cx, cx + cw, y, theme_.line);
        y += 10;

        int loaderIndex = -1;
        std::string useVersionId;
        if (!installedMode) {
            // 下载页：选一个版本，选一个加载器选项；点主按钮才真正开始下载/安装
            gfx_.Text8("模组加载器", nui::Rect{cx, y, 120, 16}, theme_.textSoft, 10.5f, 0, true);
            gfx_.Text8("先选择要安装的加载器，再点下方按钮开始；安装加载器会生成独立实例",
                       nui::Rect{cx, y + 16, cw, 14}, theme_.muted2, 8.0f);
            y += 34;

            const float cellW2 = (cw - 8) / 2.0f;
            const size_t loaderCount = std::min<size_t>(loaders_.size(), 6);
            for (size_t i = 0; i < loaderCount; ++i) {
                const float col = static_cast<float>(i % 2);
                const float rowIdx = static_cast<float>(i / 2);
                nui::Rect cell{cx + col * (cellW2 + 8), y + rowIdx * 52, cellW2, 46};
                const bool selected = loaders_[i].key == selectedLoader_;
                const bool hover = loaders_[i].available && cell.In(input_.mx, input_.my);
                const std::string optId = "loader-opt-" + loaders_[i].key;
                const float k = ui_.Animate("hv-" + optId, hover ? 1.0f : 0.0f);
                const float p = ui_.Animate("ps-" + optId, ui_.Held(optId) && hover ? 1.0f : 0.0f, 32.0f);
                nui::Rect drawCell{cell.x, cell.y - k + 2.0f * p, cell.w, cell.h};
                nui::Color fill = selected ? theme_.selected : nui::Mix(theme_.panelSoft, theme_.panel, k);
                if (ui_.Held(optId) && hover) fill = nui::Mix(fill, theme_.text, 0.04f * p);
                gfx_.Fill(drawCell, fill);
                gfx_.Frame(drawCell, selected ? theme_.accent : nui::Mix(theme_.line, theme_.lineStrong, k));
                if (selected) gfx_.Fill(nui::Rect{drawCell.x, drawCell.y, 3, drawCell.h}, theme_.accent);
                gfx_.Text8(loaders_[i].label, nui::Rect{drawCell.x + 14, drawCell.y + 7, drawCell.w - 40, 16},
                           loaders_[i].available ? theme_.text : theme_.muted2, 10.5f, 0, true);
                const std::string versionText = loaders_[i].version.empty()
                                                    ? (loaders_[i].available ? "可用" : "不可用")
                                                    : loaders_[i].version;
                gfx_.Text8(versionText, nui::Rect{drawCell.x + 14, drawCell.y + 24, drawCell.w - 40, 14},
                           loaders_[i].available ? theme_.muted : theme_.muted2, 8.5f);
                if (selected) {
                    nui::DrawIcon(gfx_, nui::Icon::Check, nui::Rect{drawCell.Right() - 22, drawCell.y + 16, 12, 12},
                                  theme_.accent, 1.8f);
                }
                // 整格都是选项，点了只切换选中项，不会立刻开始下载
                if (loaders_[i].available && ui_.ClickArea(optId, cell)) {
                    loaderIndex = static_cast<int>(i);
                }
            }
            if (loaderCount == 0) {
                // 还没拿到加载器清单时用骨架占位，别留一块空白让人以为坏了
                ui_.Skeleton(nui::Rect{cx, y, cw, 100.0f}, 2, 44.0f, 10.0f);
                y += 110.0f;
            } else {
                y += 52.0f * static_cast<float>((loaderCount + 1) / 2) + 6.0f;
            }

            const LoaderRow* pickLoader = SelectedLoader();
            if (pickLoader && pickLoader->available && pickLoader->key != "vanilla") {
                const std::string shownVersion = selectedLoaderVersion_.empty()
                    ? (pickLoader->version.empty() ? std::string("最新版") : "最新版 " + pickLoader->version)
                    : selectedLoaderVersion_;
                nui::Rect verBox{cx, y, cw, 30};
                const bool vhover = verBox.In(input_.mx, input_.my);
                const float vk = ui_.Animate("hv-loader-version-open", vhover ? 1.0f : 0.0f);
                const float vp = ui_.Animate("ps-loader-version-open", ui_.Held("loader-version-open") && vhover ? 1.0f : 0.0f, 32.0f);
                nui::Rect drawVer{verBox.x, verBox.y - vk + 2.0f * vp, verBox.w, verBox.h};
                gfx_.Fill(drawVer, nui::Mix(theme_.panelSoft, theme_.hover, vk));
                gfx_.Frame(drawVer, nui::Mix(theme_.line, theme_.lineStrong, vk));
                gfx_.Text8("版本：" + shownVersion, nui::Rect{drawVer.x + 10, drawVer.y, drawVer.w - 40, drawVer.h},
                           theme_.text, 9.5f, 0, false, false, true);
                nui::DrawIcon(gfx_, nui::Icon::Chevron, nui::Rect{drawVer.Right() - 22, drawVer.y + 9, 12, 12},
                              nui::Mix(theme_.muted, theme_.text, vk), 1.5f);
                if (ui_.ClickArea("loader-version-open", verBox)) loaderVersionPickerOpen_ = true;
                y += 36;
            }

            nui::DrawIcon(gfx_, nui::Icon::Shield, nui::Rect{cx, y + 2, 13, 13}, theme_.muted,
                          1.4f);
            gfx_.Text8("首次使用某个版本时，启动器会校验文件并自动安装匹配的 Java 运行时。",
                       nui::Rect{cx + 19, y, cw - 19, 30}, theme_.muted, 8.5f, 0, false, true);
            y += 38;

            const LoaderRow* chosen = SelectedLoader();
            const std::string chosenKey = chosen ? chosen->key : selectedLoader_;
            const std::string loaderName = chosen ? chosen->label : std::string("加载器");
            const bool chosenAvailable = chosen && chosen->available;
            const bool loadersPending = loadersLoading_ && loaders_.empty();
            const bool panelBusy = IsVersionBusy(current->id);
            std::string primaryLabel;
            if (chosenKey == "vanilla") {
                primaryLabel = current->installed ? "重新下载此版本" : "下载此版本";
            } else {
                const std::string showVer = selectedLoaderVersion_.empty() ? (chosen ? chosen->version : std::string()) : selectedLoaderVersion_;
                primaryLabel = "安装 " + loaderName + (showVer.empty() ? "" : " " + showVer);
            }
            if (loadersPending) primaryLabel = "正在加载加载器…";
            if (panelBusy) primaryLabel = "正在下载或校验…";
            if (ui_.Primary("ver-install", nui::Rect{cx, y, cw, 36}, primaryLabel,
                            !chosenAvailable || loadersPending || panelBusy)) {
                loaderIndex = static_cast<int>(100);
            }
            y += 42;

            if (ui_.GhostButton("ver-folder", nui::Rect{cx, y, cw, 32}, "打开版本目录", false,
                                nui::Icon::Folder, 10.5f)) {
                const std::string versionId = current->id;
                api_->Call("versions_open_folder", Json{{"versionId", versionId}},
                           [this](bool ok, const Json&, const std::string& error) {
                    if (!ok) ShowToast(error, true);
                });
            }
        } else {
            // 已安装页：实例状态 + 全部实例操作，一屏排完不滚动
            const bool isCurrent = current->id == CurrentVersionId();
            const bool panelBusy = IsVersionBusy(current->id);
            if (ui_.Primary("inst-use", nui::Rect{cx, y, cw, 34},
                            panelBusy ? "正在下载或校验…"
                                      : (isCurrent ? "当前正在使用" : "设为当前使用"),
                            panelBusy)) {
                useVersionId = current->id;
            }
            y += 42;

            const std::string versionId = current->id;
            const float cellW2 = (cw - 8) / 2.0f;
            const float btnH = 32.0f;
            const float btnGap = 8.0f;
            auto cell = [&](int index) -> nui::Rect {
                return nui::Rect{cx + static_cast<float>(index % 2) * (cellW2 + 8),
                                 y + static_cast<float>(index / 2) * (btnH + btnGap), cellW2, btnH};
            };
            if (ui_.GhostButton("inst-content", cell(0), "模组管理", false, nui::Icon::None, 10.5f)) {
                OpenContentManager(versionId);
            }
            if (ui_.GhostButton("inst-rename", cell(1), "改名", false, nui::Icon::None, 10.5f)) {
                renameBuffer_ = current->displayName;
                panelBufferId_ = versionId;
                ui_.SetFocus("ver-rename");
            }
            if (ui_.GhostButton("inst-icon", cell(2), "改图标", false, nui::Icon::None, 10.5f)) {
                iconPickerVersion_ = versionId;
            }
            if (ui_.GhostButton("inst-folder", cell(3), "打开版本目录", false, nui::Icon::Folder,
                                10.5f)) {
                api_->Call("versions_open_folder", Json{{"versionId", versionId}},
                           [this](bool ok, const Json&, const std::string& error) {
                    if (!ok) ShowToast(error, true);
                });
            }
            if (ui_.GhostButton("inst-instance", cell(4), "新建实例", false, nui::Icon::None,
                                10.5f)) {
                const std::string source = current->local && !current->baseVersion.empty()
                                               ? current->baseVersion
                                               : current->id;
                api_->Call("versions_create_instance",
                           Json{{"source", source}, {"name", current->id + "-copy"}},
                           [this](bool ok, const Json& data, const std::string& error) {
                    if (!ok) {
                        ShowToast("创建实例失败：" + error, true);
                        return;
                    }
                    ShowToast("已创建实例 " + JStr(data, "id"));
                    RefreshVersions(true);
                });
            }
            if (ui_.GhostButton("inst-verify", cell(5), "校验修补", false, nui::Icon::None,
                                10.5f)) {
                VerifyVersion(versionId);
            }
            const nui::Rect delRect{cx, y + 3 * (btnH + btnGap), cw, btnH};
            const bool delHover = delRect.In(input_.mx, input_.my);
            const float delK = ui_.Animate("inst-del", delHover ? 1.0f : 0.0f, 18.0f);
            const float delP = ui_.Animate("ps-inst-delete", ui_.Held("inst-delete") && delHover ? 1.0f : 0.0f, 32.0f);
            nui::Rect delBox{delRect.x, delRect.y - delK + 2.0f * delP, delRect.w, delRect.h};
            if (delK > 0.01f) gfx_.Fill(delBox, nui::WithAlpha(theme_.danger, delK * 0.16f));
            gfx_.Frame(delBox, nui::Mix(theme_.lineStrong, theme_.danger, delK));
            gfx_.Text8("删除", delBox, nui::Mix(theme_.muted, theme_.danger, delK), 10.5f, 1,
                       false);
            if (ui_.ClickArea("inst-delete", delRect)) {
                api_->Call("versions_delete", Json{{"versionId", versionId}},
                           [this, versionId](bool ok, const Json&, const std::string& error) {
                    if (!ok) {
                        ShowToast(error, true);
                        return;
                    }
                    // 当前选中可能来自 selectedVersion_，也可能尚未写入而来自 settings.version；两者都按当前实际版本判断
                    const bool wasCurrent = CurrentVersionId() == versionId;
                    if (installedSelected_ == versionId) installedSelected_.clear();
                    if (contentTarget_ == versionId) contentTarget_.clear();
                    if (renameBuffer_ == versionId) renameBuffer_.clear();
                    if (loaderInstallPendingId_ == versionId) loaderInstallPendingId_.clear();
                    if (wasCurrent || selectedVersion_ == versionId || JStr(settings_, "version") == versionId) {
                        // 先本地移除被删条目并立刻选下一个仍安装的版本：不等网络清单返回，
                        // 也绝不再把官方远端清单里同 id 的未安装条目（installed=false）当成当前版本。
                        versions_.erase(std::remove_if(versions_.begin(), versions_.end(),
                                                       [&](const VersionRow& row) { return row.id == versionId; }),
                                        versions_.end());
                        selectedVersion_.clear();
                        for (const auto& candidate : versions_) {
                            if (candidate.installed) { selectedVersion_ = candidate.id; break; }
                        }
                        SaveSetting("version", selectedVersion_);
                    }
                    loaders_.clear();
                    content_.clear();
                    Invalidate();
                    // 重新扫描版本清单，立即刷新左侧已安装列表与右侧面板
                    RefreshVersions(true);
                    ShowToast("已删除版本");
                });
            }
        }
        if (scrollable) ui_.EndScroll();

        if (!installedMode && loaderIndex >= 0) {
            if (loaderIndex >= 100) {
                // 主按钮：按当前选中项开始；原版走 InstallSelected（InstallLoader 内部分流），加载器走 InstallLoader
                InstallLoader(selectedLoader_);
            } else if (static_cast<size_t>(loaderIndex) < loaders_.size()) {
                // 选项卡片：仅切换选中项，不开始下载；切到别的加载器时版本选择恢复默认最新版
                const std::string picked = loaders_[static_cast<size_t>(loaderIndex)].key;
                if (picked != selectedLoader_) {
                    selectedLoader_ = picked;
                    selectedLoaderVersion_.clear();
                    loaderVersionPickerOpen_ = false;
                }
            }
        }
        if (!useVersionId.empty()) {
            SelectVersion(useVersionId);
            ShowToast("当前版本：" + useVersionId);
        }
    } else if (!current) {
        gfx_.Text8(installedMode ? "在左侧选择一个已安装的版本，查看并编辑它的设置。"
                                 : "从左侧列表中选择版本，查看安装信息。",
                   nui::Rect{body.x, body.y + 4, body.w, 20}, theme_.textSoft, 10.5f);
    }
}

}  // namespace voxel::native
