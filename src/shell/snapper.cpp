#include "snapper.h"
#include "apps.h"
#include "shell.h"
#include "../guard/recover.h"

namespace vt {

using snap::Zone;

static snap::Rect toSnap(const RECT& r) { return { static_cast<int>(r.left), static_cast<int>(r.top), static_cast<int>(r.right), static_cast<int>(r.bottom) }; }

struct Snapper::Preview : Window {
    void build(const RECT& work) {
        create({ .title = L"Snap preview", .noActivate = true, .clickThrough = true }, work);
        addGlass(Glass::Kind::Frosted, 12, { 0, 0, 1, 1 });
        glass->root.Opacity(0);
    }
};

struct Snapper::Pads : Window {
    std::vector<snap::Target> targets;
    RECT area{};
    int active = -1;

    void paint(Ui& ui) override {
        auto& t = theme();
        static const std::map<Zone, RectF> shapes = {
            { Zone::Left, { 0, 0, .5f, 1 } }, { Zone::Right, { .5f, 0, 1, 1 } }, { Zone::Top, { 0, 0, 1, .5f } }, { Zone::Bottom, { 0, .5f, 1, 1 } },
            { Zone::TopLeft, { 0, 0, .5f, .5f } }, { Zone::TopRight, { .5f, 0, 1, .5f } }, { Zone::BottomLeft, { 0, .5f, .5f, 1 } }, { Zone::BottomRight, { .5f, .5f, 1, 1 } },
            { Zone::Maximize, { 0, 0, 1, 1 } }, { Zone::Center, { .17f, .1f, .83f, .9f } }, { Zone::FirstThird, { 0, 0, .333f, 1 } }, { Zone::MiddleThird, { .333f, 0, .667f, 1 } },
            { Zone::LastThird, { .667f, 0, 1, 1 } }, { Zone::FirstTwoThirds, { 0, 0, .667f, 1 } }, { Zone::LastTwoThirds, { .333f, 0, 1, 1 } } };
        bool portrait = area.bottom - area.top > area.right - area.left;
        for (size_t i = 0; i < targets.size(); ++i) {
            auto& p = targets[i].pad;
            RectF r{ (p.l - area.left) / scale, (p.t - area.top) / scale, (p.r - area.left) / scale, (p.b - area.top) / scale };
            bool on = static_cast<int>(i) == active;
            ui.fillRound(r, 18, on ? t.accent : alpha(t.tint, t.highContrast ? 1 : .86f));
            ui.strokeRound(r, 18, on ? t.onAccent : t.highContrast ? t.stroke : alpha(t.text, .30f), on ? 2.f : 1.f);
            RectF m = portrait ? RectF::xywh(r.cx() - 14, r.cy() - 20, 28, 40) : RectF::xywh(r.cx() - 23, r.cy() - 15, 46, 30);
            ui.strokeRound(m, 6, alpha(on ? t.onAccent : t.text, .75f), 1.5f);
            RectF s = shapes.at(targets[i].zone), in = m.inset(3.5f);
            if (portrait && targets[i].zone >= Zone::FirstThird && targets[i].zone <= Zone::LastTwoThirds) s = { s.t, s.l, s.b, s.r };
            ui.fillRound(RectF{ in.l + in.w() * s.l, in.t + in.h() * s.t, in.l + in.w() * s.r, in.t + in.h() * s.b }.inset(.5f), 3, on ? t.onAccent : t.text);
        }
    }
};

Snapper& Snapper::get() { static Snapper* s = new Snapper; return *s; }

void Snapper::start() {
    if (!hooks_.empty() || !Settings::get().flag("snapTargets", true)) return;
    hooks_.push_back(SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, onEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS));
    // Windows' own drag-to-edge docking is paused for this session so that a drop has one outcome.
    // The change is not written to the user's profile, and Win+Arrow keeps working.
    changedDockMoving_ = recover::pauseEdgeDocking();
}

void Snapper::stop() {
    cancel();
    for (auto h : hooks_) UnhookWinEvent(h);
    hooks_.clear();
    if (changedDockMoving_) recover::resumeEdgeDocking();
    changedDockMoving_ = false;
}

void CALLBACK Snapper::onEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG object, LONG, DWORD, DWORD) {
    auto& s = get();
    if (object != OBJID_WINDOW) return;
    try {
        if (ev == EVENT_SYSTEM_MOVESIZESTART) s.begin(h);
        else if (h != s.dragged_) return;
        else if (ev == EVENT_OBJECT_LOCATIONCHANGE) s.move();
        else if (ev == EVENT_SYSTEM_MOVESIZEEND) s.end();
        else if (ev == EVENT_OBJECT_DESTROY) s.cancel();
    } catch (const winrt::hresult_error& e) { log(L"snap targets failed: %08X", static_cast<unsigned>(e.code())); s.cancel(); }
}

static bool primaryButtonDown() { return GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) < 0; }

void Snapper::begin(HWND h) {
    cancel();
    if (!isAppWindow(h) || !primaryButtonDown() || isElevatedWindow(h)) return; // windows we may not move get no targets
    GetCursorPos(&origin_);
    // The pointer shape tells a resize from a move. Its position can't: by now it may have crossed the window's edge.
    CURSORINFO ci{ sizeof ci };
    if (GetCursorInfo(&ci)) for (auto id : { IDC_SIZENS, IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENESW }) if (ci.hCursor == LoadCursorW(nullptr, id)) return;
    startSize_ = frameBounds(h);
    wasZoomed_ = IsZoomed(h);
    dragged_ = h;
    armed_ = true;
    limits_ = {};
    LONG style = GetWindowLongW(h, GWL_STYLE);
    limits_.resizable = (style & WS_THICKFRAME) != 0;
    MINMAXINFO mm{};
    mm.ptMinTrackSize = { GetSystemMetrics(SM_CXMINTRACK), GetSystemMetrics(SM_CYMINTRACK) };
    mm.ptMaxTrackSize = { GetSystemMetrics(SM_CXMAXTRACK), GetSystemMetrics(SM_CYMAXTRACK) };
    DWORD_PTR ignored;
    if (SendMessageTimeoutW(h, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&mm), SMTO_ABORTIFHUNG, 150, &ignored)) {
        RECT full, frame = frameBounds(h);
        GetWindowRect(h, &full);
        int bx = (full.right - full.left) - (frame.right - frame.left), by = (full.bottom - full.top) - (frame.bottom - frame.top);
        limits_.minW = std::max<int>(0, mm.ptMinTrackSize.x - bx);
        limits_.minH = std::max<int>(0, mm.ptMinTrackSize.y - by);
        limits_.maxW = std::max<int>(limits_.minW, mm.ptMaxTrackSize.x - bx);
        limits_.maxH = std::max<int>(limits_.minH, mm.ptMaxTrackSize.y - by);
    }
    windowScale_ = GetDpiForWindow(h) / 96.f;
    DWORD pid, tid = GetWindowThreadProcessId(h, &pid);
    moveHook_ = SetWinEventHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_LOCATIONCHANGE, nullptr, onEvent, pid, tid, WINEVENT_OUTOFCONTEXT);
    // With "Show window contents while dragging" off, the window only moves at the end, so the pointer is followed instead.
    BOOL live = TRUE;
    SystemParametersInfoW(SPI_GETDRAGFULLWINDOWS, 0, &live, 0);
    if (!live) follow_.start(16, [this] { move(); });
}

void Snapper::enter(HMONITOR m) {
    monitor_ = m;
    active_target_ = -1;
    RECT work = Edges::workArea(m);
    float k = monitorScale(m);
    RECT frame = frameBounds(dragged_);
    auto lim = limits_;
    double to = k / windowScale_; // limits follow the window to a monitor with another scale
    auto fix = [&](int& v) { if (v < 1 << 29) v = static_cast<int>(v * to + .5); };
    fix(lim.minW); fix(lim.minH); fix(lim.maxW); fix(lim.maxH);
    int gap = static_cast<int>(std::clamp(Settings::get()["snapGap"].number(8), 0., 40.) * k + .5);
    pads_ = std::make_unique<Pads>();
    pads_->area = work;
    pads_->targets = snap::layout(toSnap(work), k, gap, static_cast<int>((frame.right - frame.left) * to), static_cast<int>((frame.bottom - frame.top) * to), lim);
    preview_ = std::make_unique<Preview>();
    preview_->build(work);
    pads_->create({ .title = L"Snap targets", .topmost = true, .noActivate = true, .clickThrough = true }, work);
    pads_->root.Opacity(0);
    SetWindowPos(preview_->hwnd, dragged_, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW); // just behind the dragged window
    pads_->show(false);
    fadeTo(pads_->root, 1, 130);
}

void Snapper::move() {
    if (!armed_) return;
    POINT p;
    GetCursorPos(&p);
    if (!active_) {
        if (std::hypot(p.x - origin_.x, p.y - origin_.y) < 12 * windowScale_) return;
        RECT f = frameBounds(dragged_);
        bool sized = f.right - f.left != startSize_.right - startSize_.left || f.bottom - f.top != startSize_.bottom - startSize_.top;
        if (sized && !wasZoomed_ && MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST) == MonitorFromPoint(origin_, MONITOR_DEFAULTTONEAREST)) { cancel(); return; } // a resize with a custom pointer
        active_ = true;
    }
    HMONITOR m = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    if (m != monitor_) enter(m);
    int i = snap::hit(pads_->targets, p.x, p.y, static_cast<int>(10 * pads_->scale));
    if (i == active_target_) return;
    auto& g = *preview_->glass;
    auto local = [&](const snap::Rect& r) { auto& a = pads_->area; return RectF{ static_cast<float>(r.l - a.left), static_cast<float>(r.t - a.top), static_cast<float>(r.r - a.left), static_cast<float>(r.b - a.top) }; };
    if (i >= 0) {
        if (active_target_ < 0) g.setRect(local(pads_->targets[i].pad), false);
        g.setRect(local(pads_->targets[i].bounds), true, 1.f);
        fadeTo(g.root, theme().reducedTransparency || !theme().liveBackdrop ? .6f : 1.f, 90); // what is underneath stays visible
    } else fadeTo(g.root, 0, 110);
    active_target_ = pads_->active = i;
    pads_->invalidate();
}

void Snapper::cancel() {
    follow_.stop();
    if (moveHook_) UnhookWinEvent(moveHook_);
    moveHook_ = nullptr;
    armed_ = active_ = false;
    dragged_ = nullptr;
    monitor_ = nullptr;
    active_target_ = -1;
    pads_.reset();
    preview_.reset();
}

static void applyBounds(HWND h, const snap::Rect& want) {
    RECT full, frame = frameBounds(h);
    GetWindowRect(h, &full);
    // The invisible resize border sits outside the bounds that were previewed.
    int l = frame.left - full.left, t = frame.top - full.top, r = full.right - frame.right, b = full.bottom - frame.bottom;
    SetWindowPos(h, nullptr, want.l - l, want.t - t, want.w() + l + r, want.h() + t + b, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

void Snapper::end() {
    HWND h = dragged_;
    move(); // the last pointer position decides
    bool dropped = active_ && active_target_ >= 0 && !primaryButtonDown(); // Escape ends the move with the button still held
    static const bool trace = GetEnvironmentVariableW(L"VITRINE_TRACE", nullptr, 0) != 0;
    if (trace) { POINT p; GetCursorPos(&p); log(L"snap: drag ended at %ld,%ld from %ld,%ld, moved %d, target %d, button %d", p.x, p.y, origin_.x, origin_.y, active_, active_target_, primaryButtonDown()); }
    auto target = dropped ? pads_->targets[active_target_] : snap::Target{};
    cancel();
    if (!dropped) return;
    last = { h, target.bounds, {} };
    applyBounds(h, target.bounds);
    if (target.zone == Zone::Maximize && (GetWindowLongW(h, GWL_STYLE) & WS_MAXIMIZEBOX)) {
        settle_.start(60, [this, h] { ShowWindowAsync(h, SW_MAXIMIZE); settle_.start(200, [this, h] { last.actual = toSnap(frameBounds(h)); }, false); }, false);
        return;
    }
    settle(h, target.bounds, 3);
}

// Apps may adjust themselves after a move, above all when the monitor scale changes, so the
// result is checked and corrected a few times.
void Snapper::settle(HWND h, snap::Rect want, int tries) {
    settle_.start(70, [=, this] {
        if (!IsWindow(h)) return;
        last.actual = toSnap(frameBounds(h));
        if (last.actual == want) return;
        if (tries <= 0) {
            log(L"snap: wanted %d,%d %dx%d but the window chose %d,%d %dx%d", want.l, want.t, want.w(), want.h(), last.actual.l, last.actual.t, last.actual.w(), last.actual.h());
            return;
        }
        applyBounds(h, want);
        settle(h, want, tries - 1);
    }, false);
}

} // namespace vt
