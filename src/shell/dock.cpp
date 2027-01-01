#include "shell.h"
#include "../guard/recover.h"

namespace vt {

using namespace winrt;

// ---- AppBar ----------------------------------------------------------------------------

static constexpr UINT kAppBarMessage = WM_APP + 20;

void AppBar::attach(HWND h, UINT edge, int px) {
    hwnd_ = h;
    edge_ = edge;
    APPBARDATA a{ sizeof a, h, kAppBarMessage };
    registered_ = recover::explorerIsShell() && SHAppBarMessage(ABM_NEW, &a);
    place(px);
}

void AppBar::place(int px) {
    px_ = px;
    if (!hwnd_ || busy_) return;
    busy_ = true; // ABM_SETPOS sends ABN_POSCHANGED to this same window
    RECT mon = monitorRect(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), false);
    if (registered_) {
        APPBARDATA a{ sizeof a, hwnd_, kAppBarMessage, edge_, mon };
        auto strip = [&] { if (edge_ == ABE_TOP) a.rc.bottom = a.rc.top + px_; else a.rc.top = a.rc.bottom - px_; };
        strip();
        SHAppBarMessage(ABM_QUERYPOS, &a);
        strip();
        SHAppBarMessage(ABM_SETPOS, &a);
    } else if (!recover::explorerIsShell()) {
        RECT w = monitorRect(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), true);
        if (edge_ == ABE_TOP) w.top = mon.top + px_; else w.bottom = mon.bottom - px_;
        SystemParametersInfoW(SPI_SETWORKAREA, 0, &w, SPIF_SENDCHANGE);
    }
    busy_ = false;
}

void AppBar::detach() {
    if (registered_) { APPBARDATA a{ sizeof a, hwnd_ }; SHAppBarMessage(ABM_REMOVE, &a); }
    registered_ = false;
}

std::optional<LRESULT> AppBar::message(UINT m, WPARAM w, LPARAM l, const std::function<void()>& moved, const std::function<void(bool)>& fullscreen) {
    if (m == WM_ACTIVATE && registered_) { APPBARDATA a{ sizeof a, hwnd_ }; SHAppBarMessage(ABM_ACTIVATE, &a); return {}; }
    if (m == WM_WINDOWPOSCHANGED && registered_) { APPBARDATA a{ sizeof a, hwnd_ }; SHAppBarMessage(ABM_WINDOWPOSCHANGED, &a); return {}; }
    if (m != kAppBarMessage) return {};
    if (w == ABN_FULLSCREENAPP) fullscreen(l != 0);
    else if (w == ABN_POSCHANGED && !busy_) moved();
    return 0;
}

// ---- Dock ------------------------------------------------------------------------------

static constexpr float kMargin = 28, kBand = 66, kCell = 54, kIcon = 40, kPad = 8, kLift = 10, kTray = 118;

static std::vector<std::wstring> list(const char* key) {
    std::vector<std::wstring> out;
    for (auto& j : Settings::get()[key].items()) out.push_back(widen(j.string()));
    return out;
}
static void saveList(const char* key, const std::vector<std::wstring>& v) {
    Json a = Json::array();
    for (auto& s : v) a.push(narrow(s));
    Settings::get().set(key, std::move(a));
}
static bool same(const std::wstring& a, const std::wstring& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; }
static bool contains(const std::vector<std::wstring>& v, const std::wstring& s) { return std::any_of(v.begin(), v.end(), [&](auto& x) { return same(x, s); }); }

Dock::Item::~Item() { if (holder && holder.Parent()) holder.Parent().Children().Remove(holder); }

void Dock::open() {
    create({ .title = L"Vitrine Dock", .topmost = true, .noActivate = true }, { 0, 0, 10, 10 });
    addGlass(Glass::Kind::Clear, 22, { 0, 0, 1, 1 });
    if (!Settings::get()["pins"].isArray()) {
        // First run: start with what the user is most likely to want. Missing apps are skipped.
        saveList("pins", { L"Microsoft.Windows.Explorer", L"MSEdge", L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel",
                           L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App" });
    }
    bar_.attach(hwnd, ABE_BOTTOM, px(kBand + kLift + 6));
    auto& apps = Apps::get();
    tokens_ = { apps.changed.add([this] { sync(); }), apps.catalogChanged.add([this] { sync(); }), apps.geometryChanged.add([this] { checkCovered(); }) };
    data_ = Hub::get().subscribe({ "volume", "network" }, [this](auto&) { invalidate(); });
    sync(false);
    layout();
    show(false);
    refreshLens();
}

RectF Dock::band() const { return client().inset(kMargin); }

RectF Dock::slot(size_t i) const {
    RectF b = band();
    return RectF::xywh(b.l + kPad + kCell + 9 + i * kCell, b.t, kCell, kBand);
}

void Dock::layout() {
    if (!hwnd) return;
    scale = monitorScale(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    RECT m = monitorRect(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), false);
    float w = 2 * kPad + kCell + 9 + items_.size() * kCell + 9 + kTray + 2 * kMargin, h = kBand + 2 * kMargin;
    int W = px(w), H = px(h), x = (m.left + m.right - W) / 2, y = m.bottom - px(kBand + kLift + kMargin);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, W, H, SWP_NOACTIVATE);
    RectF b = band();
    glass->setRect({ b.l * scale, b.t * scale, b.r * scale, b.b * scale }, false);
}

void Dock::refreshLens() { if (glass) { glass->updateLens(bandRect()); checkCovered(); } }
void Dock::onThemeChanged() { refreshLens(); }
void Dock::onDpi() {
    for (auto& i : items_) { i->icon.release(); i->px = nullptr; loadIcon(*i); }
    addGlass(Glass::Kind::Clear, 22, { 0, 0, 1, 1 });
    bar_.place(px(kBand + kLift + 6));
    layout();
    refreshLens();
}

RECT Dock::bandRect() const { return toScreen(band()); }
RECT Dock::startRect() const { return toScreen(RectF::xywh(band().l + kPad, band().t, kCell, kBand)); }

static bool coveredByWindow(const RECT& area) {
    for (auto& w : Apps::get().windows) {
        RECT r = frameBounds(w.hwnd), x;
        if (!w.minimized && IntersectRect(&x, &r, &area)) return true;
    }
    return false;
}
void Dock::checkCovered() { if (glass) glass->setCovered(coveredByWindow(bandRect())); }
void Island::checkCovered() {
    if (!glass) return;
    RECT r = toScreen(RectF{ client().cx() - 210, 2, client().cx() + 210, expanded_ ? 300.f : 32.f });
    glass->setCovered(coveredByWindow(r));
}

void Dock::sync(bool animate) {
    if (!hwnd || !dragging_.empty()) return; // the order is in the user's hand; the drop syncs again
    auto& apps = Apps::get();
    auto pins = list("pins"), hidden = list("hidden"), order = list("order");
    std::vector<std::unique_ptr<Item>> next;
    auto take = [&](const std::wstring& key) -> Item& {
        for (auto& i : next) if (same(i->key, key)) return *i;
        for (auto& i : items_) if (i && same(i->key, key)) { next.push_back(std::move(i)); next.back()->windows.clear(); return *next.back(); }
        next.push_back(std::make_unique<Item>());
        next.back()->key = key;
        return *next.back();
    };
    for (auto& k : pins) if (!contains(hidden, k) && (!apps.ready() || apps.find(k) || k.find(L":\\") != std::wstring::npos)) take(k).pinned = true;
    for (auto& i : next) i->pinned = contains(pins, i->key);
    for (auto& w : apps.windows) if (!w.app.empty() && !contains(hidden, w.app)) {
        auto& i = take(w.app);
        i.pinned = contains(pins, i.key);
        i.windows.push_back(w);
    }
    auto rank = [&](const std::wstring& k) { for (size_t n = 0; n < order.size(); ++n) if (same(order[n], k)) return n; return order.size(); };
    std::stable_sort(next.begin(), next.end(), [&](auto& a, auto& b) { return rank(a->key) < rank(b->key); });
    bool resized = next.size() != items_.size();
    items_ = std::move(next);
    for (auto& i : items_) {
        i->name = apps.displayName(i->key);
        i->active = std::any_of(i->windows.begin(), i->windows.end(), [&](auto& w) { return w.hwnd == apps.active; });
        i->minimized = !i->windows.empty() && std::all_of(i->windows.begin(), i->windows.end(), [](auto& w) { return w.minimized; });
        if (!i->holder) {
            auto& c = Gfx::get().compositor;
            i->holder = c.CreateContainerVisual();
            i->icon.create();
            i->holder.Children().InsertAtTop(i->icon.visual);
            root.Children().InsertAtTop(i->holder);
            loadIcon(*i);
        }
    }
    if (resized) { layout(); if (IsWindowVisible(hwnd)) refreshLens(); animate = false; }
    hovered_ = -1;
    for (size_t n = 0; n < items_.size(); ++n) {
        auto& i = *items_[n];
        if (i.key == dragging_) continue;
        RectF s = slot(n);
        float side = kIcon * scale;
        Num3 at{ std::round((s.cx() - kIcon / 2) * scale), std::round((s.t + 8) * scale), 0 };
        i.holder.Size({ side, side });
        i.holder.CenterPoint({ side / 2, side, 0 });
        if (animate && motion()) springTo(i.holder, L"Offset", at);
        else { i.holder.StopAnimation(L"Offset"); i.holder.Offset(at); }
        fadeTo(i.holder, i.minimized ? .55f : 1.f);
    }
    invalidate();
}

void Dock::loadIcon(Item& i) {
    auto paintIcon = [this](Item& it) {
        int n = px(kIcon * 1.25f); // drawn larger than shown so that hover growth stays sharp
        it.icon.resize(n, n);
        it.icon.draw(1, [&](Canvas& c) {
            RectF r = RectF::xywh(0, 0, static_cast<float>(n), static_cast<float>(n));
            if (it.px) c.image(it.px, r);
            else { c.fillRound(r.inset(n * .08f), n * .22f, theme().fillPress); c.icon("window", r.inset(n * .24f), theme().text); }
        });
        it.icon.visual.Scale({ .8f, .8f, 1 });
    };
    paintIcon(i);
    if (i.px || i.loading) return;
    i.loading = true;
    Apps::get().icon(i.key, i.windows.empty() ? nullptr : i.windows.front().hwnd, px(kIcon * 1.25f), [this, key = i.key, paintIcon](Pixels p) {
        for (auto& it : items_) if (it->key == key) { it->loading = false; it->px = p; if (p) paintIcon(*it); }
    });
}

void Dock::hoverItem(int n) {
    if (n == hovered_) return;
    auto size = [&](int i, float s) {
        if (i < 0 || i >= static_cast<int>(items_.size())) return;
        auto& v = items_[i]->holder;
        if (motion()) springTo(v, L"Scale", Num3{ s, s, 1 }, 48, .72f); else v.Scale({ 1, 1, 1 });
    };
    size(hovered_, 1);
    size(n, 1.17f);
    hovered_ = n;
}

void Dock::onPointer(float x, float y) {
    if (!dragging_.empty()) return;
    int n = -1;
    for (size_t i = 0; i < items_.size(); ++i) if (slot(i).contains(x, y)) n = static_cast<int>(i);
    hoverItem(n);
}
void Dock::onLeave() { hoverItem(-1); }

static std::wstring focusedId() {
    com_ptr<IUIAutomation> uia;
    com_ptr<IUIAutomationElement> e;
    BSTR s = nullptr;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), uia.put_void())) || FAILED(uia->GetFocusedElement(e.put())) || !e) return {};
    e->get_CurrentAutomationId(&s);
    std::wstring id = s ? s : L"";
    SysFreeString(s);
    return id;
}

void Dock::paint(Ui& ui) {
    auto& t = theme();
    auto& hub = Hub::get();
    RectF b = band();
    RectF s = RectF::xywh(b.l + kPad, b.t, kCell, kBand);
    bool startHot = ui.hot("start") || ui.pressed("start");
    RectF chip = RectF::xywh(s.cx() - 21, s.t + 7, 42, 42);
    ui.fillRound(chip, 13, startHot ? t.accent : alpha(t.accent, t.highContrast ? 1 : .88f));
    ui.icon("logo", chip.inset(9), t.onAccent);
    if (ui.focused("start")) ui.focusRing(chip, 13);
    Control c;
    c.id = "start"; c.r = s; c.name = L"Start"; c.tip = L"Start"; c.click = [this] { openStart(ring); };
    c.context = [](POINT p) { std::vector<MenuItem> m; sessionMenuItems(m); showMenu(std::move(m), p, true, nullptr); };
    ui.add(std::move(c));
    ui.divider(RectF::xywh(s.r + 4, b.t + 15, 1, kBand - 30));

    for (size_t n = 0; n < items_.size(); ++n) {
        auto& i = *items_[n];
        RectF r = slot(n);
        // State is carried by shape as well as colour: bar = active, dots = running, ring = minimized.
        float y = r.b - 8;
        if (i.active) ui.fillRound(RectF::xywh(r.cx() - 10, y - 2, 20, 4), 2, t.accent);
        else if (i.minimized) ui.strokeRound(RectF::xywh(r.cx() - 3.5f, y - 3.5f, 7, 7), 3.5f, t.text, 1.5f);
        else if (i.windows.size() > 1) { ui.circle(r.cx() - 4, y, 2.3f, t.text); ui.circle(r.cx() + 4, y, 2.3f, t.text); }
        else if (!i.windows.empty()) ui.circle(r.cx(), y, 2.5f, t.text);
        std::string id = "app:" + narrow(i.key);
        if (ui.focused(id)) ui.focusRing(r.inset(3, 5), 12);
        Control k;
        k.id = id;
        k.r = r;
        k.name = i.name;
        k.tip = i.windows.size() == 1 && !i.windows[0].title.empty() && i.windows[0].title.find(i.name) == std::wstring::npos ? i.name + L"  ·  " + i.windows[0].title : i.name;
        k.value = i.active ? L"Active" : i.minimized ? L"Minimized" : !i.windows.empty() ? format(L"Running, %zu open", i.windows.size()) : L"Not running";
        k.click = [this, key = i.key] { for (auto& x : items_) if (x->key == key) { clicked(*x); return; } };
        k.context = [this, key = i.key](POINT p) { for (auto& x : items_) if (x->key == key) { menu(*x, p); return; } };
        k.drag = [this, key = i.key](float x, float, int phase) { dragItem(key, x, phase); };
        ui.add(std::move(k));
    }

    RectF tray = RectF{ b.r - kPad - kTray, b.t, b.r - kPad, b.b };
    ui.divider(RectF::xywh(tray.l + 4, b.t + 15, 1, kBand - 30));
    tray.l += 10;
    auto trayButton = [&](const std::string& id, const std::string& icon, const std::wstring& name, std::function<void()> f) {
        RectF r = tray.takeLeft(36);
        auto& k = ui.button(id, RectF::xywh(r.cx() - 17, r.cy() - 17, 34, 34), icon, L"", std::move(f), { .radius = 11, .iconSize = 20 });
        k.name = k.tip = name;
    };
    trayButton("tray", "tray", L"Notification icons", [] {
        // Other apps' notification icons belong to the Windows taskbar, so that is what opens. It
        // takes the dock's place for the moment.
        static Timer step;
        static int ticks;
        auto keys = [](std::initializer_list<WORD> ks) {
            std::vector<INPUT> in;
            for (int up = 0; up < 2; ++up) for (size_t i = 0; i < ks.size(); ++i) {
                INPUT k{}; k.type = INPUT_KEYBOARD;
                k.ki.wVk = *(ks.begin() + (up ? ks.size() - 1 - i : i));
                k.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
                in.push_back(k);
            }
            SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
        };
        auto& sh = Shell::get();
        if (sh.taskbarWanted) return;
        sh.taskbarWanted = true;
        sh.dock.hide();
        recover::eachTaskbar([](HWND h) { ShowWindowAsync(h, SW_SHOWNA); });
        ticks = 0;
        step.start(250, [keys] {
            HWND bar = FindWindowW(L"Shell_TrayWnd", nullptr), fg = GetForegroundWindow();
            wchar_t cls[64] = {};
            if (fg) GetClassNameW(fg, cls, 64);
            // Win+B focuses the notification area, and Enter opens its hidden icons. A taskbar that has
            // just appeared can put the focus on its Start button first, so that is checked.
            static bool opened;
            if (++ticks == 1) opened = false;
            if (!opened && ticks >= 2 && ticks <= 9) {
                if (fg != bar || focusedId() == L"StartButton") { if (ticks % 2 == 0) keys({ VK_LWIN, 'B' }); }
                else { keys({ VK_RETURN }); opened = true; }
            }
            if (ticks < 12 || fg == bar || !wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") || !wcscmp(cls, L"NotifyIconOverflowWindow")) return;
            step.stop();
            auto& s = Shell::get();
            s.taskbarWanted = false;
            s.applySettings();
            if (!s.fullscreen) ShowWindow(s.dock.hwnd, SW_SHOWNOACTIVATE);
        });
    });
    std::wstring net = hub.online ? hub.networkName : L"Not connected";
    trayButton("network", hub.networkKind, net.empty() ? L"Network" : net, [] { ShellExecuteW(nullptr, L"open", L"ms-availablenetworks:", nullptr, nullptr, SW_SHOWNORMAL); });
    trayButton("sound", hub.muted || !hub.hasAudio ? "mute" : "volume", hub.hasAudio ? format(L"Volume %.0f%%", hub.volume * 100) : L"No sound device", [this] { openControls(toScreen(find("sound")->r)); });
}

void Dock::clicked(Item& i) {
    if (i.windows.empty()) {
        if (motion()) { // a short hop confirms the launch immediately
            auto& c = Gfx::get().compositor;
            auto a = c.CreateScalarKeyFrameAnimation();
            float y = (slot(0).t + 8) * scale;
            a.InsertKeyFrame(.35f, y - 12 * scale);
            a.InsertKeyFrame(1, y);
            a.Duration(std::chrono::milliseconds(380));
            i.holder.StartAnimation(L"Offset.Y", a);
        }
        Apps::launch(i.key);
        return;
    }
    if (i.windows.size() == 1) {
        HWND h = i.windows[0].hwnd;
        if (i.active && !i.windows[0].minimized) Apps::minimize(h); else Apps::activate(h);
        return;
    }
    std::vector<MenuItem> m;
    for (auto& w : i.windows) m.push_back({ w.title, w.minimized ? "minimize" : "window", [h = w.hwnd] { Apps::activate(h); }, true, w.hwnd == Apps::get().active });
    RECT r = toScreen(find("app:" + narrow(i.key))->r);
    showMenu(std::move(m), { r.left, r.top }, true, hwnd, ring);
}

void Dock::menu(Item& i, POINT p) {
    std::vector<MenuItem> m;
    auto key = i.key;
    for (auto& w : i.windows) m.push_back({ w.title, w.minimized ? "minimize" : "window", [h = w.hwnd] { Apps::activate(h); } });
    if (!i.windows.empty()) m.push_back(MenuItem::separator());
    m.push_back({ i.windows.empty() ? L"Open" : L"Open new window", "plus", [key] { Apps::launch(key); } });
    m.push_back({ i.pinned ? L"Unpin from dock" : L"Keep in dock", i.pinned ? "unpin" : "pin", [this, key, on = !i.pinned] { setPinned(key, on); } });
    m.push_back({ L"Hide from dock", "hide", [this, key] { setHidden(key, true); } });
    if (!i.windows.empty()) {
        m.push_back(MenuItem::separator());
        std::vector<HWND> hs;
        for (auto& w : i.windows) hs.push_back(w.hwnd);
        m.push_back({ hs.size() > 1 ? L"Close all windows" : L"Close window", "close", [hs] { for (auto h : hs) Apps::close(h); } });
    }
    RECT r = bandRect();
    showMenu(std::move(m), { p.x, r.top - px(6) }, true, hwnd, ring);
}

void Dock::setPinned(const std::wstring& key, bool on) {
    auto pins = list("pins");
    pins.erase(std::remove_if(pins.begin(), pins.end(), [&](auto& k) { return same(k, key); }), pins.end());
    if (on) pins.push_back(key);
    saveList("pins", pins);
    saveOrder();
    sync();
}

void Dock::setHidden(const std::wstring& key, bool on) {
    auto h = list("hidden");
    h.erase(std::remove_if(h.begin(), h.end(), [&](auto& k) { return same(k, key); }), h.end());
    if (on) h.push_back(key);
    saveList("hidden", h);
    sync();
}

void Dock::saveOrder() {
    std::vector<std::wstring> o;
    for (auto& i : items_) o.push_back(i->key);
    for (auto& k : list("order")) if (!contains(o, k)) o.push_back(k); // apps that are not open keep their place at the end
    saveList("order", o);
}

void Dock::dragItem(const std::wstring& key, float x, int phase) {
    auto it = std::find_if(items_.begin(), items_.end(), [&](auto& i) { return i->key == key; });
    if (it == items_.end()) return;
    size_t at = static_cast<size_t>(it - items_.begin());
    if (phase == 0) { dragging_ = key; dragDx_ = x - slot(at).l; hoverItem(-1); return; }
    if (phase >= 2) { dragging_.clear(); if (phase == 2) saveOrder(); sync(); return; }
    float left = std::clamp(x - dragDx_, slot(0).l, slot(items_.size() - 1).l);
    auto& h = (*it)->holder;
    h.StopAnimation(L"Offset");
    h.Offset({ (left + (kCell - kIcon) / 2) * scale, (slot(0).t + 4) * scale, 0 });
    size_t to = static_cast<size_t>(std::clamp((left - slot(0).l + kCell / 2) / kCell, 0.f, items_.size() - 1.f));
    if (to == at) return;
    auto moved = std::move(*it);
    items_.erase(it);
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(to), std::move(moved));
    for (size_t n = 0; n < items_.size(); ++n) if (items_[n]->key != key) {
        Num3 p{ std::round((slot(n).cx() - kIcon / 2) * scale), std::round((slot(n).t + 8) * scale), 0 };
        if (motion()) springTo(items_[n]->holder, L"Offset", p); else items_[n]->holder.Offset(p);
    }
    invalidate();
}

void Dock::focusKeyboard() { SetForegroundWindow(hwnd); setFocus("start"); }

bool Dock::onKey(int vk, bool, bool shift, bool alt) {
    if (vk == VK_ESCAPE) { if (auto h = Apps::get().active) SetForegroundWindow(h); ring = false; invalidate(); return true; }
    if (alt && shift && (vk == VK_LEFT || vk == VK_RIGHT) && focus.rfind("app:", 0) == 0) { // keyboard reordering
        for (size_t n = 0; n < items_.size(); ++n) if ("app:" + narrow(items_[n]->key) == focus) {
            size_t to = vk == VK_LEFT ? n - 1 : n + 1;
            if (to < items_.size()) { std::swap(items_[n], items_[to]); saveOrder(); sync(); }
            break;
        }
        return true;
    }
    return false;
}

std::optional<LRESULT> Dock::onMessage(UINT m, WPARAM w, LPARAM l) {
    return bar_.message(m, w, l, [this] { bar_.place(px(kBand + kLift + 6)); layout(); }, [](bool on) { Shell::get().setFullscreen(on); });
}

} // namespace vt
