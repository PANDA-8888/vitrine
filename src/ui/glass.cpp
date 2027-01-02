#include "glass.h"
#include <map>

namespace vt {

using namespace std::chrono;

bool motion() { return !theme().reducedMotion; }
// One tempo for everything that moves. Above 1 is slower.
static constexpr float kPace = 1.35f / 1.15f;
int ms(int v) { return motion() ? static_cast<int>(v * kPace) : 0; }

template <class Anim, class V>
static void spring(wuc::CompositionObject& target, const wchar_t* property, V to, Anim a, float periodMs, float damping) {
    a.FinalValue(to);
    // The system takes its "period" as 1/w of the spring, as measured from recorded frames. Callers give the
    // time of a whole swing, 2 pi/w, which is about how long the movement is seen.
    a.Period(duration_cast<winrt::Windows::Foundation::TimeSpan>(duration<float, std::milli>(std::max(periodMs, 1.f) * kPace / 6.2832f)));
    a.DampingRatio(damping);
    a.StopBehavior(wuc::AnimationStopBehavior::LeaveCurrentValue);
    target.StartAnimation(property, a);
}

void springTo(wuc::CompositionObject t, const wchar_t* p, Num2 to, float period, float damping) { spring(t, p, to, Gfx::get().compositor.CreateSpringVector2Animation(), period, damping); }
void springTo(wuc::CompositionObject t, const wchar_t* p, Num3 to, float period, float damping) { spring(t, p, to, Gfx::get().compositor.CreateSpringVector3Animation(), period, damping); }

void springTo(wuc::CompositionObject t, const wchar_t* p, float to, float period, float damping) { spring(t, p, to, Gfx::get().compositor.CreateSpringScalarAnimation(), period, damping); }

void fadeTo(wuc::Visual v, float opacity, int duration) {
    if (!motion() || duration <= 0) { v.StopAnimation(L"Opacity"); v.Opacity(opacity); return; }
    auto a = Gfx::get().compositor.CreateScalarKeyFrameAnimation();
    a.InsertExpressionKeyFrame(0, L"this.StartingValue");
    a.InsertKeyFrame(1, opacity, Gfx::get().compositor.CreateCubicBezierEasingFunction({ .33f, 0 }, { .3f, 1 }));
    a.Duration(milliseconds(ms(duration)));
    v.StartAnimation(L"Opacity", a);
}

// ---- Still backdrop: the blurred wallpaper of one monitor, shared by all glass on it -----

struct Still { Surface surface; RECT area{}; int version = 0; };
static std::map<HMONITOR, std::unique_ptr<Still>> g_stills;

static std::shared_ptr<lens::Image> blurredWallpaper(const RECT& area) {
    constexpr int k = 8; // the blur hides the lower resolution
    auto full = wallpaperRegion(area);
    if (!full) return {};
    lens::Image shrunk;
    shrunk.w = std::max(1, full->w / k);
    shrunk.h = std::max(1, full->h / k);
    shrunk.px.resize(static_cast<size_t>(shrunk.w) * shrunk.h);
    for (int y = 0; y < shrunk.h; ++y) for (int x = 0; x < shrunk.w; ++x) {
        unsigned r = 0, g = 0, b = 0, n = 0;
        for (int j = y * k; j < std::min(full->h, (y + 1) * k); j += 2) for (int i = x * k; i < std::min(full->w, (x + 1) * k); i += 2, ++n) {
            uint32_t c = full->px[static_cast<size_t>(j) * full->w + i];
            r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255;
        }
        n = std::max(n, 1u);
        float fr = static_cast<float>(r) / n, fg = static_cast<float>(g) / n, fb = static_cast<float>(b) / n, l = .2126f * fr + .7152f * fg + .0722f * fb;
        auto vivid = [&](float v) { return static_cast<uint32_t>(std::clamp(l + (v - l) * 1.6f, 0.f, 255.f)); };
        shrunk.px[static_cast<size_t>(y) * shrunk.w + x] = 0xFF000000u | vivid(fr) << 16 | vivid(fg) << 8 | vivid(fb);
    }
    int radius = std::max(2, shrunk.h / 60);
    for (int pass = 0; pass < 3; ++pass) shrunk = lens::soften(shrunk, radius);
    return std::make_shared<lens::Image>(std::move(shrunk));
}

static void loadStill(HMONITOR m) {
    auto& s = *g_stills.at(m);
    int version = ++s.version;
    background([m, version, area = s.area] {
        auto im = blurredWallpaper(area);
        post([m, version, im] {
            auto it = g_stills.find(m);
            if (!im || it == g_stills.end() || it->second->version != version) return;
            auto& sf = it->second->surface;
            sf.resize(im->w, im->h);
            sf.draw(1, [&](Canvas& c) { c.image(im, RectF::xywh(0, 0, static_cast<float>(im->w), static_cast<float>(im->h))); });
        });
    });
}

static Still& stillFor(HMONITOR m) {
    static bool once = [] { Gfx::get().redraw.add([] { Glass::refreshStill(); }); return true; }();
    (void)once;
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(m, &mi);
    auto& s = g_stills[m];
    if (s && EqualRect(&s->area, &mi.rcMonitor)) return *s;
    if (!s) { s = std::make_unique<Still>(); s->surface.create(); s->surface.brush.Stretch(wuc::CompositionStretch::Fill); }
    s->area = mi.rcMonitor;
    loadStill(m);
    return *s;
}

void Glass::refreshStill() { for (auto& [m, s] : g_stills) loadStill(m); }

void Glass::place() {
    if (!hwnd_ || !still_ || solid_ || theme().liveBackdrop) return;
    POINT o{};
    ClientToScreen(hwnd_, &o);
    auto& s = stillFor(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST));
    shape.InsertVector2(L"Origin", { static_cast<float>(s.area.left - o.x), static_cast<float>(s.area.top - o.y) });
    still_.Size({ static_cast<float>(s.area.right - s.area.left), static_cast<float>(s.area.bottom - s.area.top) });
    if (still_.Brush() != s.surface.brush) still_.Brush(s.surface.brush);
}

void Glass::create(Kind kind, float radius, float scale) {
    auto& c = Gfx::get().compositor;
    kind_ = kind;
    radius_ = radius;
    scale_ = scale;
    root = c.CreateContainerVisual();
    root.RelativeSizeAdjustment({ 1, 1 });
    shape = c.CreatePropertySet();
    shape.InsertVector2(L"Size", { 0, 0 });
    shape.InsertVector2(L"Offset", { 0, 0 });
    shape.InsertVector2(L"Origin", { 0, 0 });
    auto follow = [&](wuc::CompositionObject o, const wchar_t* prop, const wchar_t* expr) {
        auto e = c.CreateExpressionAnimation(expr);
        e.SetReferenceParameter(L"g", shape);
        o.StartAnimation(prop, e);
    };
    shadow_ = c.CreateSpriteVisual();
    root.Children().InsertAtTop(shadow_);
    auto m = format(L"%d", static_cast<int>(shadowMargin()));
    follow(shadow_, L"Size", (L"g.Size + Vector2(" + m + L"*2," + m + L"*2)").c_str());
    follow(shadow_, L"Offset", (L"Vector3(g.Offset.X-" + m + L", g.Offset.Y-" + m + L", 0)").c_str());

    content = c.CreateContainerVisual();
    root.Children().InsertAtTop(content);
    follow(content, L"Size", L"g.Size");
    follow(content, L"Offset", L"Vector3(g.Offset.X, g.Offset.Y, 0)");
    clip_ = c.CreateRoundedRectangleGeometry();
    clip_.CornerRadius({ radius, radius });
    follow(clip_, L"Size", L"g.Size");
    content.Clip(c.CreateGeometricClip(clip_));

    auto layer = [&] {
        auto s = c.CreateSpriteVisual();
        s.RelativeSizeAdjustment({ 1, 1 });
        content.Children().InsertAtTop(s);
        return s;
    };
    backdrop_ = layer();
    still_ = c.CreateSpriteVisual();
    content.Children().InsertAtTop(still_);
    follow(still_, L"Offset", L"Vector3(g.Origin.X - g.Offset.X, g.Origin.Y - g.Offset.Y, 0)");
    if (kind == Kind::Clear) {
        lensSurface_.create();
        lens_ = lensSurface_.visual;
        lensSurface_.brush.Stretch(wuc::CompositionStretch::Fill);
        content.Children().InsertAtTop(lens_);
        lens_.RelativeSizeAdjustment({ 1, 1 });
        lens_.Opacity(0);
    }
    tint_ = layer();

    rim_ = c.CreateShapeVisual();
    root.Children().InsertAtTop(rim_);
    follow(rim_, L"Size", L"g.Size");
    follow(rim_, L"Offset", L"Vector3(g.Offset.X, g.Offset.Y, 0)");
    auto stroke = [&](wuc::CompositionRoundedRectangleGeometry& geo, float width, float inset) {
        geo = c.CreateRoundedRectangleGeometry();
        geo.Offset({ inset, inset });
        float corner = std::max(0.f, radius - inset);
        geo.CornerRadius({ corner, corner });
        auto n = format(L"%.3f", inset * 2);
        follow(geo, L"Size", (L"Max(g.Size - Vector2(" + n + L"," + n + L"), Vector2(0,0))").c_str());
        auto s = c.CreateSpriteShape(geo);
        s.StrokeThickness(width);
        rim_.Shapes().Append(s);
        return s;
    };
    innerStroke_ = stroke(inner_, 3 * scale, 2 * scale);
    outerStroke_ = stroke(outer_, scale, scale / 2);
    applyTheme();
}

void Glass::setRect(const RectF& r, bool animate, float damping, float period) {
    Num2 size{ r.w(), r.h() }, at{ r.l, r.t };
    if (animate && motion()) {
        springTo(shape, L"Size", size, period, damping);
        springTo(shape, L"Offset", at, period, damping);
    } else {
        shape.StopAnimation(L"Size");
        shape.StopAnimation(L"Offset");
        shape.InsertVector2(L"Size", size);
        shape.InsertVector2(L"Offset", at);
    }
}

void Glass::setRadius(float px, bool animate, float period) {
    radius_ = px;
    auto set = [&](wuc::CompositionRoundedRectangleGeometry& g, float r) {
        r = std::max(0.f, r); // the system rejects negative radii
        if (animate && motion()) springTo(g, L"CornerRadius", Num2{ r, r }, period, 1);
        else { g.StopAnimation(L"CornerRadius"); g.CornerRadius({ r, r }); }
    };
    set(clip_, px);
    set(outer_, px - scale_ / 2);
    set(inner_, px - 2 * scale_);
}

void Glass::applyTheme() {
    auto& c = Gfx::get().compositor;
    auto& t = theme();
    bool black = kind_ == Kind::Black;
    solid_ = black || t.reducedTransparency || t.highContrast;
    bool clear = kind_ == Kind::Clear;
    bool live = t.liveBackdrop;
    still_.IsVisible(!solid_ && !live);
    backdrop_.Brush(solid_ || !live ? nullptr : wuc::CompositionBrush(frostBrush(clear && !soft_ ? 2.f * scale_ : 26.f * scale_, clear ? 1.35f : 1.8f)));
    float a = solid_ ? 1.f : clear ? (t.dark ? .40f : .46f) : (t.dark ? .62f : .70f);
    if (clear && !solid_ && wallpaperLuma_ >= 0) {
        // Busy or opposing wallpapers get a stronger tint so that labels keep their contrast.
        float conflict = t.dark ? wallpaperLuma_ : 1 - wallpaperLuma_;
        a = std::clamp(.26f + conflict * .5f, .28f, .70f);
    }
    if (!clear && !solid_ && !live) a = t.dark ? .58f : .66f; // a soft still needs less tint than unknown content
    if (clear && !solid_ && (soft_ || (covered_ && live) || wallpaperLuma_ < 0)) a = std::max(a, t.dark ? .74f : .84f); // unknown content is behind
    Color tint = black && !t.highContrast ? rgb(0x000000) : solid_ ? t.surface : veil_ ? *veil_ : alpha(t.tint, a);
    tint_.Brush(c.CreateColorBrush(uiColor(tint)));
    rim_.IsVisible(!plain_ && (!black || t.highContrast));
    auto gradient = [&](Color from, Color mid, Color to) {
        auto g = c.CreateLinearGradientBrush();
        g.StartPoint({ .1f, 0 });
        g.EndPoint({ .9f, 1 });
        g.ColorStops().Append(c.CreateColorGradientStop(0, uiColor(from)));
        g.ColorStops().Append(c.CreateColorGradientStop(.45f, uiColor(mid)));
        g.ColorStops().Append(c.CreateColorGradientStop(1, uiColor(to)));
        return g;
    };
    if (solid_) {
        outerStroke_.StrokeBrush(c.CreateColorBrush(uiColor(t.stroke)));
        innerStroke_.StrokeBrush(nullptr);
    } else if (t.dark) {
        outerStroke_.StrokeBrush(gradient(rgb(0xFFFFFF, clear ? .46f : .26f), rgb(0xFFFFFF, .13f), rgb(0xFFFFFF, clear ? .28f : .15f)));
        innerStroke_.StrokeBrush(clear ? gradient(rgb(0xFFFFFF, .13f), rgb(0xFFFFFF, 0), rgb(0xFFFFFF, .07f)) : nullptr);
    } else {
        outerStroke_.StrokeBrush(gradient(rgb(0xFFFFFF, .95f), rgb(0xFFFFFF, .40f), rgb(0xFFFFFF, .75f)));
        innerStroke_.StrokeBrush(clear ? gradient(rgb(0xFFFFFF, .35f), rgb(0xFFFFFF, .05f), rgb(0x0B1220, .06f)) : nullptr);
    }
    shadow_.IsVisible(!t.highContrast && !plain_);
    float seen = !veil_ ? 1.f : veil_->a > 0 ? .35f : 0.f; // under a veil, most of what is behind comes through as it is
    still_.Opacity(seen);
    backdrop_.Opacity(seen);
    if (lens_) fadeTo(lens_, usesLens() && !soft_ && !(covered_ && live) && wallpaperLuma_ >= 0 ? 1.f : 0.f);
    rebuildShadow();
    place();
}

void Glass::rebuildShadow() {
    // A nine-grid of soft shadow that is empty inside the shape, so it never muddies the glass.
    int m = static_cast<int>(shadowMargin()), core = static_cast<int>(std::ceil(std::max(radius_, 8 * scale_))) + 1, n = 2 * (m + core) + 2;
    auto im = std::make_shared<lens::Image>();
    im->w = im->h = n;
    im->px.resize(static_cast<size_t>(n) * n);
    bool hole = kind_ != Kind::Black; // the notch is opaque, and its corners change while it grows
    float strength = theme().dark ? .55f : .36f, sigma = 10 * scale_, drop = 5 * scale_, body = static_cast<float>(n - 2 * m);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        float nx, ny;
        float in = lens::roundedDistance(x + .5f - m, y + .5f - m, body, body, radius_, nx, ny);
        float d = -lens::roundedDistance(x + .5f - m, y + .5f - m - drop, body, body, radius_, nx, ny);
        float a = strength * .5f * std::erfc(d / (sigma * 1.4142f)) * (hole ? std::clamp(.5f - in, 0.f, 1.f) : 1.f);
        float edge = static_cast<float>(std::min({ x, y, n - 1 - x, n - 1 - y })) / (4 * scale_);
        im->px[static_cast<size_t>(y) * n + x] = static_cast<uint32_t>(a * std::min(edge, 1.f) * 255 + .5f) << 24;
    }
    if (!shadowSurface_.visual) shadowSurface_.create();
    shadowSurface_.brush.Stretch(wuc::CompositionStretch::Fill);
    shadowSurface_.resize(n, n);
    shadowSurface_.draw(1, [&](Canvas& c) { c.image(im, RectF::xywh(0, 0, static_cast<float>(n), static_cast<float>(n))); });
    auto grid = Gfx::get().compositor.CreateNineGridBrush();
    grid.Source(shadowSurface_.brush);
    grid.SetInsets(static_cast<float>(m + core));
    shadow_.Brush(grid);
}

void Glass::fadeShadow(float opacity, int duration) { fadeTo(shadow_, opacity, duration); }

void Glass::updateLens(const RECT& screen) {
    if (!usesLens()) return;
    lens::Params p;
    p.radius = radius_;
    p.bezel = 17 * scale_;
    p.depth = 24 * scale_;
    p.soften = static_cast<int>(scale_ + .5f);
    int pad = static_cast<int>(40 * scale_), w = screen.right - screen.left, h = screen.bottom - screen.top;
    if (w <= 0 || h <= 0) return;
    // Decoding a large wallpaper takes a noticeable moment, so it stays off the UI thread.
    int version = ++lensVersion_;
    RECT area{ screen.left - pad, screen.top - pad, screen.right + pad, screen.bottom + pad };
    background([=, this, alive = std::weak_ptr<int>(alive_)] {
        auto src = wallpaperRegion(area);
        if (!src) return;
        double sum = 0;
        size_t n = 0;
        for (size_t i = 0; i < src->px.size(); i += 37, ++n) {
            uint32_t c = src->px[i];
            sum += (.2126 * (c >> 16 & 255) + .7152 * (c >> 8 & 255) + .0722 * (c & 255)) / 255;
        }
        float luma = static_cast<float>(sum / std::max<size_t>(n, 1));
        auto out = std::make_shared<lens::Image>(lens::refract(*src, w, h, pad, p));
        post([=, this] {
            if (alive.expired() || version != lensVersion_) return;
            wallpaperLuma_ = luma;
            lensSurface_.resize(w, h);
            lens_.Size({ 0, 0 }); // sized by RelativeSizeAdjustment
            lensSurface_.draw(1, [&](Canvas& c) { c.image(out, RectF::xywh(0, 0, static_cast<float>(w), static_cast<float>(h))); });
            applyTheme();
        });
    });
}

void Glass::setSoft(bool soft) {
    if (soft == soft_) return;
    soft_ = soft;
    applyTheme();
}

void Glass::setCovered(bool covered) {
    if (covered == covered_) return;
    covered_ = covered;
    applyTheme();
}

} // namespace vt
