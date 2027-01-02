// Direct2D 渲染层 + 立即模式控件工具
//
// 为什么自己写而不是上 Qt：这个启动器要的是「全直角、1px 描边」的硬派风格，
// 再加上零第三方依赖、单 exe 交付；Direct2D + DirectWrite 已经覆盖矩形、文字、
// 图片三件事，足够画出启动器需要的全部界面。
//
// 所有尺寸单位都是 DIP（= 物理像素 / DPI 缩放），窗口初始化时已声明
// PER_MONITOR_AWARE_V2，RenderTarget 的 DPI 由 GetDpiForWindow 提供。
#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace nui {

struct Color {
    float r = 0, g = 0, b = 0, a = 1;
};

Color Rgb(unsigned hex, float alpha = 1.0f);
Color Mix(Color a, Color b, float t);
// 只改透明度：悬停渐显、骨架呼吸这类效果用
Color WithAlpha(Color c, float alpha);

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;

    bool In(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    Rect Deflate(float d) const { return Rect{x + d, y + d, w - 2 * d, h - 2 * d}; }
    Rect Pad(float l, float t, float r, float b) const {
        return Rect{x + l, y + t, w - l - r, h - t - b};
    }
    // 从四边切块：先切走的先画，布局代码可以按阅读顺序从上往下写
    Rect CutTop(float d) {
        Rect r{x, y, w, d};
        y += d;
        h -= d;
        return r;
    }
    Rect CutBottom(float d) {
        h -= d;
        return Rect{x, y + h, w, d};
    }
    Rect CutLeft(float d) {
        Rect r{x, y, d, h};
        x += d;
        w -= d;
        return r;
    }
    Rect CutRight(float d) {
        w -= d;
        return Rect{x + w, y, d, h};
    }
};

struct Theme {
    bool dark = true;
    Color bg;
    Color panel;
    Color panelSoft;
    Color line;
    Color lineStrong;
    Color text;
    Color textSoft;
    Color muted;
    Color accent;
    Color accentInk;
    Color danger;
    Color hover;
    Color selected;
    // 网页版 ::root 里额外用到的几个色：窗框、侧栏、侧栏卡片、次级弱化文字、危险色底
    Color chrome;
    Color side;
    Color sideCard;
    Color sideLine;
    Color muted2;
    Color accentBright;
    Color accentDeep;
    Color dangerSoft;
};

Theme MakeTheme(bool dark, const std::string& accentHex = std::string());

class Gfx;

// 网页版 index.html 里 <svg><use href="#i-xxx"></use></svg> 的那批图标
enum class Icon {
    None,
    Home,
    Layers,
    Sliders,
    Terminal,
    Play,
    User,
    Refresh,
    Folder,
    Search,
    Check,
    Close,
    Minimize,
    Maximize,
    Restore,
    Expand,
    Collapse,
    Chevron,
    Microsoft,
    Spark,
    Download,
    External,
    Copy,
    Trash,
    Cube,
    Package,
    Shield,
};

// 在 box 内按 24×24 的 SVG 坐标绘制图标（只描边，描边宽度随 box 缩放）
void DrawIcon(Gfx& g, Icon icon, Rect box, Color color, float stroke = 1.6f);


// 一帧之内的输入快照；消息循环把原始消息塞进来，绘制结束后清空。
struct Input {
    float mx = 0, my = 0;
    bool down = false;
    bool pressed = false;   // 本帧发生过 WM_LBUTTONDOWN
    bool released = false;  // 本帧发生过 WM_LBUTTONUP
    bool doubleClick = false;
    float wheel = 0;
    bool ctrl = false;
    std::vector<UINT> keys;   // WM_KEYDOWN 的虚拟键（含重复键）
    std::wstring chars;       // WM_CHAR / IME 提交的字符
};

class Gfx {
  public:
    bool Init(HWND hwnd);
    void Shutdown();
    void Resize(UINT width, UINT height);
    void SetDpi(float dpi);
    void SetFontScale(float scale) { fontScale_ = std::clamp(scale, 0.6f, 1.8f); }
    // 「显示大小」：缩放启动器内部所有元素/图片（逻辑坐标整体缩放，不改变窗口物理尺寸）
    void SetUiScale(float scale) { uiScale_ = std::clamp(scale, 0.5f, 2.0f); }

    void Begin();
    bool End();  // false = 设备丢失，需要重建 RenderTarget

    void Fill(Rect r, Color c);
    // 走马灯场景横向滑动：仅作用于直接图元 Fill/FillCircle 的逻辑像素偏移，UI 绘制前须归零
    void SetTranslate(float dx, float dy) { translateX_ = dx; translateY_ = dy; }
    void Frame(Rect r, Color c, float width = 1.0f);
    void HLine(float x1, float x2, float y, Color c, float width = 1.0f);
    void VLine(float x, float y1, float y2, Color c, float width = 1.0f);

    // align: 0 左 / 1 居中 / 2 右；wrap=false 时单行省略
    void Text(const std::wstring& s, Rect r, Color c, float size, int align = 0, bool bold = false,
              bool wrap = false, bool mono = false);
    void Text8(const std::string& s, Rect r, Color c, float size, int align = 0, bool bold = false,
               bool wrap = false, bool mono = false);
    float Measure(const std::wstring& s, float size, bool bold = false, bool mono = false);
    float Measure8(const std::string& s, float size, bool bold = false, bool mono = false);
    // 多行折行文本在给定宽度下的总高度（用于日志/长消息不省略、不截断）
    float MeasureWrapped8(const std::string& s, float width, float size, bool mono = false);

    void PushClip(Rect r);
    void PopClip();

    // 切页过渡：先固定裁剪出内容区域，再把整块内容按逻辑像素偏移并整体淡入/淡出。
    // 与直接给目标叠底色不同，这里不会遮住背景；Push 失败时返回 false，调用方按无动画绘制。
    bool PushContentTransition(Rect clip, float dx, float dy, float opacity);
    void PopContentTransition();

    // 矢量小图元：网页版的图标是 24×24 的 SVG 描边路径，这里用同样的坐标系逐段重画
    void StrokeLine(float x1, float y1, float x2, float y2, Color c, float width = 1.6f);
    void StrokePoly(const std::vector<D2D1_POINT_2F>& points, bool closed, Color c,
                    float width = 1.6f);
    void FillPoly(const std::vector<D2D1_POINT_2F>& points, Color c);
    // 折线统计图专用：按 key 缓存路径几何，数据未变化时（30fps 重绘）不再每帧重建 D2D 几何体
    void FillPolyCached(const std::string& key, const std::vector<D2D1_POINT_2F>& points, Color c);
    void StrokePolyCached(const std::string& key, const std::vector<D2D1_POINT_2F>& points, bool closed,
                          Color c, float width = 1.6f);
    void StrokeCircle(float cx, float cy, float radius, Color c, float width = 1.6f);
    void FillCircle(float cx, float cy, float radius, Color c);
    // 角度制，0° 指向右侧，顺时针递增（与屏幕坐标一致）
    void StrokeArc(float cx, float cy, float radius, float startDeg, float endDeg, Color c,
                   float width = 1.6f);
    // 网页版 body 的 36px 网格底纹
    void Grid(Rect r, float step, Color c);

    // data:image/png;base64,... 的懒解码与缓存；失败返回 nullptr（含缓存空结果）
    ID2D1Bitmap* DataUrlImage(const std::string& dataUrl);
    // resources.rc 里内嵌的 PNG（品牌图标、默认皮肤）按资源 ID 取图
    ID2D1Bitmap* ResourceImage(int resourceId);
    void Image(ID2D1Bitmap* bmp, Rect r);
    // 取图片的一部分（皮肤贴图裁头像用）
    void ImagePart(ID2D1Bitmap* bmp, Rect src, Rect dst);
    bool HasTarget() const { return target_ != nullptr; }

    // ---- 液态玻璃真模糊（H-1a）
    // 把接下来的绘制（仅背景 DrawScenery）重定向到低分辨率软件离屏目标，不打扰主渲染目标。
    bool BeginGlassCapture();
    // 结束离屏绘制，对背景做 CPU 可分离高斯近似模糊（三次盒式滤波），并把结果上传为玻璃底图。
    // blurPx 为逻辑像素强度（0=关闭，0 也视为不需要底图）；失败返回 false，由调用方回退到原半透明玻璃。
    bool EndGlassCapture(int blurPx);
    // 开启/关闭玻璃填充拦截：RGB 与 key 相同的 Fill 先铺模糊底图，再叠加原染色透明度。
    void EnableGlassBackdrop(float logicalWidth, float logicalHeight, Color tintKey);
    // 单页走马灯：模糊底图只按未滚动时的场景缓存一次，绘制时按当前滚动像素做水平环绕采样
    void SetGlassBackdropShift(float logicalPx) { backdropShiftX_ = logicalPx; }
    void DisableGlassBackdrop();
    bool GlassBackdropActive() const { return glassBackdrop_; }
    bool HasGlassBackdrop() const { return backdrop_ != nullptr; }
    float GlassCaptureScale() const { return captureScaleX_; }

    // IME 候选窗定位用：最近一次绘制的输入光标矩形（客户区坐标）
    Rect caret{};
    bool caretVisible = false;

  private:
    void DiscardTarget();
    IDWriteTextFormat* Format(float size, int align, bool bold, bool mono, bool wrap);
    ID2D1SolidColorBrush* Brush(Color c);
    float fontScale_ = 1.0f;  // 设置里的「显示文字大小」(fontScale %)
    float uiScale_ = 1.0f;    // 设置里的「显示大小」(uiScale %)
    void DrawTextImpl(const std::wstring& s, Rect r, Color c, float size, int align, bool bold,
                      bool wrap, bool mono);

    void DrawGlassBackdrop(Rect r);
    struct CachedPath {
        ID2D1PathGeometry* geometry = nullptr;
        unsigned long long hash = 0;
        bool closed = false;
    };
    ID2D1PathGeometry* CachedGeometry(const std::string& key, const std::vector<D2D1_POINT_2F>& points, bool closed);
    bool GlassTintMatches(Color c) const;

    HWND hwnd_ = nullptr;
    ID2D1Factory* factory_ = nullptr;
    ID2D1HwndRenderTarget* hwndTarget_ = nullptr;
    ID2D1RenderTarget* target_ = nullptr;   // 平时 == hwndTarget_；抓取背景时临时指向离屏目标
    ID2D1RenderTarget* offscreenTarget_ = nullptr;
    IWICBitmap* captureBitmap_ = nullptr;
    ID2D1Bitmap* backdrop_ = nullptr;       // 模糊后的背景底图（归主目标所有）
    float captureScaleX_ = 1.0f, captureScaleY_ = 1.0f;
    float backdropLogicalW_ = 1.0f, backdropLogicalH_ = 1.0f;
    float backdropShiftX_ = 0.0f;
    bool glassBackdrop_ = false;
    Color glassTint_{};
    bool glassTintSet_ = false;
    IDWriteFactory* dwrite_ = nullptr;
    IWICImagingFactory* wic_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    ID2D1RenderTarget* brushOwner_ = nullptr;
    ID2D1Layer* transitionLayer_ = nullptr;  // 切页过渡的离屏层（归属当前主目标，随目标重建释放）
    float dpi_ = 96.0f;
    float translateX_ = 0.0f, translateY_ = 0.0f;
    unsigned width_ = 0, height_ = 0;
    bool resizePending_ = false;
    std::map<std::wstring, ID2D1Bitmap*> images_;
    std::map<std::string, CachedPath> pathCache_;
    std::map<long long, IDWriteTextFormat*> formats_;
};

// 立即模式控件：每帧重画 + 就地处理输入，状态（焦点、滚动、光标）放在 Ui 里。
class Ui {
  public:
    Gfx* g = nullptr;
    Input* in = nullptr;
    Theme* t = nullptr;

    bool Button(const std::string& id, Rect r, const std::string& label, bool primary = false,
                bool disabled = false);
    bool ButtonW(const std::string& id, Rect r, const std::wstring& label, bool primary = false,
                 bool disabled = false);
    bool Ghost(const std::string& id, Rect r, const std::string& label, bool disabled = false);
    bool Tab(const std::string& id, Rect r, const std::string& label, bool active);
    bool Selectable(const std::string& id, Rect r, bool selected);
    bool Check(const std::string& id, Rect r, bool& value, const std::string& label);
    bool InputText(const std::string& id, Rect r, std::string& text, const std::string& hint,
                   bool password = false);
    // 只做命中判定与点击派发，不画任何东西（自绘按钮用）
    bool ClickArea(const std::string& id, Rect r);

    // 网页版的三类按钮：主操作（实心强调色）、幽灵（描边）、文字（无框）
    bool Primary(const std::string& id, Rect r, const std::string& label, bool disabled = false,
                 float fontSize = 12.0f);
    bool GhostButton(const std::string& id, Rect r, const std::string& label,
                     bool disabled = false, Icon icon = Icon::None, float fontSize = 11.5f);
    bool TextButton(const std::string& id, Rect r, const std::string& label, bool danger = false);

    // 分段控件（深色/浅色这种）：整块等分，选中项实心
    bool Segmented(const std::string& id, Rect r, const std::vector<std::string>& items, int& index);
    // 页面级标签（版本下载/已安装/内容）：带 1px 边框的方块
    bool TabStrip(const std::string& id, Rect r, const std::vector<std::string>& items, int& index);
    // 小标签（正式版/快照/远古/全部）
    bool FilterTab(const std::string& id, Rect r, const std::string& label, bool active);
    // 开关行：整行可点，右侧是 28×16 的拨块
    bool SwitchRow(const std::string& id, Rect r, bool& value);

    void Progress(Rect r, float value);
    void Dot(float cx, float cy, float radius, Color c);
    void Card(Rect r);  // panel 底 + 1px 边

    // 过渡动画：按 id 记住一个值并向 target 缓动，返回当前值（约 100ms 收敛）
    float Animate(const std::string& id, float target, float speed = 18.0f);
    // 还有动画在跑时为 true，绘制层据此把重绘定时器调快
    bool Animating() const { return animating_; }
    void RequestFrames() { animating_ = true; }
    void EndFrame() { animating_ = false; }

    // 行内小按钮：alpha < 1 时整体半透明，配合 Animate 做「悬停才显出」
    bool MiniButton(const std::string& id, Rect r, const std::string& label, bool danger = false,
                    float alpha = 1.0f, float fontSize = 9.0f);
    // 加载骨架：rows 条呼吸灰条，占位代替空白
    void Skeleton(Rect r, int rows, float rowH = 44.0f, float gap = 8.0f);
    // 滑杆：拖动时直接改 value，返回 true 表示这一帧数值变了（松手后再落盘）
    // exponential=true 时按对数映射，内存这类大跨度数值在低端也拖得动
    bool Slider(const std::string& id, Rect r, int& value, int minValue, int maxValue, int step,
                bool exponential = false);
    bool Focused(const std::string& id) const { return focus_ == id; }
    // 自绘控件可据此给按下状态做下沉/变色反馈（与 Hotspot/ClickArea 的 pressedId_ 同步）
    bool Held(const std::string& id) const { return pressedId_ == id; }

    // 返回滚动后的内容起点 y；view 内滚轮有效
    float BeginScroll(const std::string& id, Rect view, float contentHeight);
    void EndScroll();

    const std::string& focus() const { return focus_; }
    void SetFocus(const std::string& id) { focus_ = id; }
    void ClearFocus() { focus_.clear(); }
    bool HasFocus(const std::string& id) const { return focus_ == id; }
    bool AnyFocus() const { return !focus_.empty(); }
    bool ConsumedClick() const { return clickConsumed_; }
    void ResetFrameFlags() {
        pressedId_.clear();
    }

  private:
    bool Hotspot(const std::string& id, Rect r, bool clickable);
    bool InsideClip(float x, float y) const;
    void DrawInputFrame(Rect r, bool hover, bool focused, const std::string& id);

    std::string focus_;
    std::string pressedId_;
    std::string dragId_;
    std::map<std::string, float> scroll_;
    std::map<std::string, int> caret_;
    std::map<std::string, float> anim_;
    ULONGLONG animStamp_ = 0;
    ULONGLONG animLast_ = 0;
    float animDt_ = 0.016f;
    bool animating_ = false;
    bool clickConsumed_ = false;
    float scrollContentY_ = 0;
    int clipDepth_ = 0;
    // 滚动视图的裁剪区：绘制已经裁剪，命中测试也必须遵守，否则滚出视口的旧按钮会
    // 在搜索框/页头位置抢占点击（例如点“搜索”却触发上方滚走的“安装”）。
    std::vector<Rect> clipRects_;
};

std::wstring Widen(const std::string& s);
std::string Narrow(const std::wstring& s);
std::vector<unsigned char> Base64Decode(const std::string& text);

}  // namespace nui
