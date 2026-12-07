#include "window.h"

#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace {
constexpr wchar_t kClassName[] = L"VoxelLauncherMainWindow";
}

MainWindow::~MainWindow() {
    if (brush_) {
        DeleteObject(brush_);
        brush_ = nullptr;
    }
}

bool MainWindow::Create(HINSTANCE inst, const wchar_t* title, int width, int height, COLORREF bg) {
    brush_ = CreateSolidBrush(bg);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::WndProcThunk;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = brush_;
    wc.lpszClassName = kClassName;
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) return false;

    // 居中显示：原来用 CW_USEDEFAULT，窗口会落在系统随便挑的位置。
    // 按主显示器的**工作区**（排除任务栏）居中，多屏时落在主屏上。
    int posX = CW_USEDEFAULT;
    int posY = CW_USEDEFAULT;
    RECT work{};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        const int workW = work.right - work.left;
        const int workH = work.bottom - work.top;
        posX = work.left + (workW - width) / 2;
        posY = work.top + (workH - height) / 2;
        // 窗口比工作区还大时至少保证左上角可见
        if (posX < work.left) posX = work.left;
        if (posY < work.top) posY = work.top;
    }

    // WS_EX_APPWINDOW：无边框窗口默认不进任务栏，显式要求有任务栏按钮
    // WS_THICKFRAME：让 DWM 提供圆角与投影。非客户区已在 WM_NCCALCSIZE 里
    // 全部去掉，所以不会显示系统边框，页面四边直接贴到窗口边缘。
    hwnd_ = CreateWindowExW(WS_EX_APPWINDOW,
                            kClassName, title,
                            WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN | WS_VISIBLE,
                            posX, posY, width, height,
                            nullptr, nullptr, inst, this);
    if (!hwnd_) return false;

    // 圆角/阴影交给系统，避免无边框窗口看起来像一块生硬的矩形
    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));

    return true;
}

void MainWindow::Show(int cmdShow) {
    // 旧版是启动即显示，不闪一下再亮；SW_SHOWDEFAULT 实测会先闪白
    ShowWindow(hwnd_, cmdShow == SW_SHOWDEFAULT ? SW_SHOWNORMAL : cmdShow);
    UpdateWindow(hwnd_);
}

void MainWindow::SetMinimumSize(int w, int h) {
    minW_ = w;
    minH_ = h;
}

void MainWindow::SetResizeHandler(ResizeHandler handler) {
    onResize_ = std::move(handler);
}

LRESULT CALLBACK MainWindow::WndProcThunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->Handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MainWindow::Handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lp);
            if (minW_ > 0 && minH_ > 0) {
                info->ptMinTrackSize.x = minW_;
                info->ptMinTrackSize.y = minH_;
            }
            return 0;
        }
        case WM_SIZE: {
            const int w = LOWORD(lp);
            const int h = HIWORD(lp);
            if (onResize_) onResize_(w, h);
            return 0;
        }
        case WM_NCCALCSIZE: {
            // 去掉全部非客户区：窗口矩形就是客户区，页面四边直接贴边，
            // 不会再出现系统按主题画出的白/黑边框。
            if (wp && (GetWindowLongPtrW(hwnd_, GWL_STYLE) & WS_THICKFRAME)) {
                // 最小化时窗口矩形不可靠，交给系统默认处理，
                // 否则会算出离谱的客户区尺寸（曾把页面撑到 3 万多像素高）。
                if (IsIconic(hwnd_)) break;
                if (IsZoomed(hwnd_)) {
                    // 最大化时窗口会比屏幕大出一圈，客户区收回到显示器工作区，
                    // 否则页面底部会被任务栏盖住。
                    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) {
                        params->rgrc[0] = mi.rcWork;
                        return 0;
                    }
                    break;
                }
                return 0;
            }
            break;
        }
        case WM_DESTROY: {
            PostQuitMessage(0);
            return 0;
        }
        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
