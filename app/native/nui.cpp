#include "nui.h"
#include "glass_blur.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace nui {
namespace {

constexpr wchar_t kUiFont[] = L"Microsoft YaHei UI";
constexpr wchar_t kMonoFont[] = L"Consolas";

long long FormatKey(float size, int align, bool bold, bool mono, bool wrap) {
    const int s = static_cast<int>(std::lround(size * 10.0f));
    // 每档字号留 64 个槽位：对齐 0..2 → 0/16/32，粗体 1、等宽 2、换行 4
    // 之前只乘 8，导致相邻字号的键互相撞上，缓存里先建好的「左对齐」格式被复用，文字就不居中了
    return (static_cast<long long>(s) * 64) + (align * 16) + (bold ? 1 : 0) + (mono ? 2 : 0) +
           (wrap ? 4 : 0);
}

int Utf8ToWide(const std::string& s, std::wstring& out) {
    if (s.empty()) {
        out.clear();
        return 0;
    }
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) {
        out.clear();
        return 0;
    }
    out.resize(static_cast<size_t>(len));
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return len;
}

}  // namespace

Color Rgb(unsigned hex, float alpha) {
    Color c;
    c.r = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    c.g = static_cast<float>((hex >> 8) & 0xFF) / 255.0f;
    c.b = static_cast<float>(hex & 0xFF) / 255.0f;
    c.a = alpha;
    return c;
}

Color Mix(Color a, Color b, float t) {
    const float k = std::clamp(t, 0.0f, 1.0f);
    return Color{a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k,
                 a.a + (b.a - a.a) * k};
}

Color WithAlpha(Color c, float alpha) {
    c.a = std::clamp(c.a * alpha, 0.0f, 1.0f);
    return c;
}

static float HexChannel(unsigned v) { return static_cast<float>(v) / 255.0f; }
static Color HexColor(unsigned rgb, float alpha = 1.0f) {
    return Color{HexChannel((rgb >> 16) & 0xFFu), HexChannel((rgb >> 8) & 0xFFu), HexChannel(rgb & 0xFFu), alpha};
}
static Color AccentFromHex(const std::string& hex, bool dark, bool bright, bool deep) {
    unsigned rgb = dark ? 0xeef0eau : 0x4d514bu;
    if (hex.size() == 7 && hex[0] == '#') {
        unsigned v = 0;
        bool ok = true;
        for (size_t i = 1; i < hex.size(); ++i) {
            char ch = hex[i];
            int n = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
            if (n < 0) { ok = false; break; }
            v = (v << 4) | static_cast<unsigned>(n);
        }
        if (ok) rgb = v;
    }
    // 浅色界面自动压暗到与白字/进度条对比安全的版本（与 WebView applyThemeColor 一致）
    if (!dark) {
        const unsigned sr = (rgb >> 16) & 0xFFu, sg = (rgb >> 8) & 0xFFu, sb = rgb & 0xFFu;
        float amount = 0.0f;
        unsigned out = rgb;
        while (amount < 0.84f) {
            const float r = (sr / 255.0f) * (1.0f - amount), g = (sg / 255.0f) * (1.0f - amount), b = (sb / 255.0f) * (1.0f - amount);
            const float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            out = (static_cast<unsigned>(r * 255.0f) << 16) | (static_cast<unsigned>(g * 255.0f) << 8) | static_cast<unsigned>(b * 255.0f);
            if (lum <= 0.3f) break;
            amount += 0.06f;
        }
        rgb = out;
    }
    Color c = HexColor(rgb);
    if (bright) {
        c.r += (1.0f - c.r) * 0.32f; c.g += (1.0f - c.g) * 0.32f; c.b += (1.0f - c.b) * 0.32f;
    } else if (deep) {
        c.r *= 0.65f; c.g *= 0.65f; c.b *= 0.65f;
    }
    return c;
}

Theme MakeTheme(bool dark, const std::string& accentHex) {
    Theme t;
    t.dark = dark;
    if (dark) {
        t.bg = Rgb(0x080909);
        t.panel = Rgb(0x121414);
        t.panelSoft = Rgb(0x181a1a);
        t.line = Color{0.933f, 0.941f, 0.918f, 0.13f};
        t.lineStrong = Color{0.933f, 0.941f, 0.918f, 0.30f};
        t.text = Rgb(0xf2f3ef);
        t.textSoft = Rgb(0xc6c9c3);
        t.muted = Rgb(0x8b8e89);
        t.accent = Rgb(0xeef0ea);
        t.accentInk = Rgb(0x090a0a);
        t.danger = Rgb(0xe08b7f);
        t.hover = Rgb(0x1e2121);
        t.selected = Rgb(0x242727);
        t.chrome = Rgb(0x080909);
        t.side = Rgb(0x0a0b0b);
        t.sideCard = Rgb(0x0e1010);
        t.sideLine = Rgb(0x353935);
        t.muted2 = Rgb(0x6d716b);
        t.accentBright = Rgb(0xffffff);
        t.accentDeep = Rgb(0x9da19c);
        t.dangerSoft = Color{0.878f, 0.545f, 0.498f, 0.12f};
    } else {
        t.bg = Rgb(0xe8e9e4);
        t.panel = Rgb(0xf2f3ee);
        t.panelSoft = Rgb(0xe7e9e3);
        t.line = Color{0.067f, 0.082f, 0.067f, 0.15f};
        t.lineStrong = Color{0.067f, 0.082f, 0.067f, 0.32f};
        t.text = Rgb(0x121410);
        t.textSoft = Rgb(0x343833);
        t.muted = Rgb(0x5d625b);
        t.accent = Rgb(0x4d514b);
        t.accentInk = Rgb(0xf4f5f1);
        t.danger = Rgb(0xa64f43);
        t.hover = Rgb(0xdfe1db);
        t.selected = Rgb(0xd7d9d3);
        t.chrome = Rgb(0xf0f1ec);
        t.side = Rgb(0xdfe1db);
        t.sideCard = Rgb(0xf0f2ec);
        t.sideLine = Rgb(0xb6bab3);
        t.muted2 = Rgb(0x7a7f78);
        t.accentBright = Rgb(0x747870);
        t.accentDeep = Rgb(0x30332e);
        t.dangerSoft = Color{0.651f, 0.310f, 0.263f, 0.10f};
    }
    // 强调色：设置页主题色块可选；缺省保持原来的深/浅色主题默认
    if (!accentHex.empty()) {
        t.accent = AccentFromHex(accentHex, dark, false, false);
        t.accentBright = AccentFromHex(accentHex, dark, true, false);
        t.accentDeep = AccentFromHex(accentHex, dark, false, true);
        const float lum = 0.2126f * t.accent.r + 0.7152f * t.accent.g + 0.0722f * t.accent.b;
        t.accentInk = lum > 0.55f ? Rgb(0x090a0a) : Rgb(0xf2f3ef);
    }
    return t;
}

std::wstring Widen(const std::string& s) {
    std::wstring out;
    Utf8ToWide(s, out);
    return out;
}

std::string Narrow(const std::wstring& s) {
    if (s.empty()) return std::string();
    const int len = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0,
                                       nullptr, nullptr);
    if (len <= 0) return std::string();
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len, nullptr,
                        nullptr);
    return out;
}

std::vector<unsigned char> Base64Decode(const std::string& text) {
    static int table[256];
    static bool ready = false;
    if (!ready) {
        std::memset(table, 0xFF, sizeof(table));
        const char* alphabet =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) table[static_cast<unsigned char>(alphabet[i])] = i;
        ready = true;
    }
    std::vector<unsigned char> out;
    out.reserve(text.size() * 3 / 4 + 4);
    int acc = 0;
    int bits = 0;
    for (unsigned char ch : text) {
        if (ch == '=' || ch == '\n' || ch == '\r' || ch == ' ' || ch == '"') continue;
        const int v = table[ch];
        if (v < 0) continue;
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<unsigned char>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

// ------------------------------------------------------------------ Gfx

bool Gfx::Init(HWND hwnd) {
    hwnd_ = hwnd;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &factory_))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&dwrite_)))) {
        return false;
    }
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_));
    dpi_ = static_cast<float>(GetDpiForWindow(hwnd));
    if (dpi_ <= 0) dpi_ = 96.0f;
    return true;
}

void Gfx::Shutdown() {
    DiscardTarget();
    for (auto& kv : formats_) {
        if (kv.second) kv.second->Release();
    }
    formats_.clear();
    for (auto& kv : pathCache_) {
        if (kv.second.geometry) kv.second.geometry->Release();
    }
    pathCache_.clear();
    if (wic_) {
        wic_->Release();
        wic_ = nullptr;
    }
    if (dwrite_) {
        dwrite_->Release();
        dwrite_ = nullptr;
    }
    if (factory_) {
        factory_->Release();
        factory_ = nullptr;
    }
}

void Gfx::SetDpi(float dpi) {
    if (dpi <= 0) dpi = 96.0f;
    if (std::fabs(dpi - dpi_) < 0.5f) return;
    dpi_ = dpi;
    DiscardTarget();
}

void Gfx::DiscardTarget() {
    for (auto& kv : images_) {
        if (kv.second) kv.second->Release();
    }
    images_.clear();
    if (backdrop_) {
        backdrop_->Release();
        backdrop_ = nullptr;
    }
    glassBackdrop_ = false;
    glassTintSet_ = false;
    if (brush_) {
        brush_->Release();
        brush_ = nullptr;
    }
    brushOwner_ = nullptr;
    if (transitionLayer_) {
        transitionLayer_->Release();
        transitionLayer_ = nullptr;
    }
    if (offscreenTarget_) {
        offscreenTarget_->Release();
        offscreenTarget_ = nullptr;
    }
    if (captureBitmap_) {
        captureBitmap_->Release();
        captureBitmap_ = nullptr;
    }
    if (target_ && target_ != hwndTarget_) target_->Release();
    target_ = nullptr;
    if (hwndTarget_) {
        hwndTarget_->Release();
        hwndTarget_ = nullptr;
    }
}

void Gfx::Resize(UINT width, UINT height) {
    // 只记下目标像素尺寸，真正的 Resize 放到下一帧 Begin 的最前面。
    // 不能在这里直接 target_->Resize：WM_SIZE 可能在 Paint 期间（点击标题栏全屏按钮）同步到达，
    // 此时渲染目标正处于 BeginDraw 与 EndDraw 之间，Resize 会失败并静默保留旧的后备缓冲，
    // 窗口变大后旧画面就被 D2D 拉伸铺满，表现为全屏界面异常拉宽、显示不全。
    width_ = std::max(1u, width);
    height_ = std::max(1u, height);
    resizePending_ = true;
}

void Gfx::Begin() {
    if (!factory_) return;
    if (!target_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const unsigned clientW = static_cast<unsigned>(std::max<LONG>(1, rc.right - rc.left));
        const unsigned clientH = static_cast<unsigned>(std::max<LONG>(1, rc.bottom - rc.top));
        // 窗口刚创建时或 DPI 变化重建目标时，以真实客户区像素尺寸为准
        if (!resizePending_) {
            width_ = clientW;
            height_ = clientH;
        }
        const D2D1_RENDER_TARGET_PROPERTIES props =
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                           D2D1_ALPHA_MODE_IGNORE),
                                         dpi_, dpi_);
        factory_->CreateHwndRenderTarget(
            props, D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(width_, height_)),
            &hwndTarget_);
        target_ = hwndTarget_;
        if (target_) {
            target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
            resizePending_ = false;
        }
    } else if (resizePending_) {
        const D2D1_SIZE_U current = target_->GetPixelSize();
        if (current.width == width_ && current.height == height_) {
            resizePending_ = false;
        } else if (hwndTarget_ && SUCCEEDED(hwndTarget_->Resize(D2D1::SizeU(width_, height_)))) {
            resizePending_ = false;
        } else {
            // 极端情况下（设备刚丢失、尺寸尚未稳定）重建目标，绝不让旧缓冲被拉伸
            DiscardTarget();
            Begin();
            return;
        }
    }
    if (target_) {
        target_->BeginDraw();
        // 统一放大/缩小所有界面元素与图片：后续绘制全部走逻辑坐标，由 D2D 变换缩放
        target_->SetTransform(D2D1::Matrix3x2F::Scale(uiScale_, uiScale_));
    }
}

bool Gfx::End() {
    if (!target_) return false;
    const HRESULT hr = target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardTarget();
        return false;
    }
    return SUCCEEDED(hr);
}

ID2D1SolidColorBrush* Gfx::Brush(Color c) {
    if (!target_) return nullptr;
    // 画刷与创建它的渲染目标绑定：抓取背景时目标会临时切到离屏目标，必须各自重建
    if (!brush_ || brushOwner_ != target_) {
        if (brush_) {
            brush_->Release();
            brush_ = nullptr;
        }
        brushOwner_ = nullptr;
        if (FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(c.r, c.g, c.b, c.a), &brush_)))
            return nullptr;
        brushOwner_ = target_;
    } else {
        brush_->SetColor(D2D1::ColorF(c.r, c.g, c.b, c.a));
    }
    return brush_;
}

void Gfx::Fill(Rect r, Color c) {
    r.x += translateX_;
    r.y += translateY_;
    if (!target_ || r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    // 液态玻璃真模糊：玻璃方框先铺上对应区域的模糊背景，再按原颜色/透明度染色，
    // 文字、图标等后续绘制仍直接画在清晰图层上。
    if (glassBackdrop_ && GlassTintMatches(c)) DrawGlassBackdrop(r);
    auto* brush = Brush(c);
    if (!brush) return;
    target_->FillRectangle(D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()), brush);
}

void Gfx::DisableGlassBackdrop() {
    glassBackdrop_ = false;
    glassTintSet_ = false;
}

bool Gfx::GlassTintMatches(Color c) const {
    if (!glassTintSet_) return false;
    return std::fabs(c.r - glassTint_.r) < 1e-4f && std::fabs(c.g - glassTint_.g) < 1e-4f &&
           std::fabs(c.b - glassTint_.b) < 1e-4f;
}

void Gfx::EnableGlassBackdrop(float logicalWidth, float logicalHeight, Color tintKey) {
    if (!backdrop_ || logicalWidth <= 0.0f || logicalHeight <= 0.0f) {
        DisableGlassBackdrop();
        return;
    }
    backdropLogicalW_ = logicalWidth;
    backdropLogicalH_ = logicalHeight;
    glassTint_ = tintKey;
    glassTintSet_ = true;
    glassBackdrop_ = true;
}

void Gfx::DrawGlassBackdrop(Rect r) {
    if (!backdrop_ || !target_) return;
    // 只裁出方框覆盖的那一块模糊背景，方框外的清晰背景保持不动
    const float x0 = std::max(r.x, 0.0f);
    const float y0 = std::max(r.y, 0.0f);
    const float x1 = std::min(r.Right(), backdropLogicalW_);
    const float y1 = std::min(r.Bottom(), backdropLogicalH_);
    if (x1 <= x0 || y1 <= y0) return;
    const D2D1_SIZE_U bp = backdrop_->GetPixelSize();
    if (bp.width == 0 || bp.height == 0) return;
    const float sx = static_cast<float>(bp.width) / backdropLogicalW_;
    const float sy = static_cast<float>(bp.height) / backdropLogicalH_;
    const D2D1_RECT_F clipboard = D2D1::RectF(x0, y0, x1, y1);
    target_->PushAxisAlignedClip(clipboard, D2D1_ANTIALIAS_MODE_ALIASED);
    float shift = std::fmod(backdropShiftX_, backdropLogicalW_);
    if (shift < 0.0f) shift += backdropLogicalW_;
    if (shift < 0.001f || shift > backdropLogicalW_ - 0.001f) {
        const D2D1_RECT_F source = D2D1::RectF(x0 * sx, y0 * sy, x1 * sx, y1 * sy);
        target_->DrawBitmap(backdrop_, &clipboard, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &source);
    } else {
        // 屏幕 x 显示的是场景内 (x + shift) mod W 的位置；跨过场景右边界时分成两段绘制
        const float split = backdropLogicalW_ - shift;
        const float end1 = std::min(x1, split);
        if (end1 > x0) {
            const D2D1_RECT_F dest = D2D1::RectF(x0, y0, end1, y1);
            const D2D1_RECT_F source = D2D1::RectF((x0 + shift) * sx, y0 * sy, (end1 + shift) * sx, y1 * sy);
            target_->DrawBitmap(backdrop_, &dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &source);
        }
        const float start2 = std::max(x0, split);
        if (x1 > start2) {
            const D2D1_RECT_F dest = D2D1::RectF(start2, y0, x1, y1);
            const D2D1_RECT_F source = D2D1::RectF((start2 + shift - backdropLogicalW_) * sx, y0 * sy,
                                                   (x1 + shift - backdropLogicalW_) * sx, y1 * sy);
            target_->DrawBitmap(backdrop_, &dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &source);
        }
    }
    target_->PopAxisAlignedClip();
}

bool Gfx::BeginGlassCapture() {
    if (!hwndTarget_ || !wic_ || target_ != hwndTarget_ || offscreenTarget_ || captureBitmap_) return false;
    if (width_ == 0 || height_ == 0 || dpi_ <= 0.0f) return false;
    // 低分辨率取样：至少每 6 个物理像素取一个样（1280×800 → 214×134），大窗口再按比例加大降采样倍数，
    // 把抓取位图限制在约 480×320 以内（软件渲染与 CPU 模糊面积只有全尺寸的 1/36 左右），
    // 随后双线性放大回全尺寸——模糊本来就是低频信息，低分辨率取样不影响观感，却能稳住帧耗时。
    int ds = 6;
    ds = std::max(ds, static_cast<int>((width_ + 479) / 480));
    ds = std::max(ds, static_cast<int>((height_ + 319) / 320));
    const UINT bw = std::max(1u, (width_ + ds - 1) / ds);
    const UINT bh = std::max(1u, (height_ + ds - 1) / ds);
    captureScaleX_ = static_cast<float>(bw) / static_cast<float>(width_);
    captureScaleY_ = static_cast<float>(bh) / static_cast<float>(height_);
    HRESULT hr = wic_->CreateBitmap(bw, bh, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                                    &captureBitmap_);
    if (FAILED(hr) || !captureBitmap_) return false;
    // 离屏目标与主目标使用同一套逻辑坐标：按缩放比例降低 DPI，使整幅背景恰好落入 bw×bh
    const D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi_ * captureScaleX_, dpi_ * captureScaleY_, D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT);
    ID2D1RenderTarget* rt = nullptr;
    hr = factory_->CreateWicBitmapRenderTarget(captureBitmap_, rtProps, &rt);
    if (FAILED(hr) || !rt) {
        if (rt) rt->Release();
        captureBitmap_->Release();
        captureBitmap_ = nullptr;
        return false;
    }
    offscreenTarget_ = rt;
    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Scale(uiScale_, uiScale_));
    target_ = offscreenTarget_;
    return true;
}

bool Gfx::EndGlassCapture(int blurPx) {
    if (!offscreenTarget_ || target_ != offscreenTarget_) return false;
    const HRESULT endHr = offscreenTarget_->EndDraw();
    if (brush_ && brushOwner_ == offscreenTarget_) {
        brush_->Release();
        brush_ = nullptr;
        brushOwner_ = nullptr;
    }
    offscreenTarget_->Release();
    offscreenTarget_ = nullptr;
    target_ = hwndTarget_;
    bool ok = SUCCEEDED(endHr) && captureBitmap_ != nullptr && hwndTarget_ != nullptr && blurPx > 0;
    // 复用像素搬运缓冲，避免每帧分配/释放约 0.5~0.6MB 临时内存。
    static thread_local std::vector<unsigned char> pixels;
    pixels.clear();
    UINT bw = 0, bh = 0;
    if (ok) {
        captureBitmap_->GetSize(&bw, &bh);
        ok = bw > 0 && bh > 0;
    }
    IWICBitmapLock* lock = nullptr;
    if (ok && SUCCEEDED(captureBitmap_->Lock(nullptr, WICBitmapLockRead, &lock)) && lock) {
        UINT stride = 0, bytes = 0;
        BYTE* data = nullptr;
        if (SUCCEEDED(lock->GetStride(&stride)) && SUCCEEDED(lock->GetDataPointer(&bytes, &data)) &&
            data && stride >= bw * 4 && bytes >= static_cast<UINT64>(stride) * bh) {
            pixels.resize(static_cast<size_t>(bw) * bh * 4);
            for (UINT y = 0; y < bh; ++y) {
                std::memcpy(pixels.data() + static_cast<size_t>(y) * bw * 4,
                            data + static_cast<size_t>(y) * stride, static_cast<size_t>(bw) * 4);
            }
        } else {
            ok = false;
        }
        lock->Release();
    } else {
        ok = false;
    }
    if (captureBitmap_) {
        captureBitmap_->Release();
        captureBitmap_ = nullptr;
    }
    if (!ok) {
        DisableGlassBackdrop();
        return false;
    }
    // 滑杆单位是逻辑像素，换算到低分辨率取样空间后做高斯近似模糊
    const float sigmaLow = static_cast<float>(blurPx) * captureScaleX_;
    GaussianBlurRgba(pixels, static_cast<int>(bw), static_cast<int>(bh), sigmaLow);
    if (backdrop_) {
        backdrop_->Release();
        backdrop_ = nullptr;
    }
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    const HRESULT createHr = hwndTarget_->CreateBitmap(D2D1::SizeU(bw, bh), pixels.data(), bw * 4, props,
                                                       &backdrop_);
    if (FAILED(createHr) || !backdrop_) {
        DisableGlassBackdrop();
        return false;
    }
    return true;
}

void Gfx::Frame(Rect r, Color c, float width) {
    if (!target_ || r.w <= 0 || r.h <= 0 || c.a <= 0) return;
    auto* brush = Brush(c);
    if (!brush) return;
    // 用四条实心边画框，ALIASED 模式下比 DrawRectangle 更干净，也不会出现半像素发虚
    const float w = std::max(1.0f, width);
    target_->FillRectangle(D2D1::RectF(r.x, r.y, r.Right(), r.y + w), brush);
    target_->FillRectangle(D2D1::RectF(r.x, r.Bottom() - w, r.Right(), r.Bottom()), brush);
    target_->FillRectangle(D2D1::RectF(r.x, r.y + w, r.x + w, r.Bottom() - w), brush);
    target_->FillRectangle(D2D1::RectF(r.Right() - w, r.y + w, r.Right(), r.Bottom() - w), brush);
}

void Gfx::HLine(float x1, float x2, float y, Color c, float width) {
    Fill(Rect{std::min(x1, x2), y, std::fabs(x2 - x1), std::max(1.0f, width)}, c);
}

void Gfx::VLine(float x, float y1, float y2, Color c, float width) {
    Fill(Rect{x, std::min(y1, y2), std::max(1.0f, width), std::fabs(y2 - y1)}, c);
}

IDWriteTextFormat* Gfx::Format(float size, int align, bool bold, bool mono, bool wrap) {
    const long long key = FormatKey(size, align, bold, mono, wrap);
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;

    IDWriteTextFormat* format = nullptr;
    if (!dwrite_) return nullptr;
    dwrite_->CreateTextFormat(mono ? kMonoFont : kUiFont,
                              nullptr,
                              bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                              DWRITE_FONT_STYLE_NORMAL,
                              DWRITE_FONT_STRETCH_NORMAL,
                              size,
                              L"zh-CN",
                              &format);
    if (!format) return nullptr;
    // 折行模式按字符换行：长路径/URL 等无空格记号也能完整显示，不会被横向裁断
    format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_CHARACTER : DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetTextAlignment(align == 2   ? DWRITE_TEXT_ALIGNMENT_TRAILING
                              : align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER
                                           : DWRITE_TEXT_ALIGNMENT_LEADING);
    format->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                                       : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    formats_[key] = format;
    return format;
}

void Gfx::DrawTextImpl(const std::wstring& s, Rect r, Color c, float size, int align, bool bold,
                       bool wrap, bool mono) {
    if (!target_ || !dwrite_ || s.empty() || r.w <= 1 || r.h <= 1) return;
    size = std::clamp(size * fontScale_, 4.0f, 160.0f);
    IDWriteTextFormat* format = Format(size, align, bold, mono, wrap);
    if (!format) return;
    auto* brush = Brush(c);
    if (!brush) return;

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dwrite_->CreateTextLayout(s.c_str(), static_cast<UINT32>(s.size()), format, r.w,
                                         r.h, &layout)) ||
        !layout) {
        return;
    }
    if (!wrap) {
        DWRITE_TRIMMING trimming{};
        trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
        IDWriteInlineObject* sign = nullptr;
        if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(format, &sign)) && sign) {
            layout->SetTrimming(&trimming, sign);
            sign->Release();
        }
    }
    target_->DrawTextLayout(D2D1::Point2F(r.x, r.y), layout, brush,
                            D2D1_DRAW_TEXT_OPTIONS_CLIP);
    layout->Release();
}

void Gfx::Text(const std::wstring& s, Rect r, Color c, float size, int align, bool bold, bool wrap,
               bool mono) {
    DrawTextImpl(s, r, c, size, align, bold, wrap, mono);
}

void Gfx::Text8(const std::string& s, Rect r, Color c, float size, int align, bool bold, bool wrap,
                bool mono) {
    if (s.empty()) return;
    const std::wstring wide = Widen(s);
    DrawTextImpl(wide, r, c, size, align, bold, wrap, mono);
}

float Gfx::Measure(const std::wstring& s, float size, bool bold, bool mono) {
    if (!dwrite_ || s.empty()) return 0;
    size = std::clamp(size * fontScale_, 4.0f, 160.0f);
    IDWriteTextFormat* format = Format(size, 0, bold, mono, false);
    if (!format) return 0;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dwrite_->CreateTextLayout(s.c_str(), static_cast<UINT32>(s.size()), format, 4096.0f,
                                         4096.0f, &layout)) ||
        !layout) {
        return 0;
    }
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    layout->Release();
    return metrics.widthIncludingTrailingWhitespace;
}

float Gfx::Measure8(const std::string& s, float size, bool bold, bool mono) {
    return Measure(Widen(s), size, bold, mono);
}

float Gfx::MeasureWrapped8(const std::string& s, float width, float size, bool mono) {
    if (!dwrite_ || s.empty() || width <= 1.0f) return 0;
    size = std::clamp(size * fontScale_, 4.0f, 160.0f);
    IDWriteTextFormat* format = Format(size, 0, false, mono, true);
    if (!format) return 0;
    // s 是 UTF-8 字节串，而 CreateTextLayout 的 stringLength 必须是 UTF-16 code unit 数。
    // 之前误传 s.size()：含中文/emoji 时字节数大于宽字符数，DWrite 会越界读取临时宽串末尾，
    // 把随机内存当成文字参与折行，量出的行高每帧都可能变化，日志页整屏文字因此上下抽搐。
    const std::wstring wide = Widen(s);
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dwrite_->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format,
                                         width, 4096.0f, &layout)) ||
        !layout) {
        return 0;
    }
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    layout->Release();
    return metrics.height;
}

void Gfx::PushClip(Rect r) {
    if (!target_) return;
    target_->PushAxisAlignedClip(D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()),
                                 D2D1_ANTIALIAS_MODE_ALIASED);
}

void Gfx::PopClip() {
    if (target_) target_->PopAxisAlignedClip();
}

bool Gfx::PushContentTransition(Rect clip, float dx, float dy, float opacity) {
    if (!target_) return false;
    if (!transitionLayer_) {
        if (FAILED(target_->CreateLayer(nullptr, &transitionLayer_)) || !transitionLayer_) return false;
    }
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    // 层与裁剪都固定在整窗坐标：先用 UI 缩放矩阵，不随页面内容一起移动，
    // 这样滑入的内容只会在内容区内被裁切，不会越过标题栏/侧栏。
    target_->SetTransform(D2D1::Matrix3x2F::Scale(uiScale_, uiScale_));
    D2D1_LAYER_PARAMETERS params{};
    params.contentBounds = D2D1::InfiniteRect();
    params.geometricMask = nullptr;
    params.maskAntialiasMode = D2D1_ANTIALIAS_MODE_ALIASED;
    params.maskTransform = D2D1::Matrix3x2F::Identity();
    params.opacity = opacity;
    params.opacityBrush = nullptr;
    params.layerOptions = D2D1_LAYER_OPTIONS_NONE;
    target_->PushLayer(params, transitionLayer_);
    target_->PushAxisAlignedClip(D2D1::RectF(clip.x, clip.y, clip.Right(), clip.Bottom()),
                                 D2D1_ANTIALIAS_MODE_ALIASED);
    // 平移量按逻辑像素叠加到 UI 缩放矩阵上：物理偏移 = dx * uiScale_
    D2D1::Matrix3x2F transform = D2D1::Matrix3x2F::Scale(uiScale_, uiScale_);
    transform._31 = dx * uiScale_;
    transform._32 = dy * uiScale_;
    target_->SetTransform(transform);
    return true;
}

void Gfx::PopContentTransition() {
    if (!target_) return;
    target_->SetTransform(D2D1::Matrix3x2F::Scale(uiScale_, uiScale_));
    target_->PopAxisAlignedClip();
    target_->PopLayer();
}

ID2D1Bitmap* Gfx::DataUrlImage(const std::string& dataUrl) {
    if (dataUrl.empty() || !target_) return nullptr;
    auto it = images_.find(Widen(dataUrl));
    if (it != images_.end()) return it->second;

    ID2D1Bitmap* bitmap = nullptr;
    const size_t comma = dataUrl.find(',');
    if (comma != std::string::npos && wic_) {
        const std::vector<unsigned char> bytes = Base64Decode(dataUrl.substr(comma + 1));
        if (!bytes.empty()) {
            IWICStream* stream = nullptr;
            IWICBitmapDecoder* decoder = nullptr;
            IWICBitmapFrameDecode* frame = nullptr;
            IWICFormatConverter* converter = nullptr;
            if (SUCCEEDED(wic_->CreateStream(&stream)) && stream &&
                SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),
                                                       static_cast<DWORD>(bytes.size()))) &&
                SUCCEEDED(wic_->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand,
                                                        &decoder)) &&
                decoder && SUCCEEDED(decoder->GetFrame(0, &frame)) && frame &&
                SUCCEEDED(wic_->CreateFormatConverter(&converter)) && converter &&
                SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                                WICBitmapDitherTypeNone, nullptr, 0.0,
                                                WICBitmapPaletteTypeCustom))) {
                UINT w = 0, h = 0;
                converter->GetSize(&w, &h);
                if (w > 0 && h > 0) {
                    const UINT stride = w * 4;
                    std::vector<unsigned char> pixels(static_cast<size_t>(stride) * h);
                    if (SUCCEEDED(converter->CopyPixels(nullptr, stride,
                                                        static_cast<UINT>(pixels.size()),
                                                        pixels.data()))) {
                        const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                              D2D1_ALPHA_MODE_PREMULTIPLIED),
                            dpi_, dpi_);
                        target_->CreateBitmap(D2D1::SizeU(w, h), pixels.data(), stride, props,
                                              &bitmap);
                    }
                }
            }
            if (converter) converter->Release();
            if (frame) frame->Release();
            if (decoder) decoder->Release();
            if (stream) stream->Release();
        }
    }
    images_[Widen(dataUrl)] = bitmap;
    return bitmap;
}

void Gfx::Image(ID2D1Bitmap* bmp, Rect r) {
    if (!target_ || !bmp) return;
    const D2D1_SIZE_F size = bmp->GetSize();
    if (size.width <= 0 || size.height <= 0) return;
    target_->DrawBitmap(bmp, D2D1::RectF(r.x, r.y, r.Right(), r.Bottom()), 1.0f,
                        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

ID2D1Bitmap* Gfx::ResourceImage(int resourceId) {
    if (!target_ || !wic_) return nullptr;
    const std::wstring key = L"res:" + std::to_wstring(resourceId);
    auto it = images_.find(key);
    if (it != images_.end()) return it->second;

    ID2D1Bitmap* bitmap = nullptr;
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (resource) {
        HGLOBAL loaded = LoadResource(nullptr, resource);
        const DWORD size = SizeofResource(nullptr, resource);
        const void* data = loaded ? LockResource(loaded) : nullptr;
        if (data && size > 0) {
            IWICStream* stream = nullptr;
            IWICBitmapDecoder* decoder = nullptr;
            IWICBitmapFrameDecode* frame = nullptr;
            IWICFormatConverter* converter = nullptr;
            if (SUCCEEDED(wic_->CreateStream(&stream)) && stream &&
                SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(static_cast<const BYTE*>(data)),
                                                       size)) &&
                SUCCEEDED(wic_->CreateDecoderFromStream(stream, nullptr,
                                                        WICDecodeMetadataCacheOnDemand, &decoder)) &&
                decoder && SUCCEEDED(decoder->GetFrame(0, &frame)) && frame &&
                SUCCEEDED(wic_->CreateFormatConverter(&converter)) && converter &&
                SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                                                WICBitmapDitherTypeNone, nullptr, 0.0,
                                                WICBitmapPaletteTypeCustom))) {
                UINT w = 0, h = 0;
                converter->GetSize(&w, &h);
                if (w > 0 && h > 0) {
                    const UINT stride = w * 4;
                    std::vector<unsigned char> pixels(static_cast<size_t>(stride) * h);
                    if (SUCCEEDED(converter->CopyPixels(nullptr, stride,
                                                        static_cast<UINT>(pixels.size()),
                                                        pixels.data()))) {
                        const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                              D2D1_ALPHA_MODE_PREMULTIPLIED),
                            dpi_, dpi_);
                        target_->CreateBitmap(D2D1::SizeU(w, h), pixels.data(), stride, props,
                                              &bitmap);
                    }
                }
            }
            if (converter) converter->Release();
            if (frame) frame->Release();
            if (decoder) decoder->Release();
            if (stream) stream->Release();
        }
    }
    images_[key] = bitmap;
    return bitmap;
}

void Gfx::ImagePart(ID2D1Bitmap* bmp, Rect src, Rect dst) {
    if (!target_ || !bmp) return;
    const D2D1_RECT_F source = D2D1::RectF(src.x, src.y, src.Right(), src.Bottom());
    const D2D1_RECT_F dest = D2D1::RectF(dst.x, dst.y, dst.Right(), dst.Bottom());
    target_->DrawBitmap(bmp, &dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, &source);
}

// ------------------------------------------------------------------ 矢量图元

namespace {

ID2D1PathGeometry* BuildGeometry(ID2D1Factory* factory, const std::vector<D2D1_POINT_2F>& points,
                                bool closed) {
    if (!factory || points.size() < 2) return nullptr;
    ID2D1PathGeometry* geometry = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geometry)) || !geometry) return nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geometry->Open(&sink)) || !sink) {
        geometry->Release();
        return nullptr;
    }
    sink->BeginFigure(points[0], D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLines(points.data() + 1, static_cast<UINT32>(points.size() - 1));
    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->Close();
    sink->Release();
    return geometry;
}

}  // namespace

void Gfx::StrokeLine(float x1, float y1, float x2, float y2, Color c, float width) {
    if (!target_) return;
    auto* brush = Brush(c);
    if (!brush) return;
    target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    target_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush, std::max(0.5f, width));
    target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
}

void Gfx::StrokePoly(const std::vector<D2D1_POINT_2F>& points, bool closed, Color c, float width) {
    if (!target_) return;
    ID2D1PathGeometry* geometry = BuildGeometry(factory_, points, closed);
    if (!geometry) return;
    auto* brush = Brush(c);
    if (brush) {
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target_->DrawGeometry(geometry, brush, std::max(0.5f, width));
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
    geometry->Release();
}

void Gfx::FillPoly(const std::vector<D2D1_POINT_2F>& points, Color c) {
    if (!target_) return;
    ID2D1PathGeometry* geometry = BuildGeometry(factory_, points, true);
    if (!geometry) return;
    auto* brush = Brush(c);
    if (brush) {
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target_->FillGeometry(geometry, brush);
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
    geometry->Release();
}

namespace {
unsigned long long HashPolyPoints(const std::vector<D2D1_POINT_2F>& points, bool closed) {
    unsigned long long h = 1469598103934665603ULL;
    for (const auto& p : points) {
        const float vals[2] = {p.x, p.y};
        for (float f : vals) {
            unsigned int bits = 0;
            std::memcpy(&bits, &f, sizeof(bits));
            h ^= bits;
            h *= 1099511628211ULL;
        }
    }
    h ^= closed ? 0x9e3779b97f4a7c15ULL : 0x123456789abcdef0ULL;
    return h * 1099511628211ULL;
}
}  // namespace

ID2D1PathGeometry* Gfx::CachedGeometry(const std::string& key, const std::vector<D2D1_POINT_2F>& points, bool closed) {
    if (!factory_) return nullptr;
    const unsigned long long h = HashPolyPoints(points, closed);
    CachedPath& entry = pathCache_[key];
    if (entry.geometry && entry.hash == h && entry.closed == closed) return entry.geometry;
    if (entry.geometry) {
        entry.geometry->Release();
        entry.geometry = nullptr;
    }
    entry.geometry = BuildGeometry(factory_, points, closed);
    entry.hash = h;
    entry.closed = closed;
    return entry.geometry;
}

void Gfx::FillPolyCached(const std::string& key, const std::vector<D2D1_POINT_2F>& points, Color c) {
    if (!target_) return;
    ID2D1PathGeometry* geometry = CachedGeometry(key, points, true);
    if (!geometry) return;
    auto* brush = Brush(c);
    if (brush) {
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target_->FillGeometry(geometry, brush);
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
}

void Gfx::StrokePolyCached(const std::string& key, const std::vector<D2D1_POINT_2F>& points, bool closed,
                           Color c, float width) {
    if (!target_) return;
    ID2D1PathGeometry* geometry = CachedGeometry(key, points, closed);
    if (!geometry) return;
    auto* brush = Brush(c);
    if (brush) {
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target_->DrawGeometry(geometry, brush, std::max(0.5f, width));
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
}

void Gfx::StrokeCircle(float cx, float cy, float radius, Color c, float width) {
    StrokeArc(cx, cy, radius, 0.0f, 360.0f, c, width);
}

void Gfx::FillCircle(float cx, float cy, float radius, Color c) {
    cx += translateX_;
    cy += translateY_;
    if (!target_ || radius <= 0) return;
    auto* brush = Brush(c);
    if (brush) target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush);
}

void Gfx::StrokeArc(float cx, float cy, float radius, float startDeg, float endDeg, Color c,
                    float width) {
    if (!target_ || !factory_ || radius <= 0) return;
    const float kRad = 3.14159265f / 180.0f;
    const D2D1_POINT_2F start{cx + radius * std::cos(startDeg * kRad),
                              cy + radius * std::sin(startDeg * kRad)};
    const D2D1_POINT_2F end{cx + radius * std::cos(endDeg * kRad),
                            cy + radius * std::sin(endDeg * kRad)};
    ID2D1PathGeometry* geometry = nullptr;
    if (FAILED(factory_->CreatePathGeometry(&geometry)) || !geometry) return;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geometry->Open(&sink)) || !sink) {
        geometry->Release();
        return;
    }
    const bool large = std::fabs(endDeg - startDeg) > 180.0f;
    sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(end, D2D1::SizeF(radius, radius), 0.0f,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                  large ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    sink->Release();
    auto* brush = Brush(c);
    if (brush) {
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        target_->DrawGeometry(geometry, brush, std::max(0.5f, width));
        target_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
    geometry->Release();
}

void Gfx::Grid(Rect r, float step, Color c) {
    if (!target_ || step <= 1.0f) return;
    for (float x = r.x + step; x < r.Right(); x += step) Fill(Rect{x, r.y, 1, r.h}, c);
    for (float y = r.y + step; y < r.Bottom(); y += step) Fill(Rect{r.x, y, r.w, 1}, c);
}

void DrawIcon(Gfx& g, Icon icon, Rect box, Color color, float stroke) {
    if (icon == Icon::None || box.w <= 0 || box.h <= 0) return;
    const float k = box.w / 24.0f;
    const float w = std::max(1.0f, stroke) * k;
    auto P = [&](float x, float y) {
        return D2D1::Point2F(box.x + x * k, box.y + y * k);
    };
    auto line = [&](float x1, float y1, float x2, float y2) {
        g.StrokeLine(box.x + x1 * k, box.y + y1 * k, box.x + x2 * k, box.y + y2 * k, color, w);
    };
    switch (icon) {
        case Icon::Home:
            g.StrokePoly({P(4, 10.2f), P(12, 4), P(20, 10.2f), P(20, 20), P(15, 20), P(15, 14),
                          P(9, 14), P(9, 20), P(4, 20)},
                         true, color, w);
            break;
        case Icon::Layers:
            g.StrokePoly({P(12, 3), P(21, 7.5f), P(12, 12), P(3, 7.5f)}, true, color, w);
            g.StrokePoly({P(3, 12), P(12, 16.5f), P(21, 12)}, false, color, w);
            g.StrokePoly({P(3, 16.5f), P(12, 21), P(21, 16.5f)}, false, color, w);
            break;
        case Icon::Sliders:
            line(4, 7, 11, 7);
            line(15, 7, 20, 7);
            line(4, 17, 9, 17);
            line(13, 17, 20, 17);
            line(11, 4, 11, 10);
            line(9, 14, 9, 20);
            break;
        case Icon::Terminal:
            g.StrokePoly({P(3, 5), P(21, 5), P(21, 19), P(3, 19)}, true, color, w);
            g.StrokePoly({P(7, 9), P(10, 12), P(7, 15)}, false, color, w);
            line(13, 15, 17, 15);
            break;
        case Icon::Play:
            g.FillPoly({P(8, 5.5f), P(19, 12), P(8, 18.5f)}, color);
            break;
        case Icon::User:
            g.StrokeCircle(box.x + 12 * k, box.y + 8 * k, 4 * k, color, w);
            g.StrokeArc(box.x + 12 * k, box.y + 21 * k, 7.5f * k, 180, 360, color, w);
            break;
        case Icon::Refresh:
            g.StrokeArc(box.x + 12 * k, box.y + 12 * k, 8 * k, -60, 250, color, w);
            g.StrokePoly({P(20, 5), P(20, 11), P(14, 11)}, false, color, w);
            break;
        case Icon::Folder:
            g.StrokePoly({P(3.5f, 6.5f), P(9.5f, 6.5f), P(11.5f, 8.5f), P(20.5f, 8.5f),
                          P(20.5f, 20.5f), P(3.5f, 20.5f)},
                         true, color, w);
            break;
        case Icon::Search:
            g.StrokeCircle(box.x + 10.5f * k, box.y + 10.5f * k, 6.5f * k, color, w);
            line(16, 16, 20.5f, 20.5f);
            break;
        case Icon::Check:
            g.StrokePoly({P(4.5f, 12.5f), P(9.5f, 17.5f), P(19.5f, 6.5f)}, false, color, w);
            break;
        case Icon::Close:
            line(6, 6, 18, 18);
            line(18, 6, 6, 18);
            break;
        case Icon::Minimize:
            line(5, 12, 19, 12);
            break;
        case Icon::Maximize:
            g.Frame(Rect{box.x + 5 * k, box.y + 5 * k, 14 * k, 14 * k}, color, w);
            break;
        case Icon::Restore:
            g.Frame(Rect{box.x + 5 * k, box.y + 8 * k, 11 * k, 11 * k}, color, w);
            g.StrokePoly({P(8, 8), P(8, 5), P(19, 5), P(19, 16), P(16, 16)}, false, color, w);
            break;
        case Icon::Expand:
            g.StrokePoly({P(4, 9), P(4, 4), P(9, 4)}, false, color, w);
            g.StrokePoly({P(20, 15), P(20, 20), P(15, 20)}, false, color, w);
            g.StrokePoly({P(15, 4), P(20, 4), P(20, 9)}, false, color, w);
            g.StrokePoly({P(9, 20), P(4, 20), P(4, 15)}, false, color, w);
            break;
        case Icon::Collapse:
            g.StrokePoly({P(9, 4), P(9, 9), P(4, 9)}, false, color, w);
            g.StrokePoly({P(15, 20), P(15, 15), P(20, 15)}, false, color, w);
            g.StrokePoly({P(20, 9), P(15, 9), P(15, 4)}, false, color, w);
            g.StrokePoly({P(4, 15), P(9, 15), P(9, 20)}, false, color, w);
            break;
        case Icon::Chevron:
            g.StrokePoly({P(9, 5), P(16, 12), P(9, 19)}, false, color, w);
            break;
        case Icon::Microsoft:
            g.Fill(Rect{box.x + 3 * k, box.y + 3 * k, 8 * k, 8 * k}, color);
            g.Fill(Rect{box.x + 13 * k, box.y + 3 * k, 8 * k, 8 * k}, color);
            g.Fill(Rect{box.x + 3 * k, box.y + 13 * k, 8 * k, 8 * k}, color);
            g.Fill(Rect{box.x + 13 * k, box.y + 13 * k, 8 * k, 8 * k}, color);
            break;
        case Icon::Spark:
            g.FillPoly({P(12, 3), P(13.8f, 8.2f), P(19, 10), P(13.8f, 11.8f), P(12, 17),
                        P(10.2f, 11.8f), P(5, 10), P(10.2f, 8.2f)},
                       color);
            g.FillPoly({P(19, 16), P(19.8f, 18.2f), P(22, 19), P(19.8f, 19.8f), P(19, 22),
                        P(18.2f, 19.8f), P(16, 19), P(18.2f, 18.2f)},
                       color);
            break;
        case Icon::Download:
            line(12, 3, 12, 15);
            g.StrokePoly({P(12, 15), P(16.5f, 10.5f)}, false, color, w);
            g.StrokePoly({P(12, 15), P(7.5f, 10.5f)}, false, color, w);
            line(4, 20, 20, 20);
            break;
        case Icon::External:
            g.StrokePoly({P(14, 4), P(20, 4), P(20, 10)}, false, color, w);
            line(20, 4, 11, 13);
            g.StrokePoly({P(19, 14), P(19, 19), P(5, 19), P(5, 6), P(10, 6)}, false, color, w);
            break;
        case Icon::Copy:
            g.Frame(Rect{box.x + 8 * k, box.y + 8 * k, 12 * k, 12 * k}, color, w);
            g.StrokePoly({P(16, 8), P(16, 5), P(5, 5), P(5, 16), P(8, 16)}, false, color, w);
            break;
        case Icon::Trash:
            line(4, 7, 20, 7);
            g.StrokePoly({P(9, 7), P(9, 4), P(15, 4), P(15, 7)}, false, color, w);
            g.StrokePoly({P(6, 7), P(7, 20), P(17, 20), P(18, 7)}, false, color, w);
            line(10, 11, 10, 16);
            line(14, 11, 14, 16);
            break;
        case Icon::Cube:
            g.StrokePoly({P(12, 2.8f), P(20, 7.3f), P(20, 16.7f), P(12, 21.2f), P(4, 16.7f),
                          P(4, 7.3f)},
                         true, color, w);
            g.StrokePoly({P(4.3f, 7.4f), P(12, 11.8f), P(19.7f, 7.4f)}, false, color, w);
            line(12, 21.3f, 12, 11.8f);
            break;
        case Icon::Package:
            g.StrokePoly({P(3.5f, 7.5f), P(12, 3), P(20.5f, 7.5f), P(20.5f, 16.5f), P(12, 21),
                          P(3.5f, 16.5f)},
                         true, color, w);
            g.StrokePoly({P(3.8f, 7.6f), P(12, 12.1f), P(20.2f, 7.6f)}, false, color, w);
            line(12, 21, 12, 12.1f);
            g.StrokePoly({P(7.8f, 5.3f), P(16.2f, 9.7f)}, false, color, w);
            break;
        case Icon::Shield:
            g.StrokePoly({P(12, 3), P(5, 6), P(5, 11.2f), P(12, 21), P(19, 11.2f), P(19, 6)},
                         true, color, w);
            g.StrokePoly({P(9, 12), P(11, 14), P(15, 10)}, false, color, w);
            break;
        default:
            break;
    }
}

// ------------------------------------------------------------------ Ui

bool Ui::InsideClip(float x, float y) const {
    for (const Rect& clip : clipRects_) {
        if (!clip.In(x, y)) return false;
    }
    return true;
}

bool Ui::Hotspot(const std::string& id, Rect r, bool clickable) {
    if (!in) return false;
    const bool hover = clickable && InsideClip(in->mx, in->my) && r.In(in->mx, in->my);
    if (hover && in->pressed) {
        pressedId_ = id;
        clickConsumed_ = true;
    }
    if (!in->released) return false;
    if (pressedId_ != id) return false;
    pressedId_.clear();
    return hover && clickable;
}

bool Ui::ButtonW(const std::string& id, Rect r, const std::wstring& label, bool primary,
                 bool disabled) {
    const bool hover = !disabled && r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    // 轻量按钮反馈：悬停/离开颜色渐变，悬停上浮 1px，按下再下沉到基准下 1px，松开快速回弹。
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    if (!disabled) box.y += -k + 2.0f * p;
    const Color hoverBg = t->dark ? t->accent : Rgb(0x151714);
    const Color hoverFg = t->dark ? t->accentInk : Rgb(0xf4f5f1);
    Color bg;
    Color fg;
    Color border;
    if (disabled) {
        bg = t->panelSoft;
        fg = t->muted;
        border = t->line;
    } else if (primary) {
        bg = Mix(t->accent, hoverBg, k);
        fg = Mix(t->accentInk, hoverFg, k);
        border = bg;
    } else {
        bg = WithAlpha(hoverBg, k);
        fg = Mix(t->textSoft, hoverFg, k);
        border = Mix(t->lineStrong, hoverBg, k);
    }
    if (held) {
        bg = Mix(bg, t->text, 0.06f * p);
    }
    if (bg.a > 0) g->Fill(box, bg);
    g->Frame(box, border);
    g->Text(label, box.Pad(10, 0, 10, 0), fg, 12.0f, 1, true, false);
    const bool clicked = Hotspot(id, r, !disabled);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::Button(const std::string& id, Rect r, const std::string& label, bool primary,
                bool disabled) {
    return ButtonW(id, r, Widen(label), primary, disabled);
}

bool Ui::Ghost(const std::string& id, Rect r, const std::string& label, bool disabled) {
    const bool hover = !disabled && r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    if (!disabled) box.y += -k + 2.0f * p;
    const Color hoverBg = t->dark ? t->accent : Rgb(0x151714);
    const Color hoverFg = t->dark ? t->accentInk : Rgb(0xf4f5f1);
    if (k > 0.01f) g->Fill(box, WithAlpha(hoverBg, k));
    g->Frame(box, Mix(t->lineStrong, hoverBg, k));
    g->Text8(label, box.Pad(10, 0, 10, 0), disabled ? t->muted : Mix(t->textSoft, hoverFg, k),
             11.5f, 1, false);
    const bool clicked = Hotspot(id, r, !disabled);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::Tab(const std::string& id, Rect r, const std::string& label, bool active) {
    const bool hover = r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    box.y += -k + 2.0f * p;
    if (active) {
        g->Fill(box, t->accent);
    } else if (k > 0.01f) {
        g->Fill(box, WithAlpha(t->panelSoft, k));
    }
    g->Frame(box, active ? t->accent : Mix(t->line, t->lineStrong, k));
    g->Text8(label, box, active ? t->accentInk : Mix(t->textSoft, t->text, k), 12.0f, 1, active);
    const bool clicked = Hotspot(id, r, true);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::Selectable(const std::string& id, Rect r, bool selected) {
    const bool hover = r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    box.y += -k + 2.0f * p;
    if (selected) {
        g->Fill(box, Mix(t->selected, t->hover, 0.25f * k));
        g->Fill(Rect{box.x, box.y, 2, box.h}, t->accent);
    } else if (k > 0.01f) {
        g->Fill(box, WithAlpha(t->hover, k));
    }
    const bool clicked = Hotspot(id, r, true);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::Check(const std::string& id, Rect r, bool& value, const std::string& label) {
    const float box = 15.0f;
    const Rect boxRect{r.x, r.y + (r.h - box) / 2, box, box};
    const Rect labelRect{r.x + box + 9, r.y, r.w - box - 9, r.h};
    const bool hover = r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    const float dy = -k + 2.0f * p;
    const Rect drawBox{boxRect.x, boxRect.y + dy, boxRect.w, boxRect.h};
    const Rect drawLabel{labelRect.x, labelRect.y + dy, labelRect.w, labelRect.h};
    if (value) g->Fill(drawBox, t->accent);
    g->Frame(drawBox, value ? t->accent : Mix(t->line, t->lineStrong, k));
    if (value) DrawIcon(*g, Icon::Check, drawBox.Deflate(3), t->accentInk, 2.0f);
    g->Text8(label, drawLabel, Mix(t->textSoft, t->text, k), 12.0f, 0, false);
    const bool clicked = Hotspot(id, r, true);
    if (clicked) {
        value = !value;
        clickConsumed_ = true;
    }
    return clicked;
}

void Ui::DrawInputFrame(Rect r, bool hover, bool focused, const std::string& id) {
    const float hk = Animate("in-h-" + id, hover ? 1.0f : 0.0f);
    const float fk = Animate("in-f-" + id, focused ? 1.0f : 0.0f);
    g->Fill(r, t->bg);
    g->Frame(r, Mix(Mix(t->line, t->lineStrong, hk), t->text, fk));
}

bool Ui::InputText(const std::string& id, Rect r, std::string& text, const std::string& hint,
                   bool password) {
    const bool hover = InsideClip(in->mx, in->my) && r.In(in->mx, in->my);
    const bool focused = focus_ == id;
    DrawInputFrame(r, hover, focused, id);

    if (hover && in->pressed) {
        focus_ = id;
        clickConsumed_ = true;
    }

    std::wstring wide;
    Utf8ToWide(text, wide);
    int& caret = caret_[id];
    if (caret < 0) caret = 0;
    if (caret > static_cast<int>(wide.size())) caret = static_cast<int>(wide.size());

    if (focused) {
        for (UINT key : in->keys) {
            if (key == VK_BACK) {
                if (caret > 0) {
                    wide.erase(wide.begin() + (caret - 1));
                    --caret;
                }
            } else if (key == VK_DELETE) {
                if (caret < static_cast<int>(wide.size())) {
                    wide.erase(wide.begin() + caret);
                }
            } else if (key == VK_LEFT) {
                if (caret > 0) --caret;
            } else if (key == VK_RIGHT) {
                if (caret < static_cast<int>(wide.size())) ++caret;
            } else if (key == VK_HOME) {
                caret = 0;
            } else if (key == VK_END) {
                caret = static_cast<int>(wide.size());
            } else if (key == VK_RETURN || key == VK_TAB) {
                focus_.clear();
            } else if (key == 'V' && in->ctrl) {
                if (OpenClipboard(nullptr)) {
                    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
                        if (auto* text16 = static_cast<const wchar_t*>(GlobalLock(data))) {
                            std::wstring paste(text16);
                            // 换行会破坏单行输入，统一折成空格
                            for (auto& ch : paste) {
                                if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
                            }
                            wide.insert(caret, paste);
                            caret += static_cast<int>(paste.size());
                            GlobalUnlock(data);
                        }
                    }
                    CloseClipboard();
                }
            }
        }
        if (!in->chars.empty()) {
            wide.insert(static_cast<size_t>(caret), in->chars);
            caret += static_cast<int>(in->chars.size());
        }
        text = Narrow(wide);
    }

    // 显示：密码用圆点，超宽时把光标前的部分滚出视野
    std::wstring shown = password ? std::wstring(wide.size(), L'\u2022') : wide;
    const float inner = r.w - 16;
    float caretX = g->Measure(shown.substr(0, static_cast<size_t>(caret)), 12.0f);
    float shift = 0;
    if (caretX > inner) shift = caretX - inner;
    if (caretX - shift < 0) shift = caretX;

    const Rect textRect = r.Deflate(1).Pad(8 - shift, 0, 8, 0);
    g->PushClip(r.Deflate(1));
    if (wide.empty() && !hint.empty()) {
        g->Text8(hint, textRect, t->muted, 12.0f, 0, false);
    } else {
        g->Text(shown, textRect, t->text, 12.0f, 0, false);
    }
    if (focused) {
        const float x = r.x + 8 + caretX - shift;
        g->Fill(Rect{x, r.y + 6, 1.0f, r.h - 12}, t->text);
        g->caret = Rect{x, r.y + 6, 1.0f, r.h - 12};
        g->caretVisible = true;
    }
    g->PopClip();
    return focused;
}

bool Ui::ClickArea(const std::string& id, Rect r) {
    const bool clicked = Hotspot(id, r, true);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::Primary(const std::string& id, Rect r, const std::string& label, bool disabled,
                 float fontSize) {
    const bool hover = !disabled && r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    if (!disabled) box.y += -k + 2.0f * p;
    const Color hoverBg = t->dark ? t->accentBright : Rgb(0x151714);
    const Color hoverFg = t->dark ? t->accentInk : Rgb(0xf4f5f1);
    Color bg = disabled ? t->panelSoft : Mix(t->accent, hoverBg, k);
    Color fg = disabled ? t->muted : Mix(t->accentInk, hoverFg, k);
    g->Fill(box, bg);
    g->Frame(box, disabled ? t->line : bg);
    g->Text8(label, box.Pad(12, 0, 12, 0), fg, fontSize, 1, true);
    const bool clicked = Hotspot(id, r, !disabled);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::GhostButton(const std::string& id, Rect r, const std::string& label, bool disabled,
                     Icon icon, float fontSize) {
    const bool hover = !disabled && r.In(in->mx, in->my);
    // 悬停渐入并轻微上浮 1px，按下时下沉，松开快速回弹；颜色始终平滑过渡。
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    if (!disabled) box.y += -k + 2.0f * p;
    const Color hoverBg = t->dark ? t->accent : Rgb(0x151714);
    const Color hoverFg = t->dark ? t->accentInk : Rgb(0xf4f5f1);
    if (k > 0.01f) g->Fill(box, WithAlpha(hoverBg, k));
    g->Frame(box, Mix(t->lineStrong, hoverBg, k));
    const Color fg = disabled ? t->muted : Mix(t->textSoft, hoverFg, k);
    if (icon == Icon::None) {
        g->Text8(label, box.Pad(10, 0, 10, 0), fg, fontSize, 1, false);
    } else {
        const float iconSize = 14.0f;
        const float textW = g->Measure8(label, fontSize, false);
        const float total = iconSize + 8 + textW;
        float x = box.x + (box.w - total) / 2;
        DrawIcon(*g, icon, Rect{x, box.y + (box.h - iconSize) / 2, iconSize, iconSize}, fg, 1.6f);
        x += iconSize + 8;
        g->Text8(label, Rect{x, box.y, textW + 2, box.h}, fg, fontSize, 0, false);
    }
    const bool clicked = Hotspot(id, r, !disabled);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::TextButton(const std::string& id, Rect r, const std::string& label, bool danger) {
    const bool hover = r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    box.y += -k + 2.0f * p;
    const Color fg = Mix(t->muted, danger ? t->danger : t->text, k);
    g->Text8(label, box, fg, 10.5f, 1, false);
    const bool clicked = Hotspot(id, r, true);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

bool Ui::Segmented(const std::string& id, Rect r, const std::vector<std::string>& items,
                   int& index) {
    if (items.empty()) return false;
    const float cell = r.w / static_cast<float>(items.size());
    g->Frame(r, t->lineStrong);
    bool changed = false;
    for (size_t i = 0; i < items.size(); ++i) {
        Rect cellRect{r.x + cell * static_cast<float>(i), r.y, cell, r.h};
        const bool active = static_cast<int>(i) == index;
        const bool hover = cellRect.In(in->mx, in->my);
        const std::string cellId = id + "-" + std::to_string(i);
        const bool held = pressedId_ == cellId && hover;
        const float k = Animate("hv-" + cellId, hover ? 1.0f : 0.0f);
        const float p = Animate("ps-" + cellId, held ? 1.0f : 0.0f);
        if (i > 0) g->VLine(cellRect.x, cellRect.y + 1, cellRect.Bottom() - 1, t->lineStrong);
        if (active) {
            Color fill = Mix(t->accent, t->dark ? t->accentBright : t->accent, k);
            if (held) fill = Mix(fill, t->text, 0.06f * p);
            g->Fill(cellRect.Deflate(1), fill);
        } else if (k > 0.01f) {
            g->Fill(cellRect.Deflate(1), WithAlpha(t->panelSoft, k));
        }
        g->Text8(items[i], cellRect, active ? t->accentInk : Mix(t->textSoft, t->text, k), 11.5f, 1, active);
        if (Hotspot(cellId, cellRect, true)) {
            if (!active) {
                index = static_cast<int>(i);
                changed = true;
            }
            clickConsumed_ = true;
        }
    }
    return changed;
}

bool Ui::TabStrip(const std::string& id, Rect r, const std::vector<std::string>& items,
                  int& index) {
    bool changed = false;
    float x = r.x;
    for (size_t i = 0; i < items.size(); ++i) {
        const float w = g->Measure8(items[i], 12.0f, true) + 34.0f;
        Rect cell{x, r.y, w, r.h};
        const bool active = static_cast<int>(i) == index;
        if (Tab(id + "-" + std::to_string(i), cell, items[i], active)) {
            if (!active) {
                index = static_cast<int>(i);
                changed = true;
            }
        }
        x += w + 6;
    }
    return changed;
}

bool Ui::FilterTab(const std::string& id, Rect r, const std::string& label, bool active) {
    return Tab(id, r, label, active);
}

bool Ui::SwitchRow(const std::string& id, Rect r, bool& value) {
    const float w = 30.0f, h = 16.0f;
    const Rect track{r.Right() - w, r.y + (r.h - h) / 2, w, h};
    const bool hover = r.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    // 开关状态切换时让滑块在轨道内滑过去，而不是瞬间跳到另一端。
    const std::string toggleKey = "tg-" + id;
    anim_.emplace(toggleKey, value ? 1.0f : 0.0f);
    const float toggle = Animate(toggleKey, value ? 1.0f : 0.0f, 26.0f);
    Color trackFill = Mix(t->panelSoft, t->accent, toggle);
    if (held) trackFill = Mix(trackFill, t->text, 0.05f * p);
    g->Fill(track, trackFill);
    g->Frame(track, Mix(Mix(t->line, t->lineStrong, k), t->accent, toggle));
    const float knobW = (w - 4) / 2;
    const Rect knob{track.x + 2 + knobW * toggle, track.y + 2, knobW, h - 4};
    g->Fill(knob, Mix(t->muted, t->accentInk, toggle));
    const bool clicked = Hotspot(id, r, true);
    if (clicked) {
        value = !value;
        clickConsumed_ = true;
    }
    return clicked;
}

void Ui::Progress(Rect r, float value) {
    g->Fill(r, t->panelSoft);
    const float k = std::clamp(value, 0.0f, 1.0f);
    if (k > 0) g->Fill(Rect{r.x, r.y, std::max(2.0f, r.w * k), r.h}, t->accent);
}

void Ui::Dot(float cx, float cy, float radius, Color c) { g->FillCircle(cx, cy, radius, c); }

void Ui::Card(Rect r) {
    g->Fill(r, t->panel);
    g->Frame(r, t->line);
}

float Ui::Animate(const std::string& id, float target, float speed) {
    // 同一帧内多次调用共用一份 dt，避免先画的控件动画更快
    const ULONGLONG now = GetTickCount64();
    if (now != animStamp_) {
        if (animLast_ != 0) {
            animDt_ = std::clamp(static_cast<float>(now - animLast_) / 1000.0f, 0.0f, 0.05f);
        }
        animStamp_ = now;
        animLast_ = now;
    }
    float& value = anim_[id];
    value += (target - value) * std::min(1.0f, animDt_ * speed);
    const float diff = target - value;
    if (diff > -0.004f && diff < 0.004f) {
        value = target;
    } else {
        animating_ = true;
    }
    return value;
}

bool Ui::MiniButton(const std::string& id, Rect r, const std::string& label, bool danger,
                    float alpha, float fontSize) {
    if (alpha <= 0.02f) return false;
    // 小按钮的命中区往外放 3px，鼠标不用点得那么准
    const Rect hit{r.x - 3, r.y - 3, r.w + 6, r.h + 6};
    const bool hover = hit.In(in->mx, in->my);
    const bool held = pressedId_ == id && hover;
    const float k = Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = Animate("ps-" + id, held ? 1.0f : 0.0f);
    Rect box = r;
    box.y += -k + 2.0f * p;
    const Color fg = danger ? t->danger : Mix(t->textSoft, t->text, k);
    if (k > 0.01f) g->Fill(box, WithAlpha(t->hover, k * alpha));
    g->Frame(box, WithAlpha(Mix(t->line, t->lineStrong, k), alpha));
    g->Text8(label, box, WithAlpha(fg, alpha), fontSize, 1, false);
    // 渐显过程中不响应点击，避免「看不见却点到了」
    const bool clicked = Hotspot(id, hit, alpha > 0.5f);
    if (clicked) clickConsumed_ = true;
    return clicked;
}

void Ui::Skeleton(Rect r, int rows, float rowH, float gap) {
    animating_ = true;  // 骨架自己呼吸，保证还有帧在跑
    const float phase = static_cast<float>(GetTickCount64() % 1500) / 1500.0f;
    const float wave = phase < 0.5f ? phase * 2.0f : (1.0f - phase) * 2.0f;
    const float pulse = 0.35f + 0.35f * wave;
    for (int i = 0; i < rows; ++i) {
        Rect row{r.x, r.y + (rowH + gap) * static_cast<float>(i), r.w, rowH};
        if (row.y + 8 > r.Bottom()) break;
        g->Fill(row, WithAlpha(t->panelSoft, 0.75f));
        g->Fill(Rect{row.x + 14, row.y + 12, std::min(190.0f, row.w * 0.28f), 9},
                WithAlpha(t->line, 0.55f + pulse * 0.45f));
        g->Fill(Rect{row.x + 14, row.y + 28, std::min(280.0f, row.w * 0.4f), 7},
                WithAlpha(t->line, 0.35f + pulse * 0.35f));
    }
}

bool Ui::Slider(const std::string& id, Rect r, int& value, int minValue, int maxValue, int step,
                bool exponential) {
    if (!g || !in || !t) return false;
    const Rect hit{r.x - 6, r.y - 8, r.w + 12, r.h + 16};
    const bool hover = hit.In(in->mx, in->my);
    const float k = Animate("sd-" + id, hover ? 1.0f : 0.0f);
    if (in->pressed && hit.In(in->mx, in->my)) {
        dragId_ = id;
        clickConsumed_ = true;
    }
    if (!in->down && dragId_ == id) dragId_.clear();

    const int safeStep = std::max(1, step);
    const float lo = static_cast<float>(std::max(1, minValue));
    const float hi = static_cast<float>(std::max(minValue + 1, maxValue));

    bool changed = false;
    if (dragId_ == id && in->down) {
        const float ratio = std::clamp((in->mx - r.x) / std::max(1.0f, r.w), 0.0f, 1.0f);
        const float raw = exponential ? lo * std::pow(hi / lo, ratio)
                                      : lo + (hi - lo) * ratio;
        int next = minValue + static_cast<int>(std::lround((raw - lo) / safeStep)) * safeStep;
        next = std::clamp(next, minValue, maxValue);
        if (next != value) {
            value = next;
            changed = true;
        }
    }

    float ratio = 0.0f;
    if (exponential) {
        ratio = std::log(std::max(lo, static_cast<float>(value)) / lo) / std::log(hi / lo);
    } else {
        ratio = (static_cast<float>(value) - lo) / (hi - lo);
    }
    ratio = std::clamp(ratio, 0.0f, 1.0f);
    const float cy = r.y + r.h / 2;
    g->Fill(Rect{r.x, cy - 1.5f, r.w, 3}, t->line);
    if (ratio > 0) g->Fill(Rect{r.x, cy - 1.5f, r.w * ratio, 3}, t->accent);
    Rect knob{r.x + r.w * ratio - 5, cy - 5, 10, 10};
    g->Fill(knob, t->accent);
    g->Frame(knob, t->accent);
    if (k > 0.02f || dragId_ == id) {
        g->Frame(Rect{knob.x - 3, knob.y - 3, 16, 16}, WithAlpha(t->lineStrong, k));
    }
    if (changed) animating_ = true;
    return changed;
}

float Ui::BeginScroll(const std::string& id, Rect view, float contentHeight) {
    float& offset = scroll_[id];
    const float maxOffset = std::max(0.0f, contentHeight - view.h);
    if (in && view.In(in->mx, in->my) && in->wheel != 0) {
        offset -= in->wheel * 48.0f;
    }
    offset = std::clamp(offset, 0.0f, maxOffset);
    g->PushClip(view);
    ++clipDepth_;
    clipRects_.push_back(view);
    // 滚动条：只在内容超出时画，位置用于提示，不实现拖动
    if (maxOffset > 0) {
        const float trackH = view.h - 4;
        const float thumbH = std::max(28.0f, trackH * (view.h / std::max(contentHeight, 1.0f)));
        const float top = view.y + 2 + (trackH - thumbH) * (offset / maxOffset);
        g->Fill(Rect{view.Right() - 4, view.y + 2, 2, trackH}, t->line);
        g->Fill(Rect{view.Right() - 6, top, 4, thumbH}, t->lineStrong);
    }
    scrollContentY_ = view.y - offset;
    return scrollContentY_;
}

void Ui::EndScroll() {
    if (clipDepth_ > 0) {
        g->PopClip();
        --clipDepth_;
        if (!clipRects_.empty()) clipRects_.pop_back();
    }
}

}  // namespace nui
