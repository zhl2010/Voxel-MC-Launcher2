// Gfx 液态玻璃真模糊端到端离线回归（不依赖桌面自动化）：
// 真实走 Gfx::BeginGlassCapture → 背景绘制 → CPU 模糊 → 上传底图 →
// EnableGlassBackdrop 后由 Fill 自动铺底 → EndDraw，再从本测试窗口读回像素验证：
//   1) 离屏抓取/模糊/上传成功；2) 方框内背景被真实模糊（高频条纹对比度大幅下降）；
//   3) 方框外背景仍然清晰；4) 后画的不透明图标/按钮保持原色锐利；5) 统计整帧耗时。
// 输出 build\glass_gfx_test.bmp 供人工查看。
#include "nui.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace nui;

namespace {
int g_failed = 0;
void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", what);
    if (!ok) ++g_failed;
}

void DrawBackground(Gfx& g, int W, int H) {
    // 暮色渐变底 + 细密高对比竖条 + 橙色横带与落日圆：直观看出哪里被模糊、哪里仍然清晰
    for (int y = 0; y < H; y += 4) {
        const float t = static_cast<float>(y) / static_cast<float>(H);
        g.Fill(Rect{0, static_cast<float>(y), static_cast<float>(W), 4},
               Color{0.06f + 0.25f * t, 0.10f + 0.10f * t, 0.30f + 0.20f * (1 - t), 1});
    }
    for (int x = 0; x < W; x += 12) {
        g.Fill(Rect{static_cast<float>(x), 0, 6, static_cast<float>(H)}, Color{0.08f, 0.82f, 0.96f, 1});
    }
    g.Fill(Rect{0, 96, static_cast<float>(W), 42}, Color{1.0f, 0.56f, 0.20f, 1});
    g.FillCircle(1040, 160, 78, Color{1.0f, 0.88f, 0.55f, 1});
}

struct Pixels {
    int w = 0, h = 0;
    std::vector<unsigned char> bgra;  // top-down BGRA
};

Pixels CaptureClient(HWND hwnd, int w, int h) {
    Pixels out;
    out.w = w; out.h = h; out.bgra.assign(static_cast<size_t>(w) * h * 4, 0);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(hwnd);
    HDC mem = CreateCompatibleDC(screen);
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    // DWM 下的 Direct2D 窗口用 PW_RENDERFULLCONTENT 抓取；失败再退回屏幕位块传输
    BOOL ok = PrintWindow(hwnd, mem, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    if (bits) {
        bool nonBlack = false;
        if (ok) {
            const unsigned char* p = static_cast<const unsigned char*>(bits);
            for (size_t i = 0; i < static_cast<size_t>(w) * h * 4; i += 4) if (p[i] | p[i + 1] | p[i + 2]) { nonBlack = true; break; }
        }
        if (!nonBlack) BitBlt(mem, 0, 0, w, h, screen, 0, 0, SRCCOPY);
        GdiFlush();
        std::memcpy(out.bgra.data(), bits, out.bgra.size());
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(hwnd, screen);
    return out;
}

double Luma(const unsigned char* p) { return 0.114 * p[0] + 0.587 * p[1] + 0.299 * p[2]; }

struct Stats { double lo = 1e9, hi = -1e9, mean = 0; };
Stats RegionStats(const Pixels& px, int x0, int y0, int x1, int y1) {
    Stats s; double sum = 0; int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const double v = Luma(&px.bgra[(static_cast<size_t>(y) * px.w + x) * 4]);
            s.lo = std::min(s.lo, v); s.hi = std::max(s.hi, v); sum += v; ++n;
        }
    s.mean = n ? sum / n : 0;
    return s;
}

bool SaveBmp(const Pixels& px, const char* path) {
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih); ih.biWidth = px.w; ih.biHeight = -px.h; ih.biPlanes = 1; ih.biBitCount = 32;
    ih.biCompression = BI_RGB; ih.biSizeImage = static_cast<DWORD>(px.bgra.size());
    fh.bfType = 0x4d42; fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + ih.biSizeImage;
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;
    fwrite(&fh, sizeof(fh), 1, f); fwrite(&ih, sizeof(ih), 1, f); fwrite(px.bgra.data(), 1, px.bgra.size(), f);
    fclose(f);
    return true;
}

const Color kTint{0.10f, 0.08f, 0.14f, 0.55f};

// 与 Shell::Paint 的玻璃路径一致的合成：先把背景画进离屏模糊底图，再在主目标画清晰背景，
// 开启玻璃拦截后画半透明玻璃方框与不透明的前景内容。
bool PaintGlassFrame(Gfx& g, int W, int H, int blurPx, double& blurMs) {
    g.Begin();
    g.DisableGlassBackdrop();
    const auto t0 = std::chrono::steady_clock::now();
    bool captured = g.BeginGlassCapture();
    if (captured) {
        DrawBackground(g, W, H);
        captured = g.EndGlassCapture(blurPx);
    }
    const auto t1 = std::chrono::steady_clock::now();
    blurMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    DrawBackground(g, W, H);
    if (captured) g.EnableGlassBackdrop(static_cast<float>(W), static_cast<float>(H), kTint);
    // 玻璃方框（半透明深色染色）——应看到背后被模糊的条纹
    g.Fill(Rect{120, 120, 520, 360}, kTint);
    // 同一个玻璃方框内后画的不透明图标与按钮：必须保持锐利原色
    g.Fill(Rect{330, 250, 48, 48}, Color{0.96f, 0.98f, 1.0f, 1.0f});
    g.Fill(Rect{520, 250, 84, 36}, Color{0.90f, 0.25f, 0.20f, 1.0f});
    g.End();
    return captured;
}
}  // namespace

int main() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VoxelGlassBlurTestWindow";
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    RegisterClassW(&wc);
    const int W = 1280, H = 800;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Voxel glass blur offline test", WS_POPUP | WS_VISIBLE,
                                10, 10, W, H, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { std::printf("[FAIL] CreateWindow failed %lu\n", GetLastError()); return 1; }
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    Gfx g;
    if (!g.Init(hwnd)) { std::printf("[FAIL] Gfx::Init failed\n"); return 1; }
    g.SetDpi(96.0f);
    g.SetUiScale(1.0f);
    g.Resize(W, H);

    double blurMs = 0;
    bool firstCaptured = PaintGlassFrame(g, W, H, 28, blurMs);
    Check(firstCaptured, "BeginGlassCapture/EndGlassCapture succeeded on WIC software target");
    Check(g.GlassBackdropActive(), "blurred backdrop bitmap was created and enabled");
    Sleep(60);
    const Pixels px = CaptureClient(hwnd, W, H);
    if (!SaveBmp(px, "build\\glass_gfx_test.bmp")) std::printf("  (warning: could not save bmp)\n");

    const Stats outside = RegionStats(px, 30, 200, 100, 230);
    const Stats inside = RegionStats(px, 410, 300, 490, 330);
    const double rangeOut = outside.hi - outside.lo;
    const double rangeIn = inside.hi - inside.lo;
    std::printf("  outside glass stripes: mean=%.1f range=%.1f\n", outside.mean, rangeOut);
    std::printf("  inside  glass stripes: mean=%.1f range=%.1f  (attenuation %.1fx)\n", inside.mean, rangeIn, rangeIn > 0 ? rangeOut / rangeIn : 0.0);
    Check(rangeOut > 110.0, "background outside glass stays sharp (strong stripe contrast)");
    Check(inside.mean > 30.0 && rangeIn < rangeOut * 0.12, "inside glass shows blurred backdrop with high-frequency contrast greatly reduced");
    // 不透明图标/按钮像素保持原色（锐利前景）
    auto channelMean = [&](int x0, int y0, int x1, int y1, int ch) {
        double s = 0; int n = 0;
        for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) { s += px.bgra[(static_cast<size_t>(y) * px.w + x) * 4 + ch]; ++n; }
        return s / n;
    };
    const double iconB = channelMean(340, 260, 366, 286, 0), iconG = channelMean(340, 260, 366, 286, 1), iconR = channelMean(340, 260, 366, 286, 2);
    const double btnR = channelMean(535, 260, 585, 278, 2), btnG = channelMean(535, 260, 585, 278, 1), btnB = channelMean(535, 260, 585, 278, 0);
    std::printf("  crisp icon over glass:  RGB=(%.0f, %.0f, %.0f)\n", iconR, iconG, iconB);
    std::printf("  crisp button over glass: RGB=(%.0f, %.0f, %.0f)\n", btnR, btnG, btnB);
    Check(iconR > 244 && iconG > 248 && iconB > 250, "opaque icon drawn over glass stays crisp near-white");
    Check(btnR > 225 && btnG > 52 && btnG < 78 && btnB > 38 && btnB < 66, "opaque button drawn over glass keeps original red");

    // 热身后的耗时（每帧都完整重抓背景并重新模糊）
    blurMs = 0;
    double best = 1e9, worst = 0, sum = 0;
    const int frames = 20;
    for (int i = 0; i < frames; ++i) {
        double ms = 0;
        PaintGlassFrame(g, W, H, 28, ms);
        best = std::min(best, ms); worst = std::max(worst, ms); sum += ms;
    }
    std::printf("  1280x800 blur strength 28px: capture+CPU blur+upload avg=%.2f ms  min=%.2f  max=%.2f  (20 frames)\n", sum / frames, best, worst);
    Check(sum / frames < 33.0, "capture+blur+upload average fits a 30fps frame budget");

    g.Shutdown();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    std::printf("%s\n", g_failed == 0 ? "ALL GLASS GFX TESTS PASSED" : "SOME GLASS GFX TESTS FAILED");
    return g_failed == 0 ? 0 : 1;
}
