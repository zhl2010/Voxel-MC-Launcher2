// Voxel MC Launcher 2 —— Windows 原生界面宿主
//
// 与 main.cpp（WebView2 版）的区别：
// 1. 没有 WebView2，界面由 app/native 下的 Direct2D 立即模式代码绘制；
// 2. IPC 通道换成进程内的 LocalTransport，命令表 app/commands.cpp 原样复用；
// 3. 窗口仍是 MainWindow 的无边框窗口，通过子类化接管绘制与输入。
#include <windows.h>
#include <windowsx.h>
#include <dbghelp.h>
#include <objbase.h>
#include <mmsystem.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>

#include "app/bridge.h"
#include "app/native/json_util.h"
#include "app/native/local_transport.h"
#include "app/native/shell.h"
#include "app/window.h"
#include "launch/launch.h"

#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "winmm.lib")

namespace {

constexpr wchar_t kAppTitle[] = L"Voxel Launcher";
constexpr wchar_t kMutexName[] = L"VoxelMCLauncher2_Native_SingleInstance";

WNDPROC g_originalProc = nullptr;
voxel::native::Shell* g_shell = nullptr;
voxel::native::LocalTransport* g_transport = nullptr;
// L-1：系统最大化（Win+↑ / 双击标题栏）不能绕过 1240:800 比例锁。这里用“比例锁定的伪最大化”：
// 记录还原矩形，铺满目标显示器工作区内的最大等比矩形；再次触发或 SC_RESTORE 时还原。
bool g_aspectZoomed = false;
RECT g_aspectZoomRect{};

constexpr UINT_PTR kTickTimer = 1;

// 原生界面没有浏览器控制台，崩溃现场只能自己落到文件里
// （日志由 DebugLog 统一写入，--debug 时同一份内容还会带上时间戳镜像到控制台和 OutputDebugString）
void UiLog(const char* format, ...) {
    char buffer[4096]{};
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    voxel::native::DebugLog("%s", buffer);
}

// 诊断模式：--debug / -D / VOXEL_DEBUG=1，与 WebView 版的 --dev 对应
bool DebugModeRequested() {
    bool enabled = false;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--debug") == 0 || _wcsicmp(argv[i], L"-D") == 0) {
                enabled = true;
                break;
            }
        }
        LocalFree(argv);
    }
    wchar_t env[8]{};
    if (GetEnvironmentVariableW(L"VOXEL_DEBUG", env, 8)) {
        if (env[0] == L'1' || _wcsicmp(env, L"true") == 0 || _wcsicmp(env, L"on") == 0) {
            enabled = true;
        }
    }
    return enabled;
}

// 崩溃现场：完整 minidump 落到 %TEMP%\voxel-native-crash.dmp（可用 WinDbg / VS 打开定位调用栈）
void WriteCrashDump(EXCEPTION_POINTERS* info) {
    char temp[MAX_PATH]{};
    if (GetTempPathA(MAX_PATH, temp) == 0) return;
    char path[MAX_PATH]{};
    wsprintfA(path, "%svoxel-native-crash.dmp", temp);
    HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    MINIDUMP_EXCEPTION_INFORMATION exception{};
    exception.ThreadId = GetCurrentThreadId();
    exception.ExceptionPointers = info;
    exception.ClientPointers = FALSE;
    const BOOL ok =
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpWithDataSegs,
                          info ? &exception : nullptr, nullptr, nullptr);
    CloseHandle(file);
    if (ok) {
        UiLog("CRASH dump written: %s", path);
    } else {
        UiLog("CRASH dump failed: error=%lu", GetLastError());
        DeleteFileA(path);
    }
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info) {
    voxel::native::DebugLog("CRASH code=0x%08lX address=%p",
                            info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0,
                            info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionAddress
                                                          : nullptr);
    WriteCrashDump(info);
    return EXCEPTION_EXECUTE_HANDLER;
}

// 启动器窗口锁定 1240:800 的宽高比：无论拖动边框还是设置里的「显示大小」，窗口都按比例缩放
constexpr double kLockedAspect = 1240.0 / 800.0;
RECT g_aspectRestoreRect{};

void ToggleAspectLockedZoom(HWND hwnd) {
    if (!hwnd) return;
    if (g_aspectZoomed) {
        g_aspectZoomed = false;
        SetWindowPos(hwnd, nullptr, g_aspectRestoreRect.left, g_aspectRestoreRect.top,
                     g_aspectRestoreRect.right - g_aspectRestoreRect.left,
                     g_aspectRestoreRect.bottom - g_aspectRestoreRect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    if (IsIconic(hwnd) || IsZoomed(hwnd)) return;
    RECT current{};
    if (!GetWindowRect(hwnd, &current)) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
    const RECT work = mi.rcWork;
    const int workW = std::max(1L, work.right - work.left);
    const int workH = std::max(1L, work.bottom - work.top);
    double w = static_cast<double>(workW);
    double h = w / kLockedAspect;
    if (h > static_cast<double>(workH)) {
        h = static_cast<double>(workH);
        w = h * kLockedAspect;
    }
    const int targetW = std::max(1, static_cast<int>(std::lround(w)));
    const int targetH = std::max(1, static_cast<int>(std::lround(h)));
    RECT target{work.left + (workW - targetW) / 2, work.top + (workH - targetH) / 2,
                work.left + (workW - targetW) / 2 + targetW, work.top + (workH - targetH) / 2 + targetH};
    g_aspectRestoreRect = current;
    g_aspectZoomRect = target;
    g_aspectZoomed = true;
    SetWindowPos(hwnd, nullptr, target.left, target.top, targetW, targetH, SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK UiProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_NCHITTEST: {
            if (IsZoomed(hwnd) || !(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME)) break;
            RECT rc{};
            GetWindowRect(hwnd, &rc);
            const int x = GET_X_LPARAM(lparam) - rc.left;
            const int y = GET_Y_LPARAM(lparam) - rc.top;
            const int w = rc.right - rc.left;
            const int h = rc.bottom - rc.top;
            constexpr int border = 6;
            const bool left = x < border, right = x >= w - border;
            const bool top = y < border, bottom = y >= h - border;
            if (top && left) return HTTOPLEFT;
            if (top && right) return HTTOPRIGHT;
            if (bottom && left) return HTBOTTOMLEFT;
            if (bottom && right) return HTBOTTOMRIGHT;
            if (left) return HTLEFT;
            if (right) return HTRIGHT;
            if (top) return HTTOP;
            if (bottom) return HTBOTTOM;
            break;
        }
        case WM_SIZING: {
            if (IsZoomed(hwnd)) break;
            RECT* rc = reinterpret_cast<RECT*>(lparam);
            const int proposedW = std::max(1L, rc->right - rc->left);
            const int proposedH = std::max(1L, rc->bottom - rc->top);
            const UINT edge = static_cast<UINT>(wparam);
            const bool horizontal = edge == WMSZ_LEFT || edge == WMSZ_RIGHT;
            const bool vertical = edge == WMSZ_TOP || edge == WMSZ_BOTTOM;
            bool driveByWidth = horizontal;
            if (!horizontal && !vertical) {
                const double devW = std::fabs(static_cast<double>(proposedW) / kLockedAspect - proposedH);
                const double devH = std::fabs(static_cast<double>(proposedW) - proposedH * kLockedAspect);
                driveByWidth = devW * kLockedAspect >= devH;
            }
            int targetW = proposedW;
            int targetH = proposedH;
            if (driveByWidth) targetH = static_cast<int>(std::lround(proposedW / kLockedAspect));
            else targetW = static_cast<int>(std::lround(proposedH * kLockedAspect));
            const bool leftEdge = edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT;
            const bool topEdge = edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT;
            if (leftEdge) rc->left = rc->right - targetW; else rc->right = rc->left + targetW;
            if (topEdge) rc->top = rc->bottom - targetH; else rc->bottom = rc->top + targetH;
            return TRUE;
        }
        case WM_ACTIVATE:
            // 失焦/重新获得焦点立即同步壁纸时钟并重绘，不等下一次定时器；最小化时 WM_PAINT 可能被系统抑制
            if (g_shell) g_shell->OnWindowActivationChanged();
            break;
        case WM_SYSCOMMAND: {
            const UINT command = static_cast<UINT>(wparam) & 0xFFF0u;
            if (command == SC_MAXIMIZE) {
                ToggleAspectLockedZoom(hwnd);
                return 0;
            }
            if (command == SC_RESTORE && g_aspectZoomed) {
                ToggleAspectLockedZoom(hwnd);
                return 0;
            }
            break;
        }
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
            if (g_shell && (wparam == SIZE_MINIMIZED || wparam == SIZE_RESTORED || wparam == SIZE_MAXIMIZED)) {
                // 最小化不重绘也要冻结时钟；还原首帧从当前时刻继续，不补算最小化期间的时长
                g_shell->OnWindowActivationChanged();
            }
            if (g_aspectZoomed && wparam != SIZE_MINIMIZED) {
                // 用户拖动边框、切换全屏或程序缩放改变了伪最大化尺寸 → 退出伪最大化状态
                RECT now{};
                if (GetWindowRect(hwnd, &now) &&
                    (now.left != g_aspectZoomRect.left || now.top != g_aspectZoomRect.top ||
                     now.right != g_aspectZoomRect.right || now.bottom != g_aspectZoomRect.bottom)) {
                    g_aspectZoomed = false;
                }
            }
            break;
        case WM_DPICHANGED: {
            const RECT* target = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(hwnd, nullptr, target->left, target->top, target->right - target->left,
                         target->bottom - target->top, SWP_NOZORDER | SWP_NOACTIVATE);
            // DPI 变化后按真实客户区大小同步尺寸（窗口矩形含边框，不要直接用 target 宽高）
            if (g_shell) {
                RECT client{0, 0, 0, 0};
                GetClientRect(hwnd, &client);
                g_shell->Resize(client.right - client.left, client.bottom - client.top);
            }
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

    // 诊断模式：--debug 或 VOXEL_DEBUG=1。界面角落显示 DEBUG 胶囊，F12 开关调试叠层（帧耗时 / 页签 / 各页条数 / DPI）
    const bool debugRequested = DebugModeRequested();
    voxel::native::DebugLogSetEnabled(debugRequested);
    if (debugRequested && !AttachConsole(ATTACH_PARENT_PROCESS)) {
        // 从资源管理器双击启动时没有控制台可挂：自己开一个，日志落在新窗口里
        if (AllocConsole()) {
            SetConsoleOutputCP(CP_UTF8);
            FILE* out = nullptr;
            freopen_s(&out, "CONOUT$", "w", stdout);
            freopen_s(&out, "CONOUT$", "w", stderr);
            SetConsoleTitleW(L"Voxel Launcher - Debug");
        }
    }
    UiLog("---- app start ----");

    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(nullptr, kAppTitle)) {
            ShowWindow(existing, SW_RESTORE);
            SetForegroundWindow(existing);
        }
        CloseHandle(mutex);
        if (debugRequested) {
            // 诊断版和常驻实例共用单实例：抢不到互斥量就退出，并提示怎么切过去
            voxel::native::DebugLog("single instance mutex busy: another launcher is running in this session");
            MessageBoxW(nullptr,
                        L"已有另一个 Voxel Launcher（WebView 版或原生版）在运行。\n"
                        L"诊断模式需要独占单实例：请先退出它再启动诊断版。",
                        L"Voxel Launcher - Debug", MB_ICONINFORMATION);
        }
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        MessageBoxW(nullptr, L"COM 初始化失败，启动器无法运行。", kAppTitle, MB_ICONERROR);
        return 1;
    }
    // 把系统定时器精度提高到 1ms：否则 Windows 默认 15.6ms 粒度会把 33ms 重绘定时器取整成 46.9ms
    // （约 21fps），导致动态壁纸、玻璃模糊和 CPU/GPU 折线图看起来发卡、帧间隔抖动。
    timeBeginPeriod(1);

    MainWindow window;
    if (!window.Create(hInstance, kAppTitle, 1240, 800, RGB(0x08, 0x09, 0x09))) {
        MessageBoxW(nullptr, L"主窗口创建失败。", kAppTitle, MB_ICONERROR);
        CoUninitialize();
        return 2;
    }
    window.SetMinimumSize(1020, 658);
    window.Show(nCmdShow);

    // 子类化：MainWindow 负责无边框/客户区计算，这里接管绘制与输入
    g_originalProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(window.Handle(), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&UiProc)));

    auto bridge = std::make_shared<Bridge>();
    voxel::native::LocalTransport transport(window.Handle());
    g_transport = &transport;
    bridge->Attach(&transport);

    voxel::native::Shell shell(window.Handle(), bridge, &transport);
    shell.SetDebugMode(debugRequested);
    g_shell = &shell;
    window.SetResizeHandler([](int, int) { /* Resize 已由 WM_SIZE 处理 */ });
    RECT rc{};
    GetClientRect(window.Handle(), &rc);
    shell.Resize(rc.right - rc.left, rc.bottom - rc.top);
    shell.Start();
    SetTimer(window.Handle(), kTickTimer, 1000, nullptr);
    InvalidateRect(window.Handle(), nullptr, FALSE);
    if (debugRequested) {
        voxel::native::DebugLog("debug mode on: --debug / VOXEL_DEBUG=1");
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(window.Handle(), kTickTimer);
    UiLog("---- message loop end wParam=%d ----", static_cast<int>(msg.wParam));

    // 关窗口顺序：先通知所有下载/校验/安装和启动中会话取消，再等待 Bridge worker 短暂收尾。
    // 已进入运行态的游戏进程保持独立继续运行；启动器自身由 ExitProcess 立即结束，
    // 不留下监控游戏的分离线程或卡在网络 I/O 的后台线程，任务管理器里不会残留进程。
    shell.Shutdown();
    voxel::Launcher::Instance().Shutdown();
    bridge->Detach();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    timeEndPeriod(1);
    ExitProcess(static_cast<UINT>(msg.wParam));
    return static_cast<int>(msg.wParam);
}
