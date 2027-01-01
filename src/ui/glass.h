// The two glass materials. Clear glass refracts the wallpaper at its rim and is used on the
// dock and island. Frosted glass blurs what is behind it and is used for menus and panels.
// While Windows' own transparency is off, the system hides what is behind a window. Glass that the
// user still wants then shows a blurred still of the wallpaper in its place.
#pragma once
#include "gfx.h"

namespace vt {

class Glass {
public:
    enum class Kind { Clear, Frosted };
    void create(Kind kind, float radiusPx, float scale);
    // Shape in window pixels. Animated changes start from wherever the glass is now.
    void setRect(const RectF& px, bool animate, float damping = .82f);
    void setRadius(float px, bool animate);
    void applyTheme();
    // Tells the glass where its window is, for the still backdrop.
    void attach(HWND h) { hwnd_ = h; place(); }
    void place();
    static void refreshStill(); // the wallpaper changed
    // Refreshes the lens from the wallpaper. `screen` is the glass rectangle in screen pixels.
    void updateLens(const RECT& screen);
    // True while a window sits behind clear glass: the live backdrop replaces the lens.
    void setCovered(bool covered);
    // True while clear glass carries a page of text: what is behind is blurred instead of refracted.
    void setSoft(bool soft);
    bool usesLens() const { return kind_ == Kind::Clear && !solid_; }
    wuc::ContainerVisual root{ nullptr };      // everything
    wuc::ContainerVisual content{ nullptr };   // clipped to the glass shape
    wuc::CompositionPropertySet shape{ nullptr }; // "Size" and "Offset", for expressions that follow the glass
    float shadowMargin() const { return 28 * scale_; }
private:
    void rebuildShadow();
    HWND hwnd_ = nullptr;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    int lensVersion_ = 0;
    Kind kind_ = Kind::Frosted;
    float radius_ = 0, scale_ = 1;
    bool solid_ = false, covered_ = false, soft_ = false;
    wuc::SpriteVisual shadow_{ nullptr }, backdrop_{ nullptr }, still_{ nullptr }, lens_{ nullptr }, tint_{ nullptr };
    wuc::ShapeVisual rim_{ nullptr };
    wuc::CompositionRoundedRectangleGeometry clip_{ nullptr }, outer_{ nullptr }, inner_{ nullptr };
    wuc::CompositionSpriteShape outerStroke_{ nullptr }, innerStroke_{ nullptr };
    Surface lensSurface_, shadowSurface_;
    float wallpaperLuma_ = -1;
};

// Shared motion. Returns false when reduced motion is on and the change must be immediate.
bool motion();
void springTo(wuc::CompositionObject target, const wchar_t* property, Num2 to, float periodMs = 62, float damping = .82f);
void springTo(wuc::CompositionObject target, const wchar_t* property, Num3 to, float periodMs = 62, float damping = .82f);
void fadeTo(wuc::Visual v, float opacity, int ms = 140);
int ms(int value); // zero under reduced motion

} // namespace vt
