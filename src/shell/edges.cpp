// When the menu bar, the notch and the dock are on screen.
//
// The bar owns a strip of the work area, so that ordinary windows and desktop icons stay clear of
// it. While a window is maximized the bar gives that strip up: Windows then lets the window grow
// to the whole screen, and the bar slides away.
#include "shell.h"
#include "widgets.h"

namespace vt {

static HMONITOR primary() { return MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY); }
static std::string mode(const char* key, const char* fallback) { return Settings::get()[key].string(fallback); }
static bool anyButton() { return GetAsyncKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(VK_RBUTTON) < 0 || GetAsyncKeyState(VK_MBUTTON) < 0; }

// Games hide or confine the pointer, and then it means nothing at the edge of the screen.
static bool pointerIsFree() {
    CURSORINFO c{ sizeof c };
    if (GetCursorInfo(&c) && !(c.flags & (CURSOR_SHOWING | 2))) return false; // 2: hidden by touch or pen
    RECT clip;
    GetClipCursor(&clip);
    return clip.right - clip.left >= GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1 && clip.bottom - clip.top >= GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1;
}

// An invisible line of pixels at the edge. It costs nothing until the pointer touches it.
struct Edges::Edge : Window {
    bool top = false;
    Timer dwell, back;
    void onPointer(float, float) override {
        if (dwell.running()) return;
        dwell.start(top ? 170 : 90, [this] {
            POINT p;
            GetCursorPos(&p);
            if (WindowFromPoint(p) == hwnd && !anyButton() && pointerIsFree()) Edges::get().reveal(top);
        }, false);
    }
    void onLeave() override { dwell.stop(); }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM) override {
        if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) return 0;
        if (m != WM_LBUTTONDOWN && m != WM_LBUTTONDBLCLK && m != WM_RBUTTONDOWN && m != WM_MBUTTONDOWN) return {};
        // A press belongs to the app underneath: step aside and repeat it. The release follows by itself.
        dwell.stop();
        ShowWindow(hwnd, SW_HIDE);
        bool left = m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK;
        if (m != WM_MBUTTONDOWN && GetSystemMetrics(SM_SWAPBUTTON)) left = !left;
        INPUT i{};
        i.type = INPUT_MOUSE;
        i.mi.dwFlags = m == WM_MBUTTONDOWN ? MOUSEEVENTF_MIDDLEDOWN : left ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_RIGHTDOWN;
        SendInput(1, &i, sizeof i);
        back.start(600, [] { Edges::get().update(); }, false);
        return 0;
    }
};

Edges& Edges::get() { static Edges* e = new Edges; return *e; }

void Edges::start() {
    for (int i = 0; i < 2; ++i) {
        edges_[i] = std::make_unique<Edge>();
        edges_[i]->top = i == 0;
        edges_[i]->create({ .title = i ? L"Dock edge" : L"Bar edge", .topmost = true, .noActivate = true }, { 0, 0, 1, 1 });
    }
    Apps::get().geometryChanged.add([this] { update(); });
    Apps::get().changed.add([this] { update(); });
    update();
    reveal(false, 2600); // shows where the dock lives
}

void Edges::stop() {
    if (hook_) UnhookWinEvent(hook_);
    hook_ = nullptr;
    soon_.stop(); watch_.stop();
    for (auto& e : edges_) e.reset();
}

// Windows tells nobody when a window is maximized by its own button, except through its location.
// Listening to the thread in front only keeps that quiet.
static std::pair<HWND, int> g_last;
static void CALLBACK moved(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG child, DWORD, DWORD) {
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !h || GetAncestor(h, GA_ROOT) != h) return;
    RECT r{}, m = monitorRect(primary(), false);
    GetWindowRect(h, &r);
    int now = (IsZoomed(h) ? 1 : 0) | (IsIconic(h) ? 2 : 0) | (r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom ? 4 : 0);
    if (g_last == std::pair{ h, now }) return;
    g_last = { h, now };
    Edges::get().updateSoon();
}

// How far a maximized window's frame reaches past the edges of its screen.
static int overhang(const RECT& r, const RECT& m) { return std::clamp<int>((r.right - r.left - (m.right - m.left)) / 2, 0, 40); }

// Gives the bar's strip of the screen to maximized windows, and takes it back afterwards.
void Edges::fit() {
    HMONITOR mon = primary();
    bool yield = false;
    if (mode("barMode", "auto") != "always")
        for (auto& w : Apps::get().windows) if (!w.minimized && IsZoomed(w.hwnd) && MonitorFromWindow(w.hwnd, MONITOR_DEFAULTTONEAREST) == mon) yield = true;
    if (yield == yield_) return;
    yield_ = yield;
    Shell::get().bar.reserve();
    soon_.start(70, [this] { update(); }, false); // the windows change size a moment later
}

RECT Edges::workArea(HMONITOR m) {
    RECT work = monitorRect(m, true);
    if (m == primary() && mode("barMode", "auto") != "hide") work.top = std::max<LONG>(work.top, monitorRect(m, false).top + Shell::get().bar.px(TopBar::kHeight));
    return work;
}

void Edges::update() {
    if (!edges_[0]) return;
    HWND fg = GetForegroundWindow();
    DWORD pid = 0, tid = fg ? GetWindowThreadProcessId(fg, &pid) : 0;
    if (tid && tid != hooked_ && pid != GetCurrentProcessId()) {
        if (hook_) UnhookWinEvent(hook_);
        hook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, moved, pid, tid, WINEVENT_OUTOFCONTEXT);
        hooked_ = tid;
    }
    fit();
    HMONITOR mon = primary();
    RECT m = monitorRect(mon, false);
    auto fills = [&](HWND h, bool& titled) {
        RECT r{};
        if (!GetWindowRect(h, &r) || MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST) != mon) return false;
        if (IsZoomed(h)) { titled = true; return r.top <= m.top - overhang(r, m) + 1; }
        return r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom;
    };
    wchar_t cls[32] = {};
    if (fg) GetClassNameW(fg, cls, 32);
    bool desktop = !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"); // also during Show desktop
    bool was = covered_;
    covered_ = titled_ = false;
    bool t = false;
    if (!desktop) for (auto& w : Apps::get().windows) if (!w.minimized && fills(w.hwnd, t)) covered_ = true;
    titled_ = t;
    touched_ = false; // an ordinary window that was dragged up under the bar
    RECT strip{ m.left, m.top, m.right, m.top + Shell::get().bar.px(TopBar::kHeight) - 2 }, r{}, x{};
    for (auto& w : Apps::get().windows) if (!w.minimized && GetWindowRect(w.hwnd, &r) && IntersectRect(&x, &r, &strip)) touched_ = true;
    if (!covered_ && fullscreenApp_ && fg && !desktop && fills(fg, t)) covered_ = true;
    QUERY_USER_NOTIFICATION_STATE q{};
    game_ = covered_ && SUCCEEDED(SHQueryUserNotificationState(&q)) && q == QUNS_RUNNING_D3D_FULL_SCREEN;
    auto& sh = Shell::get();
    if (was != covered_) { sh.fullscreen = covered_; Widgets::get().visibilityChanged(); }
    apply();
}

void Edges::apply() {
    auto& sh = Shell::get();
    auto bars = mode("barMode", "auto"), docks = mode("dockMode", "hide");
    if (game_) revealed_[0] = revealed_[1] = false;
    bool bar = revealed_[0] || (bars != "hide" && !covered_) || (bars == "always" && !fullscreenApp_ && !game_);
    bool dock = (revealed_[1] || (docks == "always" && !covered_) || (docks == "auto" && !covered_)) && !sh.taskbarWanted;
    if (bar != bar_) slide(true, bar_ = bar);
    if (dock != dock_) slide(false, dock_ = dock);
    sh.bar.surroundings();
    layout();
    if (revealed_[0] || revealed_[1]) watch();
}

void Edges::layout() {
    if (!edges_[0]) return;
    HMONITOR mon = primary();
    RECT m = monitorRect(mon, false);
    float k = monitorScale(mon);
    for (int i = 0; i < 2; ++i) {
        auto& e = *edges_[i];
        if ((i ? dock_ : bar_) || game_ || (i && Shell::get().taskbarWanted)) { if (e.visible()) ShowWindow(e.hwnd, SW_HIDE); continue; }
        if (e.back.running()) continue;
        // The corner above a maximized window's own buttons stays free: people close windows by throwing the pointer there.
        int right = m.right - (i == 0 && titled_ ? static_cast<int>(150 * k) : 0);
        SetWindowPos(e.hwnd, HWND_TOPMOST, m.left, i ? m.bottom - 1 : m.top, right - m.left, 1, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

void Edges::reveal(bool top, int hold) {
    int i = top ? 0 : 1;
    until_[i] = std::max(until_[i], GetTickCount64() + static_cast<ULONGLONG>(std::max(hold, 320)));
    revealed_[i] = true;
    apply();
}

// While something is revealed by the pointer, its leaving is looked for a few times a second.
void Edges::watch() {
    if (watch_.running()) return;
    watch_.start(80, [this] {
        auto& sh = Shell::get();
        RECT m = monitorRect(primary(), false);
        POINT p;
        GetCursorPos(&p);
        ULONGLONG now = GetTickCount64();
        HWND fg = GetForegroundWindow();
        bool menus = menuOpen();
        RECT dock{};
        GetWindowRect(sh.dock.hwnd, &dock);
        bool keep[2] = { menus || flyoutOpen(true) || sh.island.expanded() || fg == sh.bar.hwnd || (p.y < m.top + sh.bar.px(TopBar::kHeight + 6) && p.y >= m.top && p.x >= m.left && p.x < m.right),
                         menus || flyoutOpen(false) || fg == sh.dock.hwnd || sh.dock.busy() || PtInRect(&dock, p) || p.y >= m.bottom - 2 };
        bool change = false;
        for (int i = 0; i < 2; ++i) if (revealed_[i]) {
            if (keep[i]) until_[i] = std::max(until_[i], now + (i ? 350 : 300));
            else if (now >= until_[i]) { revealed_[i] = false; change = true; }
        }
        if (change) apply();
        if (!revealed_[0] && !revealed_[1]) watch_.stop();
    });
}

void Edges::slide(bool top, bool on) {
    auto& sh = Shell::get();
    std::vector<Window*> ws = top ? std::vector<Window*>{ &sh.bar, &sh.island } : std::vector<Window*>{ &sh.dock };
    float away = top ? -static_cast<float>(sh.bar.px(TopBar::kHeight + 8)) : std::ceil((sh.dock.client().b - sh.dock.band().t + 6) * sh.dock.scale); // no further than out of sight, or the gentle start would pass unseen
    auto& gone = gone_[top ? 0 : 1];
    gone.stop();
    if (top && !on) sh.island.collapse();
    for (auto* w : ws) {
        if (!w->hwnd) continue;
        if (on) {
            if (!w->visible()) { w->root.StopAnimation(L"Offset"); w->root.Offset({ 0, motion() ? away : 0, 0 }); }
            w->paintNow();
            SetWindowPos(w->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
        Num3 to{ 0, on ? 0 : away, 0 };
        if (motion()) springTo(w->root, L"Offset", to, on ? 540.f : 500.f, 1); // starts and ends gently
        else { w->root.StopAnimation(L"Offset"); w->root.Offset(to); }
    }
    if (!on) gone.start(ms(560) + 1, [ws] { for (auto* w : ws) if (w->hwnd) w->hide(); }, false);
    if (on && !top) sh.dock.refreshLens();
}

} // namespace vt
