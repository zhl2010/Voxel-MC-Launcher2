// Voxel MC Launcher 2 —— Windows 原生界面宿主
//
// 与 main.cpp（WebView2 版）的区别：
// 1. 没有 WebView2，界面由 app/native 下的 Direct2D 立即模式代码绘制；
// 2. IPC 通道换成进程内的 LocalTransport，命令表 app/commands.cpp 原样复用；
// 3. 窗口仍是 MainWindow 的无边框窗口，通过子类化接管绘制与输入。
#include <windows.h>
#include <objbase.h>

#include <cstdarg>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>

#include "app/bridge.h"
#include "app/native/local_transport.h"
#include "app/native/shell.h"
#include "app/window.h"
#include "launch/launch.h"

namespace {

constexpr wchar_t kAppTitle[] = L"Voxel Launcher";
constexpr wchar_t kMutexName[] = L"VoxelMCLauncher2_Native_SingleInstance";

WNDPROC g_originalProc = nullptr;
voxel::native::Shell* g_shell = nullptr;
voxel::native::LocalTransport* g_transport = nullptr;

constexpr UINT_PTR kTickTimer = 1;

// 原生界面没有浏览器控制台，崩溃现场只能自己落到文件里
void UiLog(const char* format, ...) {
    char path[MAX_PATH]{};
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, "voxel-native.log");
    FILE* file = nullptr;
    if (fopen_s(&file, path, "a") != 0 || !file) return;
    va_list args;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fputc('\n', file);
    fclose(file);
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info) {
    UiLog("CRASH code=0x%08lX address=%p",
          info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0,
          info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionAddress : nullptr);
    return EXCEPTION_EXECUTE_HANDLER;
}

LRESULT CALLBACK UiProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_PAINT:
            if (g_shell) {
                try {
                    g_shell->Paint();
                } catch (const std::exception& error) {
                    UiLog("EXCEPTION in Paint: %s", error.what());
                } catch (...) {
                    UiLog("EXCEPTION in Paint: unknown");
                }
            } else {
                PAINTSTRUCT ps{};
                BeginPaint(hwnd, &ps);
                EndPaint(hwnd, &ps);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (g_shell && wparam != SIZE_MINIMIZED) {
                g_shell->Resize(LOWORD(lparam), HIWORD(lparam));
            }
            break;
        case WM_DPICHANGED: {
            const RECT* target = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(hwnd, nullptr, target->left, target->top, target->right - target->left,
                         target->bottom - target->top, SWP_NOZORDER | SWP_NOACTIVATE);
            if (g_shell) g_shell->Resize(target->right - target->left, target->bottom - target->top);
            return 0;
        }
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MOUSEWHEEL:
            if (g_shell) {
                try {
                    g_shell->Mouse(message, wparam, lparam);
                } catch (const std::exception& error) {
                    UiLog("EXCEPTION in Mouse: %s", error.what());
                } catch (...) {
                    UiLog("EXCEPTION in Mouse: unknown");
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (g_shell) {
                try {
                    g_shell->Key(message, wparam, lparam);
                } catch (const std::exception& error) {
                    UiLog("EXCEPTION in Key: %s", error.what());
                } catch (...) {
                    UiLog("EXCEPTION in Key: unknown");
                }
            }
            return 0;
        case WM_CHAR: {
            const wchar_t ch = static_cast<wchar_t>(wparam);
            if (g_shell && (ch >= 32 || ch == L'\t')) {
                g_shell->Characters(std::wstring(1, ch));
            }
            return 0;
        }
        case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION:
            if (g_shell) g_shell->Ime(message, wparam, lparam);
            return 0;
        case WM_TIMER:
            if (wparam == kTickTimer && g_shell) {
                try {
                    g_shell->Tick();
                } catch (const std::exception& error) {
                    UiLog("EXCEPTION in Tick: %s", error.what());
                } catch (...) {
                    UiLog("EXCEPTION in Tick: unknown");
                }
            }
            return 0;
        default:
            break;
    }

    if (message == voxel::native::LocalTransport::kWakeMessage) {
        if (g_transport) {
            try {
                g_transport->Drain();
            } catch (const std::exception& error) {
                UiLog("EXCEPTION in Drain: %s", error.what());
            } catch (...) {
                UiLog("EXCEPTION in Drain: unknown");
            }
        }
        return 0;
    }
    if (g_originalProc) return CallWindowProcW(g_originalProc, hwnd, message, wparam, lparam);
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int nCmdShow) {
    SetUnhandledExceptionFilter(&CrashFilter);
    UiLog("---- app start ----");

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(nullptr, kAppTitle)) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(mutex);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        MessageBoxW(nullptr, L"COM 初始化失败，启动器无法运行。", kAppTitle, MB_ICONERROR);
        return 1;
    }

    MainWindow window;
    if (!window.Create(hInstance, kAppTitle, 1240, 800, RGB(0x08, 0x09, 0x09))) {
        MessageBoxW(nullptr, L"主窗口创建失败。", kAppTitle, MB_ICONERROR);
        CoUninitialize();
        return 2;
    }
    window.SetMinimumSize(1020, 680);
    window.Show(nCmdShow);

    // 子类化：MainWindow 负责无边框/客户区计算，这里接管绘制与输入
    g_originalProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(window.Handle(), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&UiProc)));

    auto bridge = std::make_shared<Bridge>();
    voxel::native::LocalTransport transport(window.Handle());
    g_transport = &transport;
    bridge->Attach(&transport);

    voxel::native::Shell shell(window.Handle(), bridge, &transport);
    g_shell = &shell;
    window.SetResizeHandler([](int, int) { /* Resize 已由 WM_SIZE 处理 */ });
    RECT rc{};
    GetClientRect(window.Handle(), &rc);
    shell.Resize(rc.right - rc.left, rc.bottom - rc.top);
    shell.Start();
    SetTimer(window.Handle(), kTickTimer, 1000, nullptr);
    InvalidateRect(window.Handle(), nullptr, FALSE);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(window.Handle(), kTickTimer);
    UiLog("---- message loop end wParam=%d ----", static_cast<int>(msg.wParam));
    voxel::Launcher::Instance().Shutdown();
    shell.Shutdown();
    g_shell = nullptr;
    bridge->Detach();
    transport.Detach();
    g_transport = nullptr;
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return static_cast<int>(msg.wParam);
}
