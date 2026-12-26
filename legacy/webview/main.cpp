// Voxel MC Launcher 2 —— Windows 宿主入口
//
// 设计要点：
// 1. 进程级 DPI 感知用 PER_MONITOR_AWARE_V2，和旧 Electron 版一致，
//    避免 125%/150% 缩放下界面发虚。
// 2. WebView2 必须在 STA（单线程套间）线程创建，所以 CoInitializeEx 用
//    COINIT_APARTMENTTHREADED，且初始化期间的异步回调依赖主线程消息泵。
// 3. 单实例：用命名互斥体。多开会让两个进程同时写 VOXEL 配置而互相踩踏。
// 4. 命令表与平台无关，见 app/commands.cpp；这里只负责窗口与 WebView2 生命周期。

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include "../../app/bridge.h"
#include "app/bridge_win.h"
#include "../../app/commands.h"
#include "app/webview.h"
#include "../../app/window.h"
#include "../../launch/launch.h"

#pragma comment(lib, "shell32.lib")

namespace {

constexpr wchar_t kAppTitle[] = L"Voxel Launcher";
constexpr wchar_t kMutexName[] = L"VoxelMCLauncher2_SingleInstance";
constexpr wchar_t kVirtualHost[] = L"voxel.local";

// 前端目录：可执行文件同级的 src/；开发期退回到源码树里的 src/
std::wstring ResolveSrcDir() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);

    std::wstring dir = exePath;
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir.resize(slash);

    const std::wstring candidates[] = {
        dir + L"\\src",           // 打包后：exe 同级
        dir + L"\\..\\src",       // 开发期：native/<配置>/ 的上一级
        dir + L"\\..\\..\\src",   // 开发期：native/build/ 往上两级
        dir + L"\\..\\..\\..\\src",
    };
    for (const auto& c : candidates) {
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) return c;
    }
    return candidates[0];
}

// 把 WebView2 的失败码翻译成一条能照着做的建议。
const wchar_t* HrHint(HRESULT hr) {
    if (hr == HRESULT_FROM_WIN32(ERROR_BUSY)) {
        return L"WebView2 的浏览器进程被占用，或用户数据目录已损坏。\n"
               L"请先关闭其它启动器窗口；仍然失败就删除目录\n"
               L"%LOCALAPPDATA%\\Voxel-Launcher2\\WebView2 后重试。";
    }
    if (hr == E_UNEXPECTED) {
        return L"WebView2 运行时内部故障（能读到版本号，但浏览器进程起不来）。\n"
               L"请修复或重新安装 Microsoft Edge WebView2 Runtime。";
    }
    if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) ||
        hr == HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)) {
        return L"未找到 Microsoft Edge WebView2 Runtime，请先安装后重试\n"
               L"（Win10 1803+ 通常已自带，可从微软官网下载 Evergreen 安装包）。";
    }
    return L"启动器依赖 Microsoft Edge WebView2 Runtime。\n"
           L"请尝试重新安装该运行时后再启动。";
}

// 探测系统里有没有装 WebView2 运行时。
bool ProbeWebView2Runtime(std::wstring* version) {
    LPWSTR text = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &text);
    bool ok = SUCCEEDED(hr) && text && text[0] != L'\0';
    if (ok && version) *version = text;
    if (text) CoTaskMemFree(text);
    return ok;
}

// 缺少运行时时给出的引导。
void OfferRuntimeInstall(HWND owner, const wchar_t* reason) {
    const wchar_t* kUrl = L"https://developer.microsoft.com/microsoft-edge/webview2/";
    wchar_t text[1200]{};
    swprintf_s(text,
               L"%s\n\n"
               L"这个启动器需要 Microsoft Edge WebView2 Runtime 才能显示界面。\n"
               L"Windows 10 1803 及以后通常已经自带；没装的机器请按下面操作：\n\n"
               L"1. 点【是】，在打开的页面里下载「Evergreen Standalone Installer」（x64，约 150 MB）\n"
               L"2. 运行下载好的安装包，装完重新打开启动器\n\n"
               L"提示：如果系统显示「已安装」但启动器仍打不开，请改用 Standalone Installer\n"
               L"修复安装（那个 1.9 MB 的 bootstrapper 只会检查版本号，不会修复）。\n\n"
               L"是否现在打开下载页面？",
               reason);

    const int choice = MessageBoxW(owner, text, kAppTitle, MB_YESNO | MB_ICONWARNING);
    if (choice == IDYES) {
        ShellExecuteW(nullptr, L"open", kUrl, nullptr, nullptr, SW_SHOWNORMAL);
    }
}

// Windows 宿主：窗口 / 缩放 / 系统对话框。
class WinHost : public voxel::app::Host {
  public:
    WinHost(MainWindow& window, WebViewHost& webview) : window_(window), webview_(webview) {}

    voxel::platform::WindowHandle Window() override { return window_.Handle(); }
    const char* Platform() const override { return "win32"; }
    const char* Arch() const override {
#ifdef _WIN64
        return "x64";
#else
        return "x86";
#endif
    }

    void ApplyZoom(int percent) override {
        if (!webview_.Controller()) return;
        const int clamped = percent < 50 ? 50 : (percent > 200 ? 200 : percent);
        webview_.Controller()->put_ZoomFactor(static_cast<double>(clamped) / 100.0);
    }

    void Minimize() override { ShowWindow(window_.Handle(), SW_MINIMIZE); }

    bool ToggleMaximize() override {
        HWND h = window_.Handle();
        ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
        return IsZoomed(h) != 0;
    }

    void Close() override { PostMessageW(window_.Handle(), WM_CLOSE, 0, 0); }

    bool ToggleFullscreen() override {
        HWND h = window_.Handle();
        const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
        if (!fullscreen_) {
            GetWindowRect(h, &windowedRect_);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            // 全屏时摘掉可调边框：否则非客户区的尺寸边框会让画面铺不满显示器
            SetWindowLongPtrW(h, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_THICKFRAME));
            SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOZORDER | SWP_FRAMECHANGED);
            fullscreen_ = true;
        } else {
            SetWindowLongPtrW(h, GWL_STYLE, style | WS_THICKFRAME);
            SetWindowPos(h, nullptr, windowedRect_.left, windowedRect_.top,
                         windowedRect_.right - windowedRect_.left,
                         windowedRect_.bottom - windowedRect_.top,
                         SWP_NOZORDER | SWP_FRAMECHANGED);
            fullscreen_ = false;
        }
        return fullscreen_;
    }

    void BeginDrag(int, double, double) override {
        // 无边框窗口没有标准非客户区，直接把这次按下转成标题栏拖动
        HWND h = window_.Handle();
        ReleaseCapture();
        SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }

    void OpenUrl(const std::wstring& url) override {
        ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void OpenDirectory(const std::wstring& path) override {
        ShellExecuteW(nullptr, L"explore", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

  private:
    MainWindow& window_;
    WebViewHost& webview_;
    bool fullscreen_ = false;
    RECT windowedRect_{};
};

}  // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow) {
    // 开发模式：--dev 或 VOXEL_DEV=1。前端从 src/ 直接加载，保存即刷新。
    bool devMode = false;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i < argc; ++i) {
                if (_wcsicmp(argv[i], L"--dev") == 0) devMode = true;
            }
            LocalFree(argv);
        }
        wchar_t env[8]{};
        if (GetEnvironmentVariableW(L"VOXEL_DEV", env, 8) > 0 && env[0] == L'1') devMode = true;
    }

    // 单实例保护
    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(nullptr, kAppTitle);
        if (existing) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        MessageBoxW(nullptr, L"COM 初始化失败，启动器无法运行。", kAppTitle, MB_ICONERROR);
        return 1;
    }

    MainWindow window;
    // 尺寸对齐旧版：1240x800，最小 1020x680；底色 #07110c
    if (!window.Create(hInstance, kAppTitle, 1240, 800, RGB(0x07, 0x11, 0x0c))) {
        MessageBoxW(nullptr, L"主窗口创建失败。", kAppTitle, MB_ICONERROR);
        CoUninitialize();
        return 2;
    }
    window.SetMinimumSize(1020, 680);

    // 先探测运行时再显示窗口：缺运行时是"没装组件"，不该让用户先看到一个空壳窗口。
    std::wstring runtimeVersion;
    if (!ProbeWebView2Runtime(&runtimeVersion)) {
        OfferRuntimeInstall(nullptr, L"未检测到 Microsoft Edge WebView2 Runtime。");
        DestroyWindow(window.Handle());
        CoUninitialize();
        if (mutex) CloseHandle(mutex);
        return 4;
    }

    window.Show(nCmdShow);

    WebViewHost webview;
    const std::wstring srcDir = ResolveSrcDir();
    const std::wstring startUrl = L"https://" + std::wstring(kVirtualHost) + L"/index.html";

    bool ok = webview.Create(window.Handle(), srcDir, kVirtualHost, startUrl, devMode);
    if (!ok) {
        const HRESULT errorCode = webview.LastError();
        const bool runtimeBroken =
            errorCode == E_UNEXPECTED || errorCode == HRESULT_FROM_WIN32(ERROR_BUSY);
        if (runtimeBroken) {
            wchar_t reason[320]{};
            swprintf_s(reason,
                       L"WebView2 运行时异常（错误码 0x%08lX，阶段：%s）。\n"
                       L"检测到已安装版本 %s，但浏览器进程无法启动。",
                       static_cast<unsigned long>(errorCode),
                       webview.LastStage().empty() ? L"未知" : webview.LastStage().c_str(),
                       runtimeVersion.empty() ? L"未知" : runtimeVersion.c_str());
            OfferRuntimeInstall(window.Handle(), reason);
        } else {
            wchar_t detail[640]{};
            swprintf_s(detail,
                       L"WebView2 初始化失败。\n\n"
                       L"阶段：%s\n"
                       L"错误码：0x%08lX\n\n"
                       L"%s",
                       webview.LastStage().empty() ? L"未知" : webview.LastStage().c_str(),
                       static_cast<unsigned long>(errorCode), HrHint(errorCode));
            MessageBoxW(window.Handle(), detail, kAppTitle, MB_ICONERROR);
        }
        DestroyWindow(window.Handle());
        CoUninitialize();
        if (mutex) CloseHandle(mutex);
        return runtimeBroken ? 5 : 3;
    }

    // 窗口尺寸变化时同步 WebView2 的边界，避免拖拽缩放时画面留白
    window.SetResizeHandler([&webview](int, int) { webview.Resize(); });
    webview.Resize();

    // ---------------------- IPC 桥与命令表 ----------------------
    auto bridge = std::make_shared<Bridge>();
    WebViewTransport transport(webview.Core(), bridge.get(), srcDir);
    if (!transport.Attach()) {
        MessageBoxW(window.Handle(), L"IPC 桥挂载失败。", kAppTitle, MB_ICONERROR);
    }
    bridge->Attach(&transport);

    WinHost host(window, webview);
    voxel::app::Commands commands(bridge, host);
    commands.Register();
    // 启动时把已保存的缩放值应用上，否则重开启动器会回到 100%
    host.ApplyZoom(commands.Settings().value("uiScale", 100));

    // 主消息循环
    MSG msg{};
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    // 先停游戏进程，再拆桥：否则工作线程还会往已销毁的 WebView2 上投消息
    voxel::Launcher::Instance().Shutdown();
    bridge->Detach();
    transport.Detach();
    webview.Shutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return static_cast<int>(msg.wParam);
}
