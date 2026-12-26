// 液态玻璃真模糊 CPU 核心回归：常量保持、对称性、能量守恒、强度单调、低分辨率耗时。
// 构建示例：
//   cl /nologo /std:c++20 /utf-8 /EHsc /O2 /Iapp\native tools\glass_blur_test.cpp /Fe:build\glass_blur_test.exe
#include "glass_blur.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
int g_failed = 0;
void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", what);
    if (!ok) ++g_failed;
}
std::vector<unsigned char> MakeImage(int w, int h, unsigned char b, unsigned char g, unsigned char r,
                                     unsigned char a) {
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < px.size(); i += 4) {
        px[i] = b; px[i + 1] = g; px[i + 2] = r; px[i + 3] = a;
    }
    return px;
}
// 在纯色背景中央画一个方形亮块：比单像素脉冲更接近真实界面里的明亮区域，
// 输出量化到 8bit 后仍有足够的尾部精度来检验能量与扩散。
std::vector<unsigned char> MakeSquare(int w, int h, int side, unsigned char value) {
    auto px = MakeImage(w, h, 0, 0, 0, 255);
    const int a = (w - side) / 2, b = (h - side) / 2;
    for (int y = b; y < b + side; ++y)
        for (int x = a; x < a + side; ++x) {
            const size_t i = (static_cast<size_t>(y) * w + x) * 4;
            px[i] = px[i + 1] = px[i + 2] = value;
        }
    return px;
}
}  // namespace

int main() {
    // 1) sigma=0 或过小：完全不动
    {
        auto px = MakeImage(40, 30, 10, 80, 200, 255);
        auto before = px;
        nui::GaussianBlurRgba(px, 40, 30, 0.0f);
        nui::GaussianBlurRgba(px, 40, 30, 0.1f);
        Check(px == before, "sigma<=0.1 leaves pixels byte-identical");
    }
    // 2) 常量图：任意强度都保持原色（含预乘 alpha）
    {
        auto px = MakeImage(64, 48, 32, 64, 128, 200);
        auto before = px;
        nui::GaussianBlurRgba(px, 64, 48, 8.0f);
        Check(px == before, "constant PBGRA image is preserved by blur");
    }
    // 3) 单像素脉冲：四向完全对称，中心最亮且不小于远处
    {
        const int w = 97, h = 81, cx = 48, cy = 40;
        auto px = MakeImage(w, h, 0, 0, 0, 255);
        const size_t c = (static_cast<size_t>(cy) * w + cx) * 4;
        px[c] = px[c + 1] = px[c + 2] = 255;
        nui::GaussianBlurRgba(px, w, h, 6.0f);
        bool symmetric = true, decay = true;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4;
                const size_t mx = (static_cast<size_t>(y) * w + (w - 1 - x)) * 4;
                const size_t my = (static_cast<size_t>(h - 1 - y) * w + x) * 4;
                if (px[i] != px[mx] || px[i] != px[my]) symmetric = false;
            }
        }
        auto at = [&](int x, int y) { return static_cast<int>(px[(static_cast<size_t>(y) * w + x) * 4]); };
        for (int d = 0; d < 15; ++d) {
            if (!(at(cx, cy) >= at(cx + d, cy) && at(cx + d, cy) >= at(cx + d + 1, cy))) decay = false;
        }
        std::printf("  impulse centre=%d  edge=%d\n", at(cx, cy), at(cx + 1, cy));
        Check(symmetric, "impulse response is symmetric on both axes");
        Check(decay && at(cx, cy) > 0, "impulse response never rises outward from the centre");
    }
    // 4) 25x25 亮块：总能量守恒（允许 8bit 输出舍入），强度越大峰值越低、扩散越宽
    {
        const int w = 257, h = 257, cx = w / 2, cy = h / 2;
        double prevPeak = 1e9, prevSpread = 0.0;
        int prevRadius = -1;
        bool monotonic = true, energyOk = true;
        const double inputEnergy = 25.0 * 25.0 * 255.0;
        for (int sigma : {1, 2, 4, 8, 16, 30}) {
            auto px = MakeSquare(w, h, 25, 255);
            nui::GaussianBlurRgba(px, w, h, static_cast<float>(sigma));
            double peak = 0, sum = 0, spread = 0;
            int radius = 0;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const double v = px[(static_cast<size_t>(y) * w + x) * 4];
                    const double d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                    peak = std::max(peak, v);
                    sum += v;
                    spread += v * d2;
                    if (v > 0) radius = std::max(radius, std::abs(x - cx));
                }
            }
            spread /= sum;
            const double energyErr = std::abs(sum - inputEnergy) / inputEnergy;
            std::printf("  sigma=%2d  peak=%6.1f  spread(rms)=%6.2f px  support=+-%3d px  energy err=%.3f%%\n",
                        sigma, peak, std::sqrt(spread), radius, energyErr * 100.0);
            // 亮块内部在弱模糊时仍保持 255（峰值饱和），因此峰值要求不回涨；扩散与支撑半径必须严格变宽
            if (!(peak <= prevPeak && spread > prevSpread && radius >= prevRadius)) monotonic = false;
            if (energyErr > 0.02) energyOk = false;
            prevPeak = peak; prevSpread = spread; prevRadius = radius;
        }
        Check(energyOk, "bright square keeps its total energy within 2% (8bit rounding only)");
        Check(monotonic && prevPeak < 100.0, "larger strength never raises peak, strictly widens spread and lowers final peak");
    }
    // 5) 生产取样尺寸（214x134，对应 1280x800 窗口、降采样 6 倍，强度 40 时 sigma≈6.7）的耗时
    {
        const int w = 214, h = 134;
        auto px = MakeImage(w, h, 40, 60, 80, 255);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = (static_cast<size_t>(y) * w + x) * 4;
                px[i] = static_cast<unsigned char>((x * 7 + y * 3) & 255);
                px[i + 1] = static_cast<unsigned char>((x * x + y) & 255);
                px[i + 2] = static_cast<unsigned char>((x + y * 5) & 255);
            }
        double best = 1e9;
        for (int run = 0; run < 5; ++run) {
            auto copy = px;
            const auto t0 = std::chrono::steady_clock::now();
            nui::GaussianBlurRgba(copy, w, h, 6.7f);
            const auto t1 = std::chrono::steady_clock::now();
            best = std::min(best, std::chrono::duration<double, std::milli>(t1 - t0).count());
        }
        std::printf("  CPU blur 214x134 sigma=6.7 (best of 5): %.2f ms\n", best);
        Check(best < 6.0, "largest CPU blur on production capture size leaves ample room in a 33ms frame");
    }
    std::printf("%s\n", g_failed == 0 ? "ALL GLASS BLUR TESTS PASSED" : "SOME GLASS BLUR TESTS FAILED");
    return g_failed == 0 ? 0 : 1;
}
