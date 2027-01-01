// Direct2D, DirectWrite and the system compositor.
#pragma once
#include "base.h"
#include "../core/lens.h"

namespace vt {

namespace wuc = winrt::Windows::UI::Composition;
using winrt::com_ptr;
using Num2 = winrt::Windows::Foundation::Numerics::float2;
using Num3 = winrt::Windows::Foundation::Numerics::float3;
using Color = D2D1_COLOR_F;
using Pixels = std::shared_ptr<const lens::Image>;

struct RectF {
    float l = 0, t = 0, r = 0, b = 0;
    static RectF xywh(float x, float y, float w, float h) { return { x, y, x + w, y + h }; }
    float w() const { return r - l; }
    float h() const { return b - t; }
    float cx() const { return (l + r) / 2; }
    float cy() const { return (t + b) / 2; }
    bool contains(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
    RectF inset(float d) const { return { l + d, t + d, r - d, b - d }; }
    RectF inset(float dx, float dy) const { return { l + dx, t + dy, r - dx, b - dy }; }
    RectF offset(float x, float y) const { return { l + x, t + y, r + x, b + y }; }
    // Cuts a strip off one side and returns it.
    RectF takeLeft(float n, float gap = 0) { RectF a{ l, t, l + n, b }; l += n + gap; return a; }
    RectF takeRight(float n, float gap = 0) { RectF a{ r - n, t, r, b }; r -= n + gap; return a; }
    RectF takeTop(float n, float gap = 0) { RectF a{ l, t, r, t + n }; t += n + gap; return a; }
    RectF takeBottom(float n, float gap = 0) { RectF a{ l, b - n, r, b }; b -= n + gap; return a; }
    D2D1_RECT_F d2d() const { return { l, t, r, b }; }
};

inline Color rgb(uint32_t hex, float a = 1) { return { (hex >> 16 & 255) / 255.f, (hex >> 8 & 255) / 255.f, (hex & 255) / 255.f, a }; }
inline Color alpha(Color c, float a) { c.a *= a; return c; }
inline Color mix(Color a, Color b, float t) { return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t }; }
winrt::Windows::UI::Color uiColor(Color c);

// Appearance, derived from the Windows light/dark, accent, contrast and accessibility settings.
struct Theme {
    bool dark = true, highContrast = false, reducedMotion = false, reducedTransparency = false;
    bool liveBackdrop = true; // false while Windows' own transparency is off: the system then gives no picture of what is behind
    Color text, dim, accent, onAccent, good, warn, bad;
    Color fill, fillHover, fillPress, stroke, surface, surfaceAlt, tint, focus;
    void refresh();
};
Theme& theme();

enum class Align { Start, Center, End };
struct TextStyle {
    float size = 13;
    int weight = 400;
    Align align = Align::Start;
    bool wrap = false;
    int lines = 1;
    Align vertical = Align::Center;
    bool numeric = false; // fixed-width digits so that clocks do not jitter
};

class Gfx {
public:
    static Gfx& get();
    void init();
    void trim();

    wuc::Compositor compositor{ nullptr };
    wuc::CompositionGraphicsDevice device{ nullptr };
    com_ptr<ID2D1Factory1> d2d;
    com_ptr<IDWriteFactory3> dwrite;
    com_ptr<ID2D1StrokeStyle> roundStroke;
    bool software = false;

    IWICImagingFactory* wic();
    IDWriteTextFormat* textFormat(const TextStyle& s);
    com_ptr<IDWriteTextLayout> layout(std::wstring_view text, const TextStyle& s, float w, float h);
    float measure(std::wstring_view text, const TextStyle& s);
    ID2D1PathGeometry* icon(const std::string& name);
    bool iconFilled(const std::string& name);
    void handleDeviceLost();
    winrt::event<winrt::delegate<>> redraw; // surfaces must be painted again

private:
    void createDevice();
    com_ptr<ID2D1Device> d2dDevice_;
    com_ptr<IDXGIDevice3> dxgi_;
    com_ptr<IWICImagingFactory> wic_;
    std::map<std::tuple<int, int, int, int, int>, com_ptr<IDWriteTextFormat>> formats_;
    std::map<std::string, std::pair<com_ptr<ID2D1PathGeometry>, bool>> icons_;
    winrt::Windows::System::DispatcherQueueController queue_{ nullptr };
};

// Thin drawing helper. Coordinates are in device-independent pixels.
class Canvas {
public:
    ID2D1DeviceContext* dc = nullptr;
    float scale = 1;

    ID2D1SolidColorBrush* brush(Color c);
    void fill(const RectF& r, Color c);
    void fillRound(const RectF& r, float radius, Color c);
    void strokeRound(const RectF& r, float radius, Color c, float width = 1);
    void circle(float x, float y, float radius, Color c);
    void line(float x0, float y0, float x1, float y1, Color c, float width = 1);
    void arc(float cx, float cy, float radius, float from, float to, Color c, float width); // turns, clockwise from the top
    void polyline(const std::vector<D2D1_POINT_2F>& points, Color c, float width, const RectF* fillTo = nullptr);
    void text(std::wstring_view s, const RectF& r, Color c, const TextStyle& st = {});
    void icon(const std::string& name, const RectF& r, Color c, float weight = 1.6f);
    void image(const Pixels& p, const RectF& r, float opacity = 1, float radius = 0, bool cover = false);
    void clip(const RectF& r) { dc->PushAxisAlignedClip(r.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
    void unclip() { dc->PopAxisAlignedClip(); }
private:
    com_ptr<ID2D1SolidColorBrush> brush_;
};

// A sprite whose content is painted with Direct2D.
class Surface {
public:
    wuc::SpriteVisual visual{ nullptr };
    wuc::CompositionSurfaceBrush brush{ nullptr };
    void create();
    void resize(int pxW, int pxH);
    void draw(float scale, const std::function<void(Canvas&)>& paint);
    void release(); // drops GPU memory; the next draw allocates again
    int width() const { return w_; }
    int height() const { return h_; }
private:
    wuc::CompositionDrawingSurface surface_{ nullptr };
    int w_ = 0, h_ = 0, allocW_ = 0, allocH_ = 0;
};

Pixels pixelsFromBitmap(HBITMAP bmp);                       // 32-bit, premultiplied when it has alpha
Pixels pixelsFromIcon(HICON icon, int size);
Pixels pixelsFromMemory(std::string_view bytes, int maxSize = 1024);
Pixels pixelsFromStream(IStream* s, int maxSize);
Pixels shellImage(IShellItem* item, int size, SIIGBF flags = SIIGBF_RESIZETOFIT);

// The part of the desktop wallpaper under `area` (virtual-screen pixels).
Pixels wallpaperRegion(const RECT& area);
// Changes when another picture, position or colour is shown. `slideshow` tells if that can happen by itself.
std::wstring wallpaperKey(bool& slideshow);

// Builds effect brushes for Windows.UI.Composition without a dependency on Win2D.
wuc::CompositionEffectBrush frostBrush(float blur, float saturation);

} // namespace vt
