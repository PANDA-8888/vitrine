// Start, the control panel and the calendar.
#include "shell.h"

namespace vt {

namespace {

constexpr float kEdge = 28;

struct Flyout : Window {
    std::string name;
    Hub::Token data;
    bool closing = false;
    void openAt(float w, float h, RECT anchor, bool above, bool centre);
    void close();
    void onDeactivate() override { if (!menuOpen()) close(); }
    bool onKey(int vk, bool, bool, bool) override { if (vk == VK_ESCAPE) { close(); return true; } return false; }
    RectF body() const { return client().inset(kEdge); }
};

std::unique_ptr<Flyout> g_open;
std::string g_lastName;
ULONGLONG g_lastClosed;

void Flyout::openAt(float w, float h, RECT anchor, bool above, bool centre) {
    HMONITOR mon = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    float k = monitorScale(mon);
    RECT m = monitorRect(mon, false);
    int e = static_cast<int>(kEdge * k), W = static_cast<int>((w + 2 * kEdge) * k), H = static_cast<int>((h + 2 * kEdge) * k), gap = static_cast<int>(8 * k);
    int x = centre ? (m.left + m.right - W) / 2 : (anchor.left + anchor.right - W) / 2;
    x = std::clamp<int>(x, m.left - e + gap, m.right - W + e - gap);
    int y = above ? anchor.top - gap - H + e : anchor.bottom + gap - e;
    create({ .title = widen(name), .topmost = true }, { x, y, x + W, y + H });
    addGlass(Glass::Kind::Frosted, 22, body());
    root.Opacity(0);
    if (motion()) {
        root.CenterPoint({ W / 2.f, above ? static_cast<float>(H - e) : static_cast<float>(e), 0 });
        root.Scale({ .965f, .965f, 1 });
        springTo(root, L"Scale", Num3{ 1, 1, 1 }, 45, .85f);
    }
    show(true);
    fadeTo(root, 1, 120);
}

void Flyout::close() {
    if (closing) return;
    closing = true;
    g_lastName = name;
    g_lastClosed = GetTickCount64();
    hideTooltip();
    fadeTo(root, 0, 90);
    static Timer t;
    t.start(ms(95) + 1, [] { if (g_open && g_open->closing) { g_open.reset(); Gfx::get().trim(); } }, false);
}

// A click on the button that opened a panel closes it instead of opening it again.
bool begin(const std::string& name) {
    if (g_open && !g_open->closing) { bool same = g_open->name == name; g_open->close(); if (same) return false; }
    return !(g_lastName == name && GetTickCount64() - g_lastClosed < 250);
}

// ---- Start -----------------------------------------------------------------------------

struct Start : Flyout {
    EditState query;
    float scroll = 0;
    int columns = 6;
    std::map<std::wstring, Pixels> icons;
    std::set<std::wstring> asked;
    std::vector<const AppInfo*> shown;
    std::shared_ptr<bool> live = std::make_shared<bool>(true);
    ~Start() override { *live = false; }

    static int score(const std::wstring& name, const std::wstring& q) {
        std::wstring n = lower(name);
        if (n.rfind(q, 0) == 0) return 0;
        size_t at = n.find(L" " + q);
        if (at != std::wstring::npos) return 1;
        if (n.find(q) != std::wstring::npos) return 2;
        size_t i = 0; // initials, such as "vsc" for Visual Studio Code
        for (size_t k = 0; k < n.size() && i < q.size(); ++k) if ((k == 0 || n[k - 1] == L' ') && n[k] == q[i]) ++i;
        return i == q.size() ? 3 : -1;
    }
    void filter() {
        shown.clear();
        auto q = lower(query.text);
        while (!q.empty() && q.back() == L' ') q.pop_back();
        std::vector<std::pair<int, const AppInfo*>> hits;
        for (auto& a : Apps::get().catalog()) { int s = q.empty() ? 0 : score(a.name, q); if (s >= 0) hits.push_back({ s, &a }); }
        std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first < b.first; });
        for (auto& h : hits) shown.push_back(h.second);
        scroll = 0;
    }
    void run(const std::wstring& id) { Apps::launch(id); close(); }
    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = body().inset(20, 18);
        ui.edit("search", r.takeTop(40, 12), L"Search apps and files", query, L"Search apps and files", [this] { filter(); invalidate(); }, "search");
        RectF foot = r.takeBottom(40);
        ui.divider(RectF::xywh(foot.l, foot.t, foot.w(), 1));
        foot.t += 8;
        wchar_t user[128] = {};
        DWORD n = 128;
        GetUserNameW(user, &n);
        ui.button("files", foot.takeLeft(92, 4), "folder", L"Files", [this] { close(); Shell::get().openFiles(); });
        ui.button("settings", foot.takeLeft(104, 4), "settings", L"Settings", [this] { close(); openSettings(); });
        auto& p = ui.button("power", foot.takeRight(36), "power", L"", [this] { std::vector<MenuItem> m; sessionMenuItems(m); RECT b = toScreen(find("power")->r); showMenu(std::move(m), { b.left, b.top - px(4) }, true, hwnd, ring); });
        p.name = p.tip = L"Power";
        ui.label(user, foot, { 12, 400, Align::End }, t.dim);
        r.b -= 8;
        if (!query.text.empty()) {
            auto& f = ui.button("searchfiles", r.takeBottom(36, 6), "search", L"Search files for “" + query.text + L"”", [this] { auto q = query.text; close(); std::replace(q.begin(), q.end(), L'"', L' '); Shell::get().openFiles(L"--search \"" + q + L"\""); }, { .filled = true, .align = Align::Start });
            (void)f;
        }
        if (!Apps::get().ready()) { ui.label(L"Loading your apps…", r, { 13, 400, Align::Center }, t.dim); return; }
        if (shown.empty()) { ui.label(L"No apps match.", r, { 13, 400, Align::Center }, t.dim); return; }
        const float cw = r.w() / columns, ch = 94;
        float total = std::ceil(shown.size() / static_cast<float>(columns)) * ch;
        scroll = std::clamp(scroll, 0.f, std::max(0.f, total - r.h()));
        ui.clip(r);
        for (size_t i = 0; i < shown.size(); ++i) {
            RectF c = RectF::xywh(r.l + (i % columns) * cw, r.t + (i / columns) * ch - scroll, cw, ch);
            bool seen = c.b > r.t && c.t < r.b;
            if (!seen && !query.text.empty()) break;
            auto* a = shown[i];
            std::string id = "app:" + narrow(a->id);
            bool first = i == 0 && !query.text.empty() && focus == "search";
            if (seen) {
                RectF b = c.inset(3);
                if (ui.pressed(id)) ui.fillRound(b, 12, t.fillPress); else if (ui.hot(id) || first) ui.fillRound(b, 12, t.fillHover);
                RectF ic = RectF::xywh(c.cx() - 21, c.t + 11, 42, 42);
                auto p2 = icons.find(a->id);
                if (p2 != icons.end()) ui.image(p2->second, ic);
                else { ui.fillRound(ic.inset(4), 9, t.fill); want(a->id); }
                ui.text(a->name, { b.l + 4, c.t + 56, b.r - 4, c.b - 5 }, t.text, { .size = 11.5f, .align = Align::Center, .wrap = true, .vertical = Align::Start });
                if (ui.focused(id)) ui.strokeRound(b, 12, t.focus, 2);
            }
            Control k;
            k.id = id; k.r = { c.l, std::max(c.t, r.t), c.r, std::min(c.b, r.b) }; k.role = Role::ListItem; k.name = a->name;
            if (!seen) k.r = c;
            k.click = [this, aid = a->id] { run(aid); };
            k.context = [this, aid = a->id](POINT pt) {
                bool pinned = false;
                for (auto& j : Settings::get()["pins"].items()) pinned |= widen(j.string()) == aid;
                showMenu({ { L"Open", "plus", [this, aid] { run(aid); } }, { pinned ? L"Unpin from dock" : L"Keep in dock", pinned ? "unpin" : "pin", [aid, pinned] { Shell::get().dock.setHidden(aid, false); Shell::get().dock.setPinned(aid, !pinned); } } }, pt, false, hwnd);
            };
            ui.add(std::move(k));
        }
        ui.unclip();
        if (total > r.h()) {
            float h = std::max(30.f, r.h() * r.h() / total), y = r.t + (r.h() - h) * scroll / (total - r.h());
            ui.fillRound(RectF::xywh(r.r + 8, y, 4, h), 2, t.fillPress);
        }
    }
    void want(const std::wstring& id) {
        if (!asked.insert(id).second) return;
        Apps::get().icon(id, nullptr, px(42), [this, id, l = live](Pixels p) { if (*l && p) { icons[id] = p; invalidate(); } });
    }
    void onWheel(float n, float, float) override { scroll -= n * 94; invalidate(); }
    bool onKey(int vk, bool ctrl, bool shift, bool alt) override {
        if (focus == "search" && vk == VK_RETURN) { if (!shown.empty()) run(shown.front()->id); else activate("searchfiles"); return true; }
        if (focus == "search" && vk == VK_DOWN && !shown.empty()) { setFocus("app:" + narrow(shown.front()->id)); return true; }
        if (vk >= VK_LEFT && vk <= VK_DOWN && focus.rfind("app:", 0) == 0) {
            size_t i = 0;
            while (i < shown.size() && "app:" + narrow(shown[i]->id) != focus) ++i;
            if (i == shown.size()) return false;
            int to = static_cast<int>(i) + (vk == VK_LEFT ? -1 : vk == VK_RIGHT ? 1 : vk == VK_UP ? -columns : columns);
            if (to < 0) setFocus("search");
            else if (to < static_cast<int>(shown.size())) {
                float y = static_cast<float>(to / columns) * 94, view = body().h() - 2 * 18 - 52 - 48 - (query.text.empty() ? 0 : 42);
                scroll = std::clamp(scroll, y + 94 - view, y);
                setFocus("app:" + narrow(shown[to]->id));
            }
            return true;
        }
        return Flyout::onKey(vk, ctrl, shift, alt);
    }
};

// ---- Controls --------------------------------------------------------------------------

struct Controls : Flyout {
    void paint(Ui& ui) override {
        auto& h = Hub::get();
        auto& t = theme();
        RectF r = body().inset(18, 16);
        auto uri = [this](const wchar_t* u) { return [this, u] { close(); ShellExecuteW(nullptr, L"open", u, nullptr, nullptr, SW_SHOWNORMAL); }; };
        RectF row = r.takeTop(64, 12);
        float w = (row.w() - 10) / 2;
        auto tile = [&](const std::string& id, RectF b, const std::string& icon, const std::wstring& title, const std::wstring& detail, bool on, std::function<void()> f) {
            ui.fillRound(b, 14, ui.hot(id) ? t.fillHover : t.fill);
            RectF in = b.inset(12, 0), ic = in.takeLeft(34, 10);
            ic = RectF::xywh(ic.l, b.cy() - 17, 34, 34);
            ui.fillRound(ic, 17, on ? t.accent : t.fillPress);
            ui.icon(icon, ic.inset(8), on ? t.onAccent : t.text);
            in = in.inset(0, 13);
            ui.text(title, in.takeTop(19), t.text, { 13, 600 });
            ui.text(detail, in, t.dim, { 11.5f });
            if (ui.focused(id)) ui.focusRing(b, 14);
            Control c;
            c.id = id; c.r = b; c.name = title + L", " + detail; c.click = std::move(f);
            ui.add(std::move(c));
        };
        tile("network", row.takeLeft(w, 10), h.networkKind, L"Network", h.online ? h.networkName : L"Not connected", h.online, uri(L"ms-availablenetworks:"));
        tile("bluetooth", row, "bluetooth", L"Bluetooth", L"Devices", false, uri(L"ms-settings:bluetooth"));
        row = r.takeTop(64, 12);
        if (h.hasBattery) tile("battery", row.takeLeft(w, 10), h.charging ? "bolt" : "battery", format(L"Battery %.0f%%", h.battery * 100), h.charging ? L"Plugged in" : h.saver ? L"Battery saver" : L"On battery", h.charging, uri(L"ms-settings:batterysaver"));
        else tile("display", row.takeLeft(w, 10), "desktop", L"Display", L"Screen settings", false, uri(L"ms-settings:display"));
        tile("theme", row, t.dark ? "moon" : "sun", t.dark ? L"Dark" : L"Light", L"Vitrine appearance", t.dark, [] { Settings::get().set("appearance", theme().dark ? "light" : "dark"); refreshTheme(); });
        RectF box = r.takeTop(82);
        ui.fillRound(box, 14, t.fill);
        RectF in = box.inset(14, 11);
        RectF head = in.takeTop(20, 6);
        ui.button("output", head.takeRight(26), "more", L"", uri(L"ms-settings:sound"), { .iconSize = 16 }).name = L"Sound settings";
        ui.label(h.hasAudio ? h.audioDevice : L"No sound device", head, { 12 }, t.dim);
        if (!h.hasAudio) return;
        auto& m = ui.button("mute", RectF::xywh(in.l - 5, in.t - 1, 32, 32), h.muted ? "mute" : "volume", L"", [] { Hub::get().setMuted(!Hub::get().muted); }, { .iconSize = 20 });
        m.name = h.muted ? L"Unmute" : L"Mute";
        ui.text(format(L"%.0f", h.volume * 100), RectF::xywh(in.r - 30, in.t, 30, 30), t.text, { .size = 13, .weight = 600, .align = Align::End, .numeric = true });
        ui.slider("volume", RectF{ in.l + 32, in.t, in.r - 34, in.t + 30 }, L"Volume", h.volume, 0, 1, [](float v) { Hub::get().setVolume(v); });
    }
};

struct Calendar : Flyout {
    int shift = 0;
    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = body().inset(18, 16);
        SYSTEMTIME now;
        GetLocalTime(&now);
        int month = now.wMonth - 1 + shift, year = now.wYear + (month >= 0 ? month / 12 : -((11 - month) / 12));
        month = ((month % 12) + 12) % 12;
        SYSTEMTIME first{};
        first.wYear = static_cast<WORD>(year); first.wMonth = static_cast<WORD>(month + 1); first.wDay = 1;
        FILETIME ft;
        SystemTimeToFileTime(&first, &ft);
        FileTimeToSystemTime(&ft, &first); // fills in the weekday
        wchar_t b[80] = {};
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &first, L"MMMM yyyy", b, 80, nullptr);
        RectF head = r.takeTop(32, 8);
        ui.button("nextmonth", head.takeRight(30), "forward", L"", [this] { ++shift; invalidate(); }, { .iconSize = 16 }).name = L"Next month";
        ui.button("prevmonth", head.takeRight(30), "back", L"", [this] { --shift; invalidate(); }, { .iconSize = 16 }).name = L"Previous month";
        ui.label(b, head, { 16, 650 });
        DWORD start = 6; // Monday = 0
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, reinterpret_cast<wchar_t*>(&start), sizeof start / sizeof(wchar_t));
        int lead = (first.wDayOfWeek + 6 - static_cast<int>(start)) % 7;
        lead = (lead + 7) % 7;
        static const int lengths[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int days = lengths[month] + (month == 1 && ((year % 4 == 0 && year % 100) || year % 400 == 0));
        float w = r.w() / 7;
        RectF names = r.takeTop(24);
        for (int i = 0; i < 7; ++i) {
            GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTESTDAYNAME1 + (start + i) % 7, b, 80);
            ui.text(b, RectF::xywh(names.l + i * w, names.t, w, names.h()), t.dim, { 11.5f, 500, Align::Center });
        }
        for (int d = 1; d <= days; ++d) {
            int at = lead + d - 1;
            RectF c = RectF::xywh(r.l + (at % 7) * w, r.t + (at / 7) * 34, w, 34);
            bool today = shift == 0 && d == now.wDay;
            if (today) ui.circle(c.cx(), c.cy(), 15, t.accent);
            ui.text(std::to_wstring(d), c, today ? t.onAccent : t.text, { .size = 13, .weight = today ? 700 : 450, .align = Align::Center, .numeric = true });
        }
        RectF foot = body().inset(18, 14).takeBottom(32);
        ui.button("today", foot.takeLeft(foot.w() / 2 - 4, 8), "calendar", L"Today", [this] { shift = 0; invalidate(); }, { .filled = true });
        ui.button("clockset", foot, "settings", L"Date settings", [this] { close(); ShellExecuteW(nullptr, L"open", L"ms-settings:dateandtime", nullptr, nullptr, SW_SHOWNORMAL); }, { .filled = true });
    }
    void onWheel(float n, float, float) override { shift += n < 0 ? 1 : -1; invalidate(); }
};

} // namespace

void openStart(bool) {
    if (!begin("Start")) return;
    auto s = std::make_unique<Start>();
    s->name = "Start";
    s->focus = "search";
    s->filter();
    auto* p = s.get();
    g_open = std::move(s);
    if (!Apps::get().ready()) Apps::get().loadCatalog([] { if (auto* q = dynamic_cast<Start*>(g_open.get())) { q->filter(); q->invalidate(); } });
    p->openAt(620, 540, Shell::get().dock.bandRect(), true, true);
}

void openControls(RECT anchor) {
    if (!begin("Controls")) return;
    auto c = std::make_unique<Controls>();
    c->name = "Controls";
    auto* p = c.get();
    g_open = std::move(c);
    p->data = Hub::get().subscribe({ "volume", "network", "battery" }, [p](auto&) { p->invalidate(); });
    bool above = anchor.top > GetSystemMetrics(SM_CYSCREEN) / 2;
    p->openAt(348, 266, above ? Shell::get().dock.bandRect() : anchor, above, false);
}

void openCalendar(RECT anchor) {
    if (!begin("Calendar")) return;
    auto c = std::make_unique<Calendar>();
    c->name = "Calendar";
    auto* p = c.get();
    g_open = std::move(c);
    p->data = Hub::get().subscribe({ "clock" }, [p](auto&) { p->invalidate(); });
    p->openAt(310, 346, anchor, false, false);
}

void closeFlyout() { g_open.reset(); }

} // namespace vt
