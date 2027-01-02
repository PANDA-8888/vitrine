#include "shell.h"
#include "../guard/recover.h"
#include "../ui/defaults.h"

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

// kGrow and kReach shape the lens under the pointer: how large the nearest icon gets, and how far
// its neighbours feel it.
static constexpr float kSide = 72, kRoom = 52, kBand = 66, kCell = 56, kIcon = 48, kPad = 7, kLift = 6, kGrow = .52f, kReach = 2.7f * kCell, kLine = 17, kBase = 10;
static constexpr int kSharp = 3; // icons are drawn at 3/2 of their size, which is what the lens shows at most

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

Dock::Tile::~Tile() {
    if (holder && holder.Parent()) holder.Parent().Children().Remove(holder);
    if (dot.visual && dot.visual.Parent()) dot.visual.Parent().Children().Remove(dot.visual);
}

// Where the lens moves a point that rests at `c`, in the compositor's own language. The point under
// the pointer stays where it is, so what is pointed at is what gets clicked.
static std::wstring lensShift(const wchar_t* c, float scale) {
    float reach = kReach * scale;
    std::wstring d = format(L"Clamp(%s - l.P, -%.2f, %.2f)", c, reach, reach);
    return format(L"(l.A * %.4f * (%s * .5 + %.4f * Sin(%s * %.8f)))", kGrow, d.c_str(), reach / 6.2831853f, d.c_str(), 3.1415927f / reach);
}

void Dock::setUp(Tile& t, bool grows) {
    auto& c = Gfx::get().compositor;
    t.at = c.CreatePropertySet();
    t.at.InsertScalar(L"C", 0);
    t.at.InsertScalar(L"S", 1);
    t.at.InsertScalar(L"Y", std::round((kRoom + kBand - kBase) * scale));
    t.holder = c.CreateContainerVisual();
    t.icon.create();
    t.icon.brush.Stretch(wuc::CompositionStretch::Fill);
    t.icon.visual.AnchorPoint({ .5f, 1 });
    t.holder.Children().InsertAtTop(t.icon.visual);
    root.Children().InsertAtTop(t.holder);
    auto follow = [&](wuc::CompositionObject o, const wchar_t* property, const std::wstring& expr) {
        auto e = c.CreateExpressionAnimation(expr);
        e.SetReferenceParameter(L"l", lens_);
        e.SetReferenceParameter(L"i", t.at);
        o.StartAnimation(property, e);
    };
    auto x = L"i.C + " + lensShift(L"i.C", scale);
    follow(t.holder, L"Offset", L"Vector3(" + x + L", i.Y, 0)");
    if (!grows) return;
    float reach = kReach * scale;
    auto size = format(L"(i.S * (1 + l.A * %.4f * (.5 + .5 * Cos(Clamp(i.C - l.P, -%.2f, %.2f) * %.8f))))", kGrow, reach, reach, 3.1415927f / reach);
    follow(t.holder, L"Scale", L"Vector3(" + size + L", " + size + L", 1)");
    t.dot.create();
    t.dot.visual.AnchorPoint({ .5f, .5f });
    root.Children().InsertAtTop(t.dot.visual);
    follow(t.dot.visual, L"Offset", format(L"Vector3(%s, %.2f, 0)", x.c_str(), (kRoom + kBand - 5.5f) * scale));
}

void Dock::place(Tile& t, float cx, bool animate) {
    t.cx = cx * scale;
    if (animate && motion()) springTo(t.at, L"C", cx * scale, 420, .82f);
    else { t.at.StopAnimation(L"C"); t.at.InsertScalar(L"C", cx * scale); }
}

void Dock::open() {
    create({ .title = L"Vitrine Dock", .topmost = true, .noActivate = true }, { 0, 0, 10, 10 });
    scale = monitorScale(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    lens_ = Gfx::get().compositor.CreatePropertySet();
    for (auto* p : { L"P", L"A", L"L", L"R" }) lens_.InsertScalar(p, 0);
    buildFixed();
    if (!Settings::get()["pins"].isArray()) {
        // First run: start with what the user is most likely to want. Missing apps are skipped.
        saveList("pins", { L"Microsoft.Windows.Explorer", L"MSEdge", L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel",
                           L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App" });
    }
    followReplacements();
    auto& apps = Apps::get();
    tokens_ = { apps.changed.add([this] { sync(); }), apps.catalogChanged.add([this] { sync(); }), apps.geometryChanged.add([this] { checkCovered(); }) };
    sync(false);
    layout();
    refreshLens();
}

// When an app of ours takes over from a Windows one, it also takes its place in the dock, and gives it
// back when it is turned off. Each change is made once, so what the user pins later stays.
void Dock::followReplacements() {
    auto done = list("replaced");
    bool changed = false;
    for (auto& a : defaults::apps()) {
        auto key = defaults::wide(a.key);
        bool on = defaults::replaces(a), was = contains(done, key);
        if (on == was || (on && GetFileAttributesW(defaults::path(a).c_str()) == INVALID_FILE_ATTRIBUTES)) continue;
        for (auto* name : { "pins", "order", "hidden" }) {
            std::vector<std::wstring> out;
            for (auto& k : list(name)) {
                bool swap = on ? defaults::standIn(k) == &a || defaults::byExe(k) == &a : same(k, a.id);
                auto now = !swap ? k : on ? std::wstring(a.id) : std::wstring(a.replaces[0]);
                if (!contains(out, now)) out.push_back(now);
            }
            saveList(name, out);
        }
        if (on) done.push_back(key); else done.erase(std::remove(done.begin(), done.end(), key), done.end());
        changed = true;
    }
    if (changed) saveList("replaced", done);
}

// The parts that are always there: the glass, Start, the line and the Recycle Bin.
void Dock::buildFixed() {
    addGlass(Glass::Kind::Clear, 21, { 0, 0, 1, 1 });
    auto& c = Gfx::get().compositor;
    auto left = L"(l.L + " + lensShift(L"l.L", scale) + L")", right = L"(l.R + " + lensShift(L"l.R", scale) + L")";
    auto follow = [&](const wchar_t* property, const std::wstring& expr) {
        auto e = c.CreateExpressionAnimation(expr);
        e.SetReferenceParameter(L"l", lens_);
        glass->shape.StartAnimation(property, e);
    };
    follow(L"Offset", format(L"Vector2(%s, %.1f)", left.c_str(), kRoom * scale));
    follow(L"Size", format(L"Vector2(%s - %s, %.1f)", right.c_str(), left.c_str(), kBand * scale));
    for (Tile* t : { &start_, &line_, &trash_ }) {
        if (t->holder) { root.Children().Remove(t->holder); t->holder = nullptr; }
        if (t->dot.visual && t->dot.visual.Parent()) root.Children().Remove(t->dot.visual);
        t->icon.release(); t->dot.release();
        setUp(*t, t != &line_);
    }
    onThemeChanged();
    Apps::get().icon(L"::{645FF040-5081-101B-9F08-00AA002F954E}", nullptr, px(kIcon) * kSharp / 2, [this](Pixels p) { bin_ = p; paintTile(trash_, p); });
}

void Dock::paintTile(Tile& t, const Pixels& p) {
    int n = px(kIcon) * kSharp / 2;
    t.icon.resize(n, n);
    t.icon.draw(1, [&](Canvas& c) {
        RectF r = RectF::xywh(0, 0, static_cast<float>(n), static_cast<float>(n));
        if (&t == &start_) {
            RectF plate = r.inset(n * .035f);
            for (int i = 3; i > 0; --i) c.squircle(plate.inset(-.4f * i).offset(0, .5f * i), rgb(0x000000, .05f), rgb(0x000000, .09f));
            c.squircle(plate, rgb(0xFFFFFF), rgb(0xE6E6EA));
            c.windowsMark(r.inset(n * .24f));
        } else if (&t == &trash_) { if (p) c.image(p, r.inset(n * .05f)); else c.icon("trash", r.inset(n * .2f), theme().text); }
        else if (p) c.appIcon(p, r);
        else { c.squircle(r.inset(n * .035f), theme().fillPress, theme().fillPress); c.icon("window", r.inset(n * .26f), theme().text); }
    });
    float side = static_cast<float>(px(kIcon));
    t.icon.visual.Size({ side, side });
}

// A dot under an app that runs. Minimized apps have a ring, so the difference is not only a colour.
void Dock::paintDot(Item& i) {
    int state = i.windows.empty() ? 0 : i.minimized ? 1 : 2;
    if (state == i.dotState) return;
    i.dotState = state;
    int n = px(8);
    i.dot.resize(n, n);
    i.dot.draw(1, [&](Canvas& c) {
        float m = n / 2.f;
        if (state == 2) c.circle(m, m, 2.1f * scale, theme().text);
        else if (state == 1) c.strokeRound(RectF{ m, m, m, m }.inset(-2.6f * scale), 2.6f * scale, theme().text, 1.1f * scale);
    });
}

RectF Dock::band() const { RectF c = client(); return { c.l + kSide, c.t + kRoom, c.r - kSide, c.t + kRoom + kBand }; }

RectF Dock::slot(size_t i) const {
    RectF b = band();
    return RectF::xywh(b.l + kPad + kCell + i * kCell, b.t, kCell, kBand);
}

void Dock::layout() {
    if (!hwnd) return;
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    float k = monitorScale(mon);
    if (k != scale) { scale = k; onDpi(); return; }
    RECT m = monitorRect(mon, false);
    bool reserve = Settings::get()["dockMode"].string("hide") == "always";
    if (reserve != reserved_) { reserved_ = reserve; if (reserve) bar_.attach(hwnd, ABE_BOTTOM, px(kBand + 2 * kLift)); else bar_.detach(); }
    else if (reserve) bar_.place(px(kBand + 2 * kLift));
    float w = 2 * kPad + 2 * kCell + items_.size() * kCell + kLine + 2 * kSide, h = kRoom + kBand + kLift;
    int W = px(w), H = px(h), was = width_;
    width_ = W;
    SetWindowPos(hwnd, HWND_TOPMOST, (m.left + m.right - W) / 2, m.bottom - H, W, H, SWP_NOACTIVATE);
    RectF b = band();
    // The window grows around its centre. What is in it keeps its place on the screen and then glides.
    float shift = was ? (W - was) / 2.f : 0;
    bool glide = was && visible() && motion();
    auto set = [&](wuc::CompositionPropertySet p, const wchar_t* name, float& last, float to) {
        p.StopAnimation(name);
        if (glide && last) { p.InsertScalar(name, last + shift); springTo(p, name, to, 420, .86f); }
        else p.InsertScalar(name, to);
        last = to;
    };
    set(lens_, L"L", bandL_, b.l * scale);
    set(lens_, L"R", bandR_, b.r * scale);
    set(start_.at, L"C", start_.cx, (b.l + kPad + kCell / 2) * scale);
    set(line_.at, L"C", line_.cx, (b.r - kPad - kCell - kLine / 2) * scale);
    set(trash_.at, L"C", trash_.cx, (b.r - kPad - kCell / 2) * scale);
    for (size_t n = 0; n < items_.size(); ++n) set(items_[n]->at, L"C", items_[n]->cx, slot(n).cx() * scale);
}

void Dock::refreshLens() { if (glass) { glass->updateLens(bandRect()); checkCovered(); } }
void Dock::onThemeChanged() {
    if (!start_.holder) return;
    paintTile(start_, {});
    paintTile(trash_, bin_);
    int h = px(kIcon - 8);
    line_.icon.resize(std::max(1, px(1)), h);
    line_.icon.draw(1, [&](Canvas& c) { c.fill(RectF::xywh(0, 0, 9, static_cast<float>(h)), alpha(theme().text, .25f)); });
    line_.icon.visual.Offset({ 0, -4 * scale, 0 });
    for (auto& i : items_) { i->dotState = -1; paintDot(*i); paintTile(*i, i->px); }
    refreshLens();
}
void Dock::onDpi() {
    scale = monitorScale(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    width_ = 0;
    items_.clear(); // rebuilt at the new size
    buildFixed();
    sync(false);
    layout();
    refreshLens();
}

RECT Dock::bandRect() const { return toScreen(band()); }
RECT Dock::startRect() const { return toScreen(RectF::xywh(band().l + kPad, band().t, kCell, kBand)); }
bool Dock::busy() const { return !dragging_.empty() || !press.empty() || GetTickCount64() < busyUntil_; }

static bool coveredByWindow(const RECT& area) {
    for (auto& w : Apps::get().windows) {
        RECT r = frameBounds(w.hwnd), x;
        if (!w.minimized && IntersectRect(&x, &r, &area)) return true;
    }
    return false;
}
void Dock::checkCovered() { if (glass) glass->setCovered(coveredByWindow(bandRect())); }

void Dock::sync(bool animate) {
    if (!hwnd || !dragging_.empty()) return; // the order is in the user's hand; the drop syncs again
    auto& apps = Apps::get();
    auto pins = list("pins"), hidden = list("hidden"), order = list("order");
    std::vector<std::unique_ptr<Item>> next;
    bool fresh = false;
    auto take = [&](const std::wstring& key) -> Item& {
        for (auto& i : next) if (same(i->key, key)) return *i;
        for (auto& i : items_) if (i && same(i->key, key)) { next.push_back(std::move(i)); next.back()->windows.clear(); return *next.back(); }
        next.push_back(std::make_unique<Item>());
        next.back()->key = key;
        return *next.back();
    };
    for (auto& k : pins) if (!contains(hidden, k) && (!apps.ready() || apps.find(k) || k == kSettingsApp || k.find(L":\\") != std::wstring::npos)) take(k).pinned = true;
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
            setUp(*i, true);
            if (visible() && motion()) { // a new icon grows into its place
                i->at.InsertScalar(L"S", .2f);
                springTo(i->at, L"S", 1.f, 420, .72f);
                i->holder.Opacity(0);
                fadeTo(i->holder, 1, 160);
            }
            paintTile(*i, {});
            loadIcon(*i);
            fresh = true;
        }
        paintDot(*i);
    }
    if (resized || fresh) { layout(); if (visible()) refreshLens(); }
    else for (size_t n = 0; n < items_.size(); ++n) place(*items_[n], slot(n).cx(), animate);
    invalidate();
}

void Dock::loadIcon(Item& i) {
    if (i.px || i.loading) return;
    i.loading = true;
    Apps::get().icon(i.key, i.windows.empty() ? nullptr : i.windows.front().hwnd, std::max(64, px(kIcon) * kSharp / 2), [this, key = i.key](Pixels p) {
        for (auto& it : items_) if (it->key == key) { it->loading = false; it->px = p; if (p) paintTile(*it, p); }
    });
}

void Dock::magnify(bool on, float x) {
    if (!lens_) return;
    on = on && motion() && dragging_.empty() && Settings::get().flag("magnify", true);
    RectF b = band();
    if (on) { lens_.StopAnimation(L"P"); lens_.InsertScalar(L"P", std::clamp(x, b.l + kPad, b.r - kPad) * scale); }
    if (on == magnified_) return;
    magnified_ = on;
    springTo(lens_, L"A", on ? 1.f : 0.f, on ? 380.f : 420.f, 1);
    invalidate(); // the icons reach above the band now, and so do their click areas
}

void Dock::onPointer(float x, float y) {
    RectF b = band();
    magnify(x > b.l - 6 && x < b.r + 6 && y > b.t - (magnified_ ? 26.f : 0.f), x);
}
void Dock::onLeave() { magnify(false, 0); }

void Dock::paint(Ui& ui) {
    RectF b = band();
    auto add = [&](const std::string& id, RectF r, const std::wstring& name, std::function<void()> click, std::function<void(POINT)> context) -> Control& {
        if (ui.focused(id)) ui.focusRing(RectF::xywh(r.cx() - kIcon / 2, r.b - kBase - kIcon, kIcon, kIcon).inset(1), 12);
        Control c;
        c.id = id; c.r = { r.l, r.t - (magnified_ ? 24.f : 0.f), r.r, r.b + kLift }; c.name = c.tip = name; c.quickTip = true;
        c.click = std::move(click); c.context = std::move(context);
        return ui.add(std::move(c));
    };
    add("start", RectF::xywh(b.l + kPad, b.t, kCell, kBand), L"Start", [this] { openStart(ring); }, [this](POINT p) { std::vector<MenuItem> m; sessionMenuItems(m); showMenu(std::move(m), { p.x, bandRect().top - px(6) }, true, hwnd); });
    for (size_t n = 0; n < items_.size(); ++n) {
        auto& i = *items_[n];
        auto& k = add("app:" + narrow(i.key), slot(n), i.name, [this, key = i.key] { for (auto& x : items_) if (x->key == key) { clicked(*x); return; } },
                      [this, key = i.key](POINT p) { for (auto& x : items_) if (x->key == key) { menu(*x, p); return; } });
        k.value = i.active ? L"Active" : i.minimized ? L"Minimized" : !i.windows.empty() ? format(L"Running, %zu open", i.windows.size()) : L"Not running";
        k.drag = [this, key = i.key](float x, float, int phase) { dragItem(key, x, phase); };
    }
    add("trash", RectF::xywh(b.r - kPad - kCell, b.t, kCell, kBand), L"Recycle Bin", [this] { bounce(trash_); ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL); },
        [this](POINT p) {
            showMenu({ { L"Open", "", [] { ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL); } },
                       { L"Empty Recycle Bin…", "", [] { background([] { SHEmptyRecycleBinW(nullptr, nullptr, 0); }, true); } } }, { p.x, bandRect().top - px(6) }, true, hwnd, ring); });
}

// An app that is opened hops until its window is there, for a second at most.
void Dock::bounce(Tile& t) {
    busyUntil_ = GetTickCount64() + 1300;
    if (!motion()) return;
    auto& c = Gfx::get().compositor;
    auto a = c.CreateScalarKeyFrameAnimation();
    float y = std::round((band().b - kBase) * scale), up = 20 * scale;
    auto rise = c.CreateCubicBezierEasingFunction({ .2f, .7f }, { .5f, 1 }), fall = c.CreateCubicBezierEasingFunction({ .5f, 0 }, { .8f, .3f });
    a.InsertKeyFrame(0, y);
    a.InsertKeyFrame(.5f, y - up, rise);
    a.InsertKeyFrame(1, y, fall);
    a.Duration(std::chrono::milliseconds(560));
    a.IterationCount(2);
    t.at.StartAnimation(L"Y", a);
}

void Dock::clicked(Item& i) {
    if (i.windows.empty()) {
        bounce(i);
        if (i.key == kSettingsApp) { openSettings(); return; }
        Apps::launch(i.key);
        return;
    }
    if (i.windows.size() == 1) {
        HWND h = i.windows[0].hwnd;
        if (i.active && !i.windows[0].minimized) Apps::minimize(h); else Apps::activate(h);
        return;
    }
    std::vector<MenuItem> m;
    for (auto& w : i.windows) m.push_back({ w.title, "", [h = w.hwnd] { Apps::activate(h); }, true, w.hwnd == Apps::get().active });
    RECT r = toScreen(find("app:" + narrow(i.key))->r);
    showMenu(std::move(m), { r.left, bandRect().top - px(6) }, true, hwnd, ring);
}

void Dock::menu(Item& i, POINT p) {
    std::vector<MenuItem> m;
    auto key = i.key;
    for (auto& w : i.windows) m.push_back({ w.title, "", [h = w.hwnd] { Apps::activate(h); } });
    if (!i.windows.empty()) m.push_back(MenuItem::separator());
    m.push_back({ i.windows.empty() ? L"Open" : L"New Window", "", [key] { if (key == kSettingsApp) openSettings(); else Apps::launch(key); } });
    m.push_back({ i.pinned ? L"Remove from Dock" : L"Keep in Dock", "", [this, key, on = !i.pinned] { setPinned(key, on); } });
    m.push_back({ L"Hide from Dock", "", [this, key] { setHidden(key, true); } });
    if (!i.windows.empty()) {
        m.push_back(MenuItem::separator());
        std::vector<HWND> hs;
        for (auto& w : i.windows) hs.push_back(w.hwnd);
        m.push_back({ L"Quit", "", [hs] { for (auto h : hs) Apps::close(h); } });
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
    if (phase == 0) { dragging_ = key; dragDx_ = x - slot(at).cx(); magnify(false, 0); return; }
    if (phase >= 2) { dragging_.clear(); if (phase == 2) saveOrder(); sync(); return; }
    float cx = std::clamp(x - dragDx_, slot(0).cx(), slot(items_.size() - 1).cx());
    place(**it, cx, false);
    size_t to = static_cast<size_t>(std::clamp((cx - slot(0).l) / kCell, 0.f, items_.size() - 1.f));
    if (to == at) return;
    auto held = std::move(*it);
    items_.erase(it);
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(to), std::move(held));
    for (size_t n = 0; n < items_.size(); ++n) if (items_[n]->key != key) place(*items_[n], slot(n).cx(), true);
    invalidate();
}

void Dock::focusKeyboard() { Edges::get().reveal(false); SetForegroundWindow(hwnd); setFocus("start"); }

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

std::optional<LRESULT> Dock::onMessage(UINT m, WPARAM w, LPARAM l) { return bar_.message(m, w, l, [this] { layout(); }, [](bool) {}); }

} // namespace vt
