// 液态玻璃真模糊（H-1a）的 CPU 模糊核心：三次盒式滤波逼近高斯，作用于 32bpp PBGRA。
// 单独放在头文件里，既供 Gfx::EndGlassCapture 使用，也方便 tools/glass_blur_test.cpp 做数值回归。
//
// 中间结果用 float 保存，只在最后一次写回 8bit：如果每趟盒式滤波都量化回 8bit，
// 小半径多次舍入会明显吃掉暗部能量（脉冲测试里甚至整张变黑），所以不能用字节做累加缓冲。
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace nui {

// 一维盒式模糊（边缘夹取），对 32bpp PBGRA 的四个通道同时做，滑动窗口 O(n)
inline void BoxBlurPass(const std::vector<float>& src, std::vector<float>& dst, int w, int h,
                        int radius, bool horizontal) {
    if (radius <= 0 || w <= 0 || h <= 0) {
        dst = src;
        return;
    }
    const int win = 2 * radius + 1;
    const float inv = 1.0f / static_cast<float>(win);
    if (horizontal) {
        for (int y = 0; y < h; ++y) {
            const float* row = src.data() + static_cast<std::size_t>(y) * w * 4;
            float* out = dst.data() + static_cast<std::size_t>(y) * w * 4;
            float sum[4] = {0, 0, 0, 0};
            for (int k = -radius; k <= radius; ++k) {
                const int xx = std::clamp(k, 0, w - 1);
                const float* p = row + static_cast<std::size_t>(xx) * 4;
                for (int c = 0; c < 4; ++c) sum[c] += p[c];
            }
            for (int x = 0; x < w; ++x) {
                float* o = out + static_cast<std::size_t>(x) * 4;
                for (int c = 0; c < 4; ++c) o[c] = sum[c] * inv;
                const int xo = std::clamp(x - radius, 0, w - 1);
                const int xi = std::clamp(x + radius + 1, 0, w - 1);
                const float* po = row + static_cast<std::size_t>(xo) * 4;
                const float* pi = row + static_cast<std::size_t>(xi) * 4;
                for (int c = 0; c < 4; ++c) sum[c] += pi[c] - po[c];
            }
        }
    } else {
        for (int x = 0; x < w; ++x) {
            const float* col = src.data() + static_cast<std::size_t>(x) * 4;
            float* out = dst.data() + static_cast<std::size_t>(x) * 4;
            float sum[4] = {0, 0, 0, 0};
            for (int k = -radius; k <= radius; ++k) {
                const int yy = std::clamp(k, 0, h - 1);
                const float* p = col + static_cast<std::size_t>(yy) * w * 4;
                for (int c = 0; c < 4; ++c) sum[c] += p[c];
            }
            for (int y = 0; y < h; ++y) {
                float* o = out + static_cast<std::size_t>(y) * w * 4;
                for (int c = 0; c < 4; ++c) o[c] = sum[c] * inv;
                const int yo = std::clamp(y - radius, 0, h - 1);
                const int yi = std::clamp(y + radius + 1, 0, h - 1);
                const float* po = col + static_cast<std::size_t>(yo) * w * 4;
                const float* pi = col + static_cast<std::size_t>(yi) * w * 4;
                for (int c = 0; c < 4; ++c) sum[c] += pi[c] - po[c];
            }
        }
    }
}

// 三次盒式滤波逼近高斯模糊（sigma 单位：输入像素）；sigma 过小或尺寸不足时保持原图
inline void GaussianBlurRgba(std::vector<unsigned char>& pixels, int w, int h, float sigma) {
    if (sigma < 0.15f || w <= 1 || h <= 1 ||
        pixels.size() < static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4) {
        return;
    }
    const int n = 3;
    const float wIdeal = std::sqrt((12.0f * sigma * sigma / n) + 1.0f);
    int wl = static_cast<int>(std::floor(wIdeal));
    if ((wl & 1) == 0) --wl;
    if (wl < 1) wl = 1;
    const int wu = wl + 2;
    const float mIdeal = (12.0f * sigma * sigma - n * wl * wl - 4.0f * n * wl - 3.0f * n) /
                         (-4.0f * wl - 4.0f);
    const int m = static_cast<int>(std::lround(mIdeal));
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4;
    // 复用线程局部工作缓冲：动态壁纸每个刷新周期都会调用模糊，避免反复分配/清零两块大 float 数组。
    static thread_local std::vector<float> a;
    static thread_local std::vector<float> tmp;
    if (a.size() != count) a.resize(count);
    if (tmp.size() != count) tmp.resize(count);
    for (std::size_t i = 0; i < count; ++i) a[i] = static_cast<float>(pixels[i]);
    for (int i = 0; i < n; ++i) {
        const int radius = ((i < m ? wl : wu) - 1) / 2;
        BoxBlurPass(a, tmp, w, h, radius, true);
        BoxBlurPass(tmp, a, w, h, radius, false);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const long v = std::lround(a[i]);
        pixels[i] = static_cast<unsigned char>(std::clamp<long>(v, 0, 255));
    }
}

}  // namespace nui
