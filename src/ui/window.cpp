#include "window.h"
#include "interop.h"
#include "uia.h"
#include <imm.h>

namespace vt {

using namespace winrt;

static std::set<Window*> g_windows;
static constexpr wchar_t kClass[] = L"VitrineWindow";

RECT monitorRect(HMONITOR m, bool work) {
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(m, &mi);
    return work ? mi.rcWork : mi.rcMonitor;
}

float monitorScale(HMONITOR m) {
    UINT x = 96, y = 96;
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor")));
    if (fn) fn(m, 0, &x, &y);
    return x / 96.f;
}

void refreshTheme() {
    theme().refresh();
    auto all = g_windows; // handlers may open or close windows
    for (auto* w : all) if (g_windows.count(w)) {
        if (w->glass) w->glass->applyTheme();
        w->onThemeChanged();
        w->invalidate();
    }
}

// ---- Window ----------------------------------------------------------------------------

Window::~Window() { destroy(); }

void Window::create(const WindowOptions& o, const RECT& r) {
    static bool registered = [] {
        WNDCLASSEXW wc{ sizeof wc };
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        wc.lpszClassName = kClass;
        return RegisterClassExW(&wc) != 0;
    }();
    (void)registered;
    clickThrough_ = o.clickThrough;
    DWORD ex = o.exStyle | WS_EX_NOREDIRECTIONBITMAP | (o.topmost ? WS_EX_TOPMOST : 0) | (o.noActivate ? WS_EX_NOACTIVATE : 0) |
               (o.clickThrough ? WS_EX_TRANSPARENT | WS_EX_LAYERED : 0);
    hwnd = CreateWindowExW(ex, kClass, o.title.c_str(), o.style, r.left, r.top, r.right - r.left, r.bottom - r.top, o.owner, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd) throw_last_error();
    g_windows.insert(this);
    scale = GetDpiForWindow(hwnd) / 96.f;
    BOOL on = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_HOSTBACKDROPBRUSH, &on, sizeof on);
    auto& g = Gfx::get();
    check_hresult(g.compositor.as<abi::ICompositorDesktopInterop>()->CreateDesktopWindowTarget(hwnd, FALSE, put_abi(target_)));
    root = g.compositor.CreateContainerVisual();
    root.RelativeSizeAdjustment({ 1, 1 });
    target_.Root(root);
    content.create();
    root.Children().InsertAtTop(content.visual);
    redraw_ = g.redraw.add([this] { invalidate(); });
}

void Window::destroy() {
    if (!hwnd) return;
    *alive_ = false;
    alive_ = std::make_shared<bool>(true);
    Gfx::get().redraw.remove(redraw_);
    g_windows.erase(this);
    if (provider_) { UiaDisconnectProvider(provider_.get()); provider_ = nullptr; }
    HWND h = hwnd;
    hwnd = nullptr;
    SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    content.release();
    glass.reset();
    target_ = nullptr;
    root = nullptr;
    DestroyWindow(h);
}

void Window::addGlass(Glass::Kind kind, float radius, const RectF& r) {
    if (glass) root.Children().Remove(glass->root);
    glass = std::make_unique<Glass>();
    glass->create(kind, radius * scale, scale);
    root.Children().InsertAtBottom(glass->root);
    glass->setRect({ r.l * scale, r.t * scale, r.r * scale, r.b * scale }, false);
    glass->attach(hwnd);
}

void Window::attachContent(wuc::ContainerVisual parent) {
    content.visual.Parent().Children().Remove(content.visual);
    parent.Children().InsertAtTop(content.visual);
}

RectF Window::client() const {
    RECT r{};
    GetClientRect(hwnd, &r);
    return { 0, 0, r.right / scale, r.bottom / scale };
}

POINT Window::toScreen(float x, float y) const {
    POINT p{ static_cast<LONG>(std::lround(x * scale)), static_cast<LONG>(std::lround(y * scale)) };
    ClientToScreen(hwnd, &p);
    return p;
}

RECT Window::toScreen(const RectF& r) const {
    POINT a = toScreen(r.l, r.t), b = toScreen(r.r, r.b);
    return { a.x, a.y, b.x, b.y };
}

void Window::invalidate() {
    if (dirty_ || !hwnd) return;
    dirty_ = true;
    post([this, alive = std::weak_ptr<bool>(alive_)] { if (auto a = alive.lock(); a && *a) paintNow(); });
}

void Window::nextFrame() {
    if (frame_ || !hwnd) return;
    frame_ = true;
    background([this, alive = std::weak_ptr<bool>(alive_)] {
        if (FAILED(DwmFlush())) Sleep(8);
        post([this, alive] { if (auto a = alive.lock(); a && *a) { frame_ = false; paintNow(); } });
    });
}

void Window::letThrough(bool on) {
    LONG ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
    if (!(ex & WS_EX_LAYERED)) { SetWindowLongW(hwnd, GWL_EXSTYLE, ex |= WS_EX_LAYERED); SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA); }
    SetWindowLongW(hwnd, GWL_EXSTYLE, on ? ex | WS_EX_TRANSPARENT : ex & ~WS_EX_TRANSPARENT);
}

bool Glide::step(float to, float periodMs) {
    LARGE_INTEGER now, f;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&f);
    float dt = moving ? std::min(.05f, static_cast<float>(now.QuadPart - last) / static_cast<float>(f.QuadPart)) : .008f;
    last = now.QuadPart;
    float w = 6283.2f / periodMs, d = value - to, k = (speed + w * d) * dt, e = std::exp(-w * dt); // exact for any frame length
    speed = (speed - w * k) * e;
    value = to + (d + k) * e;
    moving = motion() && (std::fabs(value - to) > .002f * std::max(1.f, std::fabs(to)) || std::fabs(speed) > .05f);
    if (!moving) { value = to; speed = 0; }
    return moving;
}

void Window::paintNow() {
    dirty_ = false;
    if (!hwnd) return;
    RECT r;
    GetClientRect(hwnd, &r);
    if (r.right <= 0 || r.bottom <= 0) return;
    content.resize(r.right, r.bottom);
    content.draw(scale, [&](Canvas& c) {
        controls_.clear();
        Ui ui(c, *this);
        paint(ui);
    });
    if (editing && !find(focus)) editing = nullptr;
}

void Window::show(bool activate) {
    paintNow();
    ShowWindow(hwnd, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    if (activate) SetForegroundWindow(hwnd);
}

void Window::hide() {
    hideTooltip();
    hover.clear();
    press.clear();
    ShowWindow(hwnd, SW_HIDE);
}

const Control* Window::find(const std::string& id) const {
    if (!id.empty()) for (auto& c : controls_) if (c.id == id) return &c;
    return nullptr;
}

const Control* Window::at(float x, float y) const {
    for (auto it = controls_.rbegin(); it != controls_.rend(); ++it)
        if (it->enabled && it->role != Role::Text && it->role != Role::Group && it->r.contains(x, y)) return &*it;
    return nullptr;
}

bool Window::activate(const std::string& id) {
    auto* c = find(id);
    if (!c || !c->enabled) return false;
    if (c->click) { auto f = c->click; f(); return true; }
    return false;
}

void Window::setFocus(const std::string& id, bool showRing) {
    focus = id;
    ring = showRing;
    auto* c = find(id);
    if (!c || c->role != Role::Edit) editing = nullptr;
    invalidate();
    if (provider_ && !id.empty()) notifyFocus(*this, alive_, id);
}

void Window::cycleFocus(bool back) {
    std::vector<std::string> ids;
    for (auto& c : controls_) if (c.focusable && c.enabled) ids.push_back(c.id);
    if (ids.empty()) return;
    auto it = std::find(ids.begin(), ids.end(), focus);
    size_t n = ids.size(), i = it == ids.end() ? (back ? n - 1 : 0) : (static_cast<size_t>(it - ids.begin()) + (back ? n - 1 : 1)) % n;
    setFocus(ids[i]);
}

void Window::moveFocus(int dx, int dy) {
    auto* from = find(focus);
    if (!from) { cycleFocus(false); return; }
    const Control* best = nullptr;
    float score = 1e9f;
    for (auto& c : controls_) {
        if (!c.focusable || !c.enabled || c.id == focus) continue;
        float x = c.r.cx() - from->r.cx(), y = c.r.cy() - from->r.cy();
        float along = dx ? x * dx : y * dy, across = std::fabs(dx ? y : x);
        if (along <= 1) continue;
        float overlap = dx ? std::min(c.r.b, from->r.b) - std::max(c.r.t, from->r.t) : std::min(c.r.r, from->r.r) - std::max(c.r.l, from->r.l);
        float s = along + across * 2 + (overlap > 0 ? 0 : 400);
        if (s < score) { score = s; best = &c; }
    }
    if (best) setFocus(best->id);
}

bool Window::defaultKey(int vk, bool ctrl, bool shift) {
    auto* c = find(focus);
    if (editing && editKey(vk, ctrl, shift)) return true;
    switch (vk) {
    case VK_TAB: cycleFocus(shift); return true;
    case VK_LEFT: case VK_RIGHT:
        if (c && c->role == Role::Slider && c->change) {
            auto f = c->change;
            f(std::clamp(c->number + (vk == VK_RIGHT ? c->step : -c->step), c->min, c->max));
            return true;
        }
        moveFocus(vk == VK_RIGHT ? 1 : -1, 0);
        return true;
    case VK_UP: moveFocus(0, -1); return true;
    case VK_DOWN: moveFocus(0, 1); return true;
    case VK_RETURN: case VK_SPACE:
        if (!c) return false;
        ring = true;
        if (vk == VK_RETURN && c->doubleClick) { auto f = c->doubleClick; f(); return true; }
        return activate(c->id);
    case VK_APPS:
        if (c && c->context) { auto f = c->context; f(toScreen(c->r.cx(), c->r.cy())); return true; }
        return false;
    case VK_F10:
        return shift && defaultKey(VK_APPS, false, false);
    }
    return false;
}

// ---- Text editing ----------------------------------------------------------------------

static constexpr TextStyle kEditStyle{ 14 };

void Window::editNotify() { invalidate(); if (auto f = editChanged) f(); }

int Window::editHit(float x) const {
    auto l = Gfx::get().layout(editing->text, kEditStyle, 10000, 30);
    BOOL trail, in;
    DWRITE_HIT_TEST_METRICS m;
    l->HitTestPoint(x - editRect_.l + editing->scroll, 5, &trail, &in, &m);
    return std::min<int>(static_cast<int>(m.textPosition + (trail ? m.length : 0)), static_cast<int>(editing->text.size()));
}

static bool copyText(HWND h, const std::wstring& s) {
    if (!OpenClipboard(h)) return false;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (g) {
        memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(g);
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
    return true;
}

static void insertText(EditState& e, const std::wstring& s) {
    int a = std::min(e.caret, e.anchor), b = std::max(e.caret, e.anchor);
    e.text.replace(a, b - a, s);
    e.caret = e.anchor = a + static_cast<int>(s.size());
}

bool Window::editKey(int vk, bool ctrl, bool shift) {
    auto& e = *editing;
    int n = static_cast<int>(e.text.size());
    auto word = [&](int from, int dir) {
        int i = from;
        auto space = [&](int k) { return iswspace(e.text[k]) || iswpunct(e.text[k]); };
        if (dir < 0) { while (i > 0 && space(i - 1)) --i; while (i > 0 && !space(i - 1)) --i; }
        else { while (i < n && !space(i)) ++i; while (i < n && space(i)) ++i; }
        return i;
    };
    auto step = [&](int from, int dir) {
        int i = std::clamp(from + dir, 0, n);
        if (i > 0 && i < n && IS_LOW_SURROGATE(e.text[i]) && IS_HIGH_SURROGATE(e.text[i - 1])) i += dir;
        return i;
    };
    auto move = [&](int to) { e.caret = to; if (!shift) e.anchor = to; invalidate(); return true; };
    switch (vk) {
    case VK_LEFT: return move(ctrl ? word(e.caret, -1) : !shift && e.caret != e.anchor ? std::min(e.caret, e.anchor) : step(e.caret, -1));
    case VK_RIGHT: return move(ctrl ? word(e.caret, 1) : !shift && e.caret != e.anchor ? std::max(e.caret, e.anchor) : step(e.caret, 1));
    case VK_HOME: return move(0);
    case VK_END: return move(n);
    case VK_BACK: case VK_DELETE:
        if (e.caret == e.anchor) e.anchor = vk == VK_BACK ? (ctrl ? word(e.caret, -1) : step(e.caret, -1)) : (ctrl ? word(e.caret, 1) : step(e.caret, 1));
        if (e.caret != e.anchor) { insertText(e, L""); editNotify(); }
        return true;
    case VK_SPACE: return true; // arrives as a character
    }
    if (!ctrl) return false;
    int a = std::min(e.caret, e.anchor), b = std::max(e.caret, e.anchor);
    switch (vk) {
    case 'A': e.selectAll(); invalidate(); return true;
    case 'C': case 'X':
        if (a != b && copyText(hwnd, e.text.substr(a, b - a)) && vk == 'X') { insertText(e, L""); editNotify(); }
        return true;
    case 'V':
        if (IsClipboardFormatAvailable(CF_UNICODETEXT) && OpenClipboard(hwnd)) {
            std::wstring s;
            if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* p = static_cast<const wchar_t*>(GlobalLock(h))) { s.assign(p, wcsnlen(p, 4096)); GlobalUnlock(h); }
            CloseClipboard();
            std::replace_if(s.begin(), s.end(), [](wchar_t c) { return c < 32; }, L' ');
            insertText(e, s);
            editNotify();
        }
        return true;
    }
    return false;
}

// ---- Messages --------------------------------------------------------------------------

LRESULT CALLBACK Window::proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        auto* self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->hwnd = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self) return DefWindowProcW(h, m, w, l);
    try { return self->handle(m, w, l); }
    catch (const hresult_error& e) { log(L"message %04X failed: %08X %s", m, static_cast<unsigned>(e.code()), e.message().c_str()); }
    catch (const std::exception& e) { log(L"message %04X failed: %S", m, e.what()); }
    return DefWindowProcW(h, m, w, l);
}

LRESULT Window::handle(UINT m, WPARAM w, LPARAM l) {
    HWND h = hwnd;
    if (m == WM_WINDOWPOSCHANGED && glass) glass->place();
    if (auto r = onMessage(m, w, l)) return *r;
    if (!hwnd) return DefWindowProcW(h, m, w, l); // closed by its own handler
    const float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: {
        // The room for the shadow around a panel lies over the bar. Input there belongs to the bar.
        POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) }, q = p;
        ScreenToClient(hwnd, &q);
        if (GetWindowLongW(hwnd, GWL_STYLE) & WS_POPUP && !hitArea().contains(q.x / scale, q.y / scale)) for (auto* o : g_windows) {
            RECT r{};
            if (o != this && o->passive() && o->visible() && GetWindowRect(o->hwnd, &r) && PtInRect(&r, p)) return HTTRANSPARENT;
        }
        break;
    }
    case WM_PAINT: ValidateRect(hwnd, nullptr); return 0;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED && root) { onSize(); if (hwnd && IsWindowVisible(hwnd)) paintNow(); }
        return 0;
    case WM_DPICHANGED: {
        scale = LOWORD(w) / 96.f;
        auto* r = reinterpret_cast<RECT*>(l);
        onDpi();
        if (hwnd && !(GetWindowLongW(hwnd, GWL_STYLE) & WS_POPUP)) SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        invalidate();
        return 0;
    }
    case WM_MOUSEACTIVATE:
        if (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_NOACTIVATE) return MA_NOACTIVATE;
        break;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) { ring = false; onDeactivate(); if (hwnd) invalidate(); }
        return 0;
    case WM_MOUSEMOVE: {
        if (!tracking_) { TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&t); tracking_ = true; }
        onPointer(x, y);
        if (!hwnd) return 0;
        if (!press.empty()) {
            auto* c = find(press);
            if (!c) return 0;
            if (c->role == Role::Slider && c->change) {
                auto f = c->change;
                float v = c->min + (c->max - c->min) * std::clamp((x - c->r.l - 8) / std::max(1.f, c->r.w() - 16), 0.f, 1.f);
                if (c->done) { held_ = v; nextFrame(); } // only the picture follows; the value is set on release
                else f(v);
            } else if (c->role == Role::Edit && editing) { editing->caret = editHit(x); invalidate(); }
            else if (c->drag && (dragging_ || std::hypot(x - downX_, y - downY_) > 5)) {
                auto f = c->drag;
                if (!dragging_) { dragging_ = true; hideTooltip(); f(downX_, downY_, 0); }
                f(x, y, 1);
            }
            return 0;
        }
        auto* c = at(x, y);
        std::string id = c ? c->id : "";
        if (id != hover) { hover = id; tooltip(c); invalidate(); }
        return 0;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        if (!hover.empty()) { hover.clear(); invalidate(); }
        hideTooltip();
        onLeave();
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        hideTooltip();
        auto* c = at(x, y);
        downX_ = x; downY_ = y;
        if (!c) { press.clear(); if (editing) { editing = nullptr; focus.clear(); invalidate(); } onBackground(x, y, false); return 0; }
        press = c->id;
        SetCapture(hwnd);
        ring = false;
        bool again = m == WM_LBUTTONDBLCLK;
        if (c->focusable) focus = c->id;
        if (c->role == Role::Edit) {
            if (editing) { editing->caret = editHit(x); if (!(w & MK_SHIFT)) editing->anchor = editing->caret; if (again) editing->selectAll(); }
            invalidate();
            return 0;
        }
        editing = nullptr;
        if (c->role == Role::Slider) { SendMessageW(hwnd, WM_MOUSEMOVE, w, l); return 0; }
        if (again && c->doubleClick) { press.clear(); ReleaseCapture(); auto f = c->doubleClick; f(); return 0; }
        invalidate();
        return 0;
    }
    case WM_LBUTTONUP: {
        std::string id = std::exchange(press, {});
        bool dragged = std::exchange(dragging_, false);
        if (GetCapture() == hwnd) ReleaseCapture();
        if (id.empty()) return 0;
        invalidate();
        auto* c = find(id);
        if (!c) return 0;
        if (c->role == Role::Slider && c->done) { auto f = c->done; f(held_); return 0; }
        if (dragged) { if (c->drag) { auto f = c->drag; f(x, y, 2); } return 0; }
        if (c->role != Role::Slider && c->r.contains(x, y)) activate(id);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (!press.empty() && !dragging_) { auto* c = find(press); if (c && c->role == Role::Slider) { press.clear(); invalidate(); } } // taken away in the middle
        if (dragging_) {
            dragging_ = false;
            auto* c = find(std::exchange(press, {}));
            if (c && c->drag) { auto f = c->drag; f(0, 0, 3); }
        }
        return 0;
    case WM_RBUTTONUP: {
        hideTooltip();
        auto* c = at(x, y);
        if (!c) { onBackground(x, y, true); return 0; }
        if (c->focusable) focus = c->id;
        if (c->context) { auto f = c->context; f(toScreen(x, y)); }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(hwnd, &p);
        float n = GET_WHEEL_DELTA_WPARAM(w) / static_cast<float>(WHEEL_DELTA);
        auto* c = at(p.x / scale, p.y / scale);
        if (c && c->role == Role::Slider && c->change) { auto f = c->change; f(std::clamp(c->number + n * c->step, c->min, c->max)); }
        else onWheel(n, p.x / scale, p.y / scale);
        return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
        if (dragging_ && w == VK_ESCAPE) { ReleaseCapture(); return 0; }
        if (onKey(static_cast<int>(w), ctrl, shift, alt)) return 0;
        if (!hwnd) return 0;
        if (!alt && defaultKey(static_cast<int>(w), ctrl, shift)) return 0;
        break;
    }
    case WM_CHAR:
        if (editing && w >= 32 && w != 127) { insertText(*editing, std::wstring(1, static_cast<wchar_t>(w))); editNotify(); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            auto* c = find(hover);
            SetCursor(LoadCursorW(nullptr, c && c->role == Role::Edit ? IDC_IBEAM : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_IME_STARTCOMPOSITION:
        if (editing) if (HIMC imc = ImmGetContext(hwnd)) {
            COMPOSITIONFORM f{ CFS_POINT, { px(editRect_.l), px(editRect_.t) }, {} };
            ImmSetCompositionWindow(imc, &f);
            ImmReleaseContext(hwnd, imc);
        }
        break;
    case WM_DROPFILES: {
        auto drop = reinterpret_cast<HDROP>(w);
        std::vector<std::wstring> files;
        for (UINT i = 0, n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
            std::wstring s(DragQueryFileW(drop, i, nullptr, 0), 0);
            DragQueryFileW(drop, i, s.data(), static_cast<UINT>(s.size() + 1));
            files.push_back(std::move(s));
        }
        DragFinish(drop);
        onDrop(files);
        return 0;
    }
    case WM_GETOBJECT:
        if (static_cast<long>(l) == static_cast<long>(UiaRootObjectId) && !(GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TRANSPARENT)) {
            if (!provider_) provider_ = createProvider(*this, alive_);
            return UiaReturnRawElementProvider(hwnd, w, l, provider_.get());
        }
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- Controls --------------------------------------------------------------------------

bool Ui::hot(const std::string& id) const { return win.hover == id && win.press.empty(); }
bool Ui::pressed(const std::string& id) const { return win.press == id; }
std::optional<float> Ui::held(const std::string& id) const { auto* c = win.find(id); return pressed(id) && (!c || c->done) ? std::optional(win.held_) : std::nullopt; }
bool Ui::focused(const std::string& id) const { return win.ring && win.focus == id; }
Control& Ui::add(Control c) { win.controls_.push_back(std::move(c)); return win.controls_.back(); }

void Ui::label(std::wstring_view s, const RectF& r, const TextStyle& st, std::optional<Color> c) {
    text(s, r, c.value_or(theme().text), st);
    Control k;
    k.id = "label" + std::to_string(win.controls_.size());
    k.r = r;
    k.role = Role::Text;
    k.name = s;
    k.focusable = false;
    add(std::move(k));
}

void Ui::focusRing(const RectF& r, float radius) { strokeRound(r.inset(-2), radius + 2, theme().focus, 2); }

Control& Ui::button(const std::string& id, const RectF& r, const std::string& ic, const std::wstring& label, std::function<void()> click, const ButtonStyle& s) {
    auto& t = theme();
    bool h = hot(id), p = pressed(id);
    Color fg = s.primary ? t.onAccent : t.text;
    float glow = ease("hover:" + id, p ? 1.4f : h ? 1.f : 0.f, 180); // hover and press fade instead of switching
    if (s.primary) fillRound(r, s.radius, mix(t.accent, rgb(0x000000), std::max(0.f, glow) * .12f));
    else {
        if (s.filled) fillRound(r, s.radius, t.fill);
        if (glow > .01f) fillRound(r, s.radius, alpha(t.fillHover, glow));
    }
    if (t.highContrast && (s.filled || s.primary)) strokeRound(r, s.radius, t.stroke);
    RectF in = r.inset(label.empty() ? 0.f : 10.f, 0);
    if (!ic.empty()) {
        if (label.empty()) icon(ic, RectF::xywh(r.cx() - s.iconSize / 2, r.cy() - s.iconSize / 2, s.iconSize, s.iconSize), fg);
        else if (s.align == Align::Center) {
            float w = Gfx::get().measure(label, { s.text, 500 }) + s.iconSize + 6;
            in = RectF::xywh(r.cx() - w / 2, r.t, w, r.h());
            icon(ic, in.takeLeft(s.iconSize, 6), fg);
        } else icon(ic, in.takeLeft(s.iconSize, 9), fg);
    }
    if (!label.empty()) text(label, in, fg, { s.text, 500, s.align });
    if (focused(id)) focusRing(r, s.radius);
    Control c;
    c.id = id; c.r = r; c.name = label; c.click = std::move(click);
    return add(std::move(c));
}

float Ui::ease(const std::string& id, float to, float periodMs) {
    auto [it, fresh] = win.eased_.try_emplace(id);
    auto& g = it->second;
    if (fresh) g.value = to;
    if (g.value != to || g.moving) if (g.step(to, periodMs * 1.2f / 1.15f)) win.nextFrame();
    return g.value;
}

Control& Ui::toggle(const std::string& id, const RectF& r, const std::wstring& name, bool on, std::function<void()> click) {
    auto& t = theme();
    if (r.w() > 60) text(name, { r.l, r.t, r.r - 52, r.b }, t.text, { 13 });
    RectF k = RectF::xywh(r.r - 38, r.cy() - 11, 38, 22);
    float at = ease("toggle:" + id, on ? 1.f : 0.f, 300), wide = ease("held:" + id, pressed(id) ? 4.f : 0.f, 200);
    fillRound(k, 11, mix(t.fillPress, t.accent, std::clamp(at, 0.f, 1.f)));
    if (t.highContrast) strokeRound(k, 11, t.stroke);
    float x = k.l + 2 + at * (k.w() - 22 - wide);
    fillRound(RectF::xywh(x, k.t + 2.6f, 18 + wide, 18), 9, rgb(0x000000, .16f));
    fillRound(RectF::xywh(x, k.t + 2, 18 + wide, 18), 9, t.highContrast ? t.text : rgb(0xFFFFFF));
    if (focused(id)) focusRing(k, 11);
    Control c;
    c.id = id; c.r = r; c.role = Role::Toggle; c.name = name; c.on = on; c.click = std::move(click);
    return add(std::move(c));
}

void Ui::segments(const std::string& id, const RectF& r, const std::vector<std::pair<std::string, std::wstring>>& options, const std::string& current, std::function<void(const std::string&)> set) {
    auto& t = theme();
    fillRound(r, 7, t.fill);
    float w = (r.w() - 4) / static_cast<float>(options.size());
    size_t on = options.size();
    for (size_t i = 0; i < options.size(); ++i) if (options[i].first == current) on = i;
    if (on < options.size()) {
        RectF thumb = RectF::xywh(r.l + 2 + ease("segment:" + id, static_cast<float>(on), 300) * w, r.t + 2, w, r.h() - 4);
        fillRound(thumb.offset(0, .8f), 5.5f, rgb(0x000000, .14f));
        fillRound(thumb, 5.5f, t.highContrast ? t.accent : t.dark ? rgb(0x69696E) : rgb(0xFFFFFF));
    }
    for (size_t i = 0; i < options.size(); ++i) {
        RectF b = RectF::xywh(r.l + 2 + i * w, r.t + 2, w, r.h() - 4);
        std::string cid = "choice:" + id + ":" + options[i].first;
        text(options[i].second, b.inset(4, 0), i == on && t.highContrast ? t.onAccent : t.text, { .size = 12, .weight = i == on ? 500 : 400, .align = Align::Center });
        if (focused(cid)) focusRing(b, 5.5f);
        Control c;
        c.id = cid; c.r = b; c.name = options[i].second; c.selected = i == on; c.value = i == on ? L"Selected" : L"";
        c.click = [set, v = options[i].first] { set(v); };
        add(std::move(c));
    }
}

// Minimize, maximize and close stand at the right and look as in every other window of Windows 11.
void Ui::windowButtons(RectF& bar, bool canResize, const char* closeId) {
    auto& t = theme();
    const float s = win.scale, wide = 46, high = std::min(bar.h(), 48.f);
    bool zoomed = IsZoomed(win.hwnd) != 0, front = GetActiveWindow() == win.hwnd || GetForegroundWindow() == win.hwnd;
    auto button = [&](const char* id, const wchar_t* name, UINT cmd, auto glyph) {
        RectF r = bar.takeRight(wide);
        r.b = r.t + high;
        bool close = cmd == SC_CLOSE, hot = win.hover == id || win.press == id, down = win.press == id;
        Color c = front || hot ? t.text : t.dim;
        if (hot) {
            Color back = close && !t.highContrast ? rgb(0xC42B1C, down ? .9f : 1) : down ? t.fillPress : t.fill;
            if (canResize) fill(r, back); else fillRound(r, 7, back); // Windows rounds the corner of a real window
            if (close && !t.highContrast) c = rgb(0xFFFFFF);
        }
        // Lines one pixel wide that lie on whole pixels stay sharp at every scale.
        float n = std::max(1.f, std::round(s)), mid = std::fmod(n, 2.f) / 2, half = std::round(5 * s) / s, x = (std::floor(r.cx() * s) + mid) / s, y = (std::floor(r.cy() * s) + mid) / s, w = n / s;
        glyph(x, y, half, w, c);
        if (focused(id)) focusRing(r.inset(3), 4);
        Control k;
        k.id = id; k.r = r; k.name = name;
        k.click = [h = win.hwnd, cmd] { PostMessageW(h, cmd == SC_CLOSE ? WM_CLOSE : WM_SYSCOMMAND, cmd == SC_CLOSE ? 0 : cmd, 0); };
        add(std::move(k));
    };
    button(closeId, L"Close", SC_CLOSE, [&](float x, float y, float h, float w, Color c) { line(x - h, y - h, x + h, y + h, c, w * 1.1f); line(x + h, y - h, x - h, y + h, c, w * 1.1f); });
    if (!canResize) return;
    button("maximize", zoomed ? L"Restore" : L"Maximize", zoomed ? SC_RESTORE : SC_MAXIMIZE, [&](float x, float y, float h, float w, Color c) {
        if (!zoomed) { strokeRound(RectF{ x - h, y - h, x + h, y + h }.inset(-w / 2), 2, c, w); return; }
        float d = std::round(2 * s) / s;
        strokeRound(RectF{ x - h, y - h + d, x + h - d, y + h }.inset(-w / 2), 2, c, w);
        polyline({ { x - h + 2 * d, y - h }, { x + h - d, y - h }, { x + h, y - h + d }, { x + h, y + h - 2 * d } }, c, w);
    });
    button("minimize", L"Minimize", SC_MINIMIZE, [&](float x, float y, float h, float w, Color c) { line(x - h, y, x + h, y, c, w); });
}

Control& Ui::slider(const std::string& id, const RectF& r, const std::wstring& name, float v, float lo, float hi, std::function<void(float)> change, std::function<void(float)> done) {
    auto& t = theme();
    if (done && pressed(id)) v = win.held_;
    float f = hi > lo ? std::clamp((v - lo) / (hi - lo), 0.f, 1.f) : 0;
    float half = done ? ease("track:" + id, pressed(id) ? 3.5f : 2.f, 220) : 2; // thicker while it is held
    RectF track = RectF::xywh(r.l + 8, r.cy() - half, r.w() - 16, 2 * half);
    fillRound(track, half, t.fillPress);
    float x = track.l + track.w() * f, k = ease("knob:" + id, pressed(id) ? 9.5f : hot(id) ? 8.5f : 8.f, 200);
    fillRound({ track.l, track.t, std::max(x, track.l + 4), track.b }, half, t.accent);
    circle(x, r.cy() + .8f, k + .4f, rgb(0x000000, .20f));
    circle(x, r.cy(), k, t.highContrast ? t.accent : rgb(0xFFFFFF));
    if (focused(id)) focusRing(r.inset(0, r.h() / 2 - 11), 11);
    Control c;
    c.id = id; c.r = r; c.role = Role::Slider; c.name = name; c.number = v; c.min = lo; c.max = hi; c.step = (hi - lo) / 20; c.change = std::move(change); c.done = std::move(done);
    return add(std::move(c));
}

Control& Ui::edit(const std::string& id, const RectF& r, const std::wstring& name, EditState& e, const std::wstring& hint, std::function<void()> changed, const std::string& ic) {
    auto& t = theme();
    bool active = win.focus == id;
    float ring = ease("field:" + id, active ? 1.f : 0.f, 240), corner = std::min(10.f, r.h() * .28f);
    fillRound(r, corner, t.fill);
    strokeRound(r, corner, t.stroke);
    if (ring > .01f) strokeRound(r.inset(-2.5f * ring), corner + 2.5f * ring, alpha(t.accent, .55f * ring), 3);
    RectF in = r.inset(10, 0);
    if (!ic.empty()) icon(ic, in.takeLeft(17, 8), t.dim);
    if (active) { win.editing = &e; win.editChanged = changed; win.editRect_ = in; }
    auto l = Gfx::get().layout(e.text, kEditStyle, 10000, in.h());
    auto x = [&](int pos) { float px = 0, py = 0; DWRITE_HIT_TEST_METRICS m; l->HitTestTextPosition(pos, FALSE, &px, &py, &m); return px; };
    float cx = x(e.caret);
    if (cx - e.scroll > in.w() - 4) e.scroll = cx - in.w() + 4;
    if (cx < e.scroll) e.scroll = cx;
    clip(in);
    if (active && e.caret != e.anchor) {
        float a = x(std::min(e.caret, e.anchor)), b = x(std::max(e.caret, e.anchor));
        fillRound({ in.l + a - e.scroll, r.cy() - 10, in.l + b - e.scroll, r.cy() + 10 }, 3, alpha(t.accent, .45f));
    }
    if (e.text.empty()) text(hint, in, t.dim, kEditStyle);
    else dc->DrawTextLayout({ in.l - e.scroll, in.t }, l.get(), brush(t.text), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    if (active) fill(RectF::xywh(in.l + cx - e.scroll, r.cy() - 9, 1.5f, 18), t.accent);
    unclip();
    Control c;
    c.id = id; c.r = r; c.role = Role::Edit; c.name = name; c.value = e.text;
    return add(std::move(c));
}

void Ui::progress(const RectF& r, float v, Color c) {
    fillRound(r, r.h() / 2, theme().fillPress);
    v = std::clamp(v, 0.f, 1.f);
    if (v > 0) fillRound({ r.l, r.t, r.l + std::max(r.h(), r.w() * v), r.b }, r.h() / 2, c);
}

void Ui::divider(const RectF& r) { fill(r, theme().stroke); }

// ---- Tooltip ---------------------------------------------------------------------------

namespace {
struct Tip : Window {
    std::wstring text;
    void paint(Ui& ui) override { ui.text(text, client().inset(34), theme().text, { 12, 500, Align::Center }); }
};
std::unique_ptr<Tip> g_tip;
Timer g_tipTimer, g_tipClose;
} // namespace

void hideTooltip() {
    g_tipTimer.stop();
    if (g_tip) { fadeTo(g_tip->root, 0, 90); g_tipClose.start(ms(110) + 1, [] { g_tip.reset(); }, false); }
}

void Window::tooltip(const Control* c) {
    if (!c || c->tip.empty() || menuOpen()) { hideTooltip(); return; }
    RECT r = toScreen(c->r);
    std::wstring s = c->tip;
    g_tipTimer.start(c->quickTip ? 20 : g_tip ? 60 : 500, [=, alive = std::weak_ptr<bool>(alive_)] {
        auto a = alive.lock();
        if (!a || !*a) return;
        g_tipClose.stop();
        HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
        float k = monitorScale(mon);
        RECT area = monitorRect(mon, false);
        int w = static_cast<int>((std::min(Gfx::get().measure(s, { 12, 500 }) + 24, 420.f) + 68) * k), h = static_cast<int>(96 * k);
        int x = std::clamp<int>((r.left + r.right - w) / 2, area.left, area.right - w);
        bool above = r.top > (area.top + area.bottom) / 2;
        int y = above ? r.top - h + static_cast<int>(22 * k) : r.bottom - static_cast<int>(22 * k);
        g_tip = std::make_unique<Tip>();
        g_tip->text = s;
        g_tip->create({ .title = L"", .topmost = true, .noActivate = true, .clickThrough = true }, { x, y, x + w, y + h });
        g_tip->addGlass(Glass::Kind::Frosted, 9, g_tip->client().inset(34));
        g_tip->root.Opacity(0);
        g_tip->show(false);
        fadeTo(g_tip->root, 1, 120);
    }, false);
}

// ---- Menus -----------------------------------------------------------------------------

namespace {
struct Menu;
std::unique_ptr<Menu> g_menu;

struct Menu : Window {
    std::vector<MenuItem> items;
    static constexpr float kRow = 26, kSep = 11, kPad = 5, kMargin = 30;
    bool closing = false, ticks = false;

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = client().inset(kMargin + kPad);
        for (size_t i = 0; i < items.size(); ++i) {
            auto& it = items[i];
            if (it.isSeparator()) { auto s = r.takeTop(kSep); ui.divider(RectF::xywh(s.l + 9, s.cy(), s.w() - 18, 1)); continue; }
            RectF row = r.takeTop(kRow);
            std::string id = "item" + std::to_string(i);
            bool on = it.enabled && (ui.hot(id) || ui.pressed(id) || (ring && focus == id));
            if (on) ui.fillRound(row, 6, t.accent);
            Color fg = on ? t.onAccent : it.enabled ? t.text : alpha(t.dim, .5f);
            RectF in = row.inset(10, 0);
            if (ticks) { RectF ic = in.takeLeft(11, 6); if (it.checked) ui.icon("check", ic, fg, 3); }
            if (!it.shortcut.empty()) ui.text(it.shortcut, in.takeRight(90), on ? fg : t.dim, { 12.5f, 400, Align::End });
            ui.text(it.text, in, fg, { 13, 400 });
            Control c;
            c.id = id; c.r = row; c.role = Role::MenuItem; c.name = it.text; c.enabled = it.enabled; c.on = it.checked;
            c.click = [this, i] { auto f = items[i].click; close(); if (f) post(f); };
            ui.add(std::move(c));
        }
    }
    bool onKey(int vk, bool, bool, bool) override {
        if (vk == VK_ESCAPE || vk == VK_MENU) { close(); return true; }
        if (vk == VK_LEFT || vk == VK_RIGHT) return true;
        return false;
    }
    void onDeactivate() override { close(); }
    RectF hitArea() const override { return client().inset(kMargin); }
    void close(bool giveBack = true);
};
} // namespace

static std::vector<std::pair<std::unique_ptr<Window>, std::unique_ptr<Timer>>> g_retired;

void retire(std::unique_ptr<Window> w, int after) {
    auto* p = w.get();
    if (!p || !p->hwnd) return;
    p->letThrough(true);
    SetWindowTextW(p->hwnd, L"");
    auto timer = std::make_unique<Timer>();
    timer->start(after + 1, [p] {
        post([p] {
            auto it = std::find_if(g_retired.begin(), g_retired.end(), [&](auto& x) { return x.first.get() == p; });
            if (it == g_retired.end()) return;
            auto gone = std::move(*it);
            g_retired.erase(it);
            if (g_retired.empty()) Gfx::get().trim();
        });
    }, false);
    g_retired.push_back({ std::move(w), std::move(timer) });
}

void Menu::close(bool giveBack) {
    if (closing) return;
    closing = true;
    fadeTo(root, 0, 150);
    if (motion()) springTo(root, L"Scale", Num3{ .97f, .97f, 1 }, 260, 1);
    HWND back = GetWindow(hwnd, GW_OWNER);
    bool front = GetForegroundWindow() == hwnd;
    if (menuClosed) menuClosed();
    post([] { if (g_menu && g_menu->closing) retire(std::move(g_menu), ms(160)); });
    // The window fades for a moment longer, and the keyboard must not stay with it.
    if (!front || !giveBack) return;
    if (back && IsWindowVisible(back) && !(GetWindowLongW(back, GWL_EXSTYLE) & WS_EX_NOACTIVATE)) SetForegroundWindow(back);
    else if (giveFocusBack) giveFocusBack();
}

std::function<void()> giveFocusBack, menuClosed;
bool menuOpen() { return g_menu && !g_menu->closing; }
void closeMenu(bool giveBack) { if (g_menu) g_menu->close(giveBack); }

void showMenu(std::vector<MenuItem> items, POINT p, bool above, HWND owner, bool keyboard) {
    hideTooltip();
    while (!items.empty() && items.back().isSeparator()) items.pop_back();
    if (items.empty()) return;
    HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    float k = monitorScale(mon), w = 170, h = 2 * (Menu::kPad + Menu::kMargin);
    bool ticks = std::any_of(items.begin(), items.end(), [](auto& i) { return i.checked; });
    for (auto& i : items) {
        h += i.isSeparator() ? Menu::kSep : Menu::kRow;
        w = std::max(w, Gfx::get().measure(i.text, { 13, 400 }) + 38 + (ticks ? 17 : 0) + (i.shortcut.empty() ? 0 : 94));
    }
    w = std::min(w, 380.f) + 2 * Menu::kMargin;
    RECT area = monitorRect(mon, false);
    int m = static_cast<int>(Menu::kMargin * k), W = static_cast<int>(w * k), H = static_cast<int>(h * k), edge = static_cast<int>(6 * k);
    int x = std::clamp<int>(p.x - m, area.left - m + edge, std::max<int>(area.left - m + edge, area.right - W + m - edge));
    int y = above ? p.y - H + m : p.y - m;
    if (y + H - m > area.bottom) { y = p.y - H + m; above = true; }
    y = std::max<int>(y, area.top - m);
    if (g_menu) { g_menu->close(false); if (g_menu) retire(std::move(g_menu), ms(160)); }
    g_menu = std::make_unique<Menu>();
    auto& menu = *g_menu;
    menu.items = std::move(items);
    menu.ticks = ticks;
    menu.create({ .title = L"Menu", .topmost = true, .owner = owner }, { x, y, x + W, y + H });
    menu.addGlass(Glass::Kind::Frosted, 10, menu.client().inset(Menu::kMargin));
    menu.root.Opacity(0);
    if (motion()) { // it unfolds from the point that was clicked
        menu.root.CenterPoint({ static_cast<float>(std::clamp<int>(p.x - x, m, W - m)), static_cast<float>(above ? H - m : m), 0 });
        menu.root.Scale({ .94f, .9f, 1 });
        springTo(menu.root, L"Scale", Num3{ 1, 1, 1 }, 320, .95f);
    }
    menu.show(true);
    if (keyboard) for (auto& c : menu.controls()) if (c.enabled) { menu.setFocus(c.id); break; }
    fadeTo(menu.root, 1, 150);
}

} // namespace vt
