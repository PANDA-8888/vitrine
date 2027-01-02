// Start, the control panel and the calendar.
#include "shell.h"

namespace vt {

namespace {

constexpr float kEdge = 30;

struct Flyout : Window {
    enum class Motion { Grow, Slide };
    std::string name;
    Hub::Token data;
    bool closing = false, fromBar = false;
    Motion how = Motion::Grow;
    void openAt(float w, float h, RECT anchor, bool above, bool centre, float radius);
    void close(bool giveBack = true);
    RectF hitArea() const override { return body(); }
    void onDeactivate() override { if (!menuOpen()) close(); }
    bool onKey(int vk, bool, bool, bool) override { if (vk == VK_ESCAPE) { close(); return true; } return false; }
    RectF body() const { return client().inset(kEdge); }
};

std::unique_ptr<Flyout> g_open;
std::string g_lastName;
ULONGLONG g_lastClosed;

// A panel grows out of the thing that was clicked. The one of the clock slides in from the side.
void Flyout::openAt(float w, float h, RECT anchor, bool above, bool centre, float radius) {
    HMONITOR mon = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    float k = monitorScale(mon);
    RECT m = monitorRect(mon, false);
    fromBar = !above;
    int e = static_cast<int>(kEdge * k), W = static_cast<int>((w + 2 * kEdge) * k), H = static_cast<int>((h + 2 * kEdge) * k), gap = static_cast<int>(8 * k);
    int x = centre ? (m.left + m.right - W) / 2 : how == Motion::Slide ? m.right : (anchor.left + anchor.right - W) / 2;
    x = std::clamp<int>(x, m.left - e + gap, m.right - W + e - gap);
    int y = above ? anchor.top - gap - H + e : anchor.bottom + gap - e;
    y = std::max<int>(y, m.top - e + gap);
    create({ .title = widen(name), .topmost = true }, { x, y, x + W, y + H });
    addGlass(Glass::Kind::Frosted, radius, body());
    root.Opacity(0);
    if (motion()) {
        if (how == Motion::Slide) { root.Offset({ static_cast<float>(W), 0, 0 }); springTo(root, L"Offset", Num3{ 0, 0, 0 }, 500, 1); }
        else {
            root.CenterPoint({ static_cast<float>(std::clamp<int>((anchor.left + anchor.right) / 2 - x, e, W - e)), above ? static_cast<float>(H - e) : static_cast<float>(e), 0 });
            root.Scale({ .9f, .9f, 1 });
            springTo(root, L"Scale", Num3{ 1, 1, 1 }, 400, .88f);
        }
    }
    show(true);
    fadeTo(root, 1, how == Motion::Slide ? 120 : 160);
}

void Flyout::close(bool giveBack) {
    if (closing) return;
    closing = true;
    g_lastName = name;
    g_lastClosed = GetTickCount64();
    hideTooltip();
    data.reset();
    bool front = GetForegroundWindow() == hwnd;
    int time = how == Motion::Slide ? 320 : 220;
    fadeTo(root, 0, time);
    if (motion()) {
        if (how == Motion::Slide) springTo(root, L"Offset", Num3{ client().w() * scale, 0, 0 }, 420, 1);
        else springTo(root, L"Scale", Num3{ .9f, .9f, 1 }, 320, 1);
    }
    post([p = this, time] { if (g_open.get() == p) retire(std::move(g_open), ms(time)); });
    if (front && giveBack && giveFocusBack) giveFocusBack();
}

// A click on the button that opened a panel closes it instead of opening it again.
bool begin(const std::string& name) {
    closeMenu(false);
    Shell::get().island.collapse(false);
    if (g_open) { bool was = !g_open->closing, same = g_open->name == name; g_open->close(same); retire(std::move(g_open), ms(320)); if (was && same) return false; }
    return !(g_lastName == name && GetTickCount64() - g_lastClosed < 250);
}

// ---- Start -----------------------------------------------------------------------------

struct Start : Flyout {
    static constexpr float kCellH = 104;
    EditState query;
    float scroll = 0;
    int columns = 6;
    Glide glide;
    float shownScroll = 0;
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
        for (auto& a : Apps::get().catalog()) { if (a.hidden) continue; int s = q.empty() ? 0 : score(a.name, q); if (s < 0 && (L" " + a.words).find(L" " + q) != std::wstring::npos) s = 2; if (s >= 0) hits.push_back({ s, &a }); }
        std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first < b.first; });
        for (auto& h : hits) shown.push_back(h.second);
        scroll = shownScroll = 0;
    }
    void run(const std::wstring& id) { Apps::launch(id); close(); }
    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = body().inset(22, 20);
        ui.edit("search", r.takeTop(38, 14), L"Search apps and files", query, L"Search apps and files", [this] { filter(); invalidate(); }, "search");
        RectF foot = r.takeBottom(36);
        ui.divider(RectF::xywh(foot.l, foot.t, foot.w(), 1));
        foot.t += 8;
        wchar_t user[128] = {};
        DWORD n = 128;
        GetUserNameW(user, &n);
        RectF who = foot.takeLeft(26, 8);
        ui.circle(who.cx(), who.cy(), 13, t.fillPress);
        ui.text(std::wstring(user, std::min<size_t>(1, wcslen(user))), who, t.text, { 12, 600, Align::Center });
        auto& p = ui.button("power", foot.takeRight(30, 4), "power", L"", [this] { std::vector<MenuItem> m; sessionMenuItems(m); RECT b = toScreen(find("power")->r); showMenu(std::move(m), { b.left, b.top - px(4) }, true, hwnd, ring); }, { .iconSize = 16 });
        p.name = p.tip = L"Power";
        auto& g = ui.button("settings", foot.takeRight(30, 4), "settings", L"", [this] { close(); openSettings(); }, { .iconSize = 17 });
        g.name = g.tip = L"Desktop Settings";
        auto& f2 = ui.button("files", foot.takeRight(30), "folder", L"", [this] { close(); Shell::get().openFiles(); }, { .iconSize = 17 });
        f2.name = f2.tip = L"Files";
        ui.label(user, foot, { 13, 500 }, t.text);
        r.b -= 8;
        if (!query.text.empty()) {
            auto& f = ui.button("searchfiles", r.takeBottom(36, 6), "search", L"Search files for “" + query.text + L"”", [this] { auto q = query.text; close(); std::replace(q.begin(), q.end(), L'"', L' '); Shell::get().openFiles(L"--search \"" + q + L"\""); }, { .filled = true, .align = Align::Start });
            (void)f;
        }
        if (!Apps::get().ready()) { ui.label(L"Loading your apps…", r, { 13, 400, Align::Center }, t.dim); return; }
        if (shown.empty()) { ui.label(L"No apps match.", r, { 13, 400, Align::Center }, t.dim); return; }
        const float cw = r.w() / columns, ch = kCellH;
        float total = std::ceil(shown.size() / static_cast<float>(columns)) * ch;
        scroll = std::clamp(scroll, 0.f, std::max(0.f, total - r.h()));
        glide.value = shownScroll;
        if (shownScroll != scroll || glide.moving) { if (glide.step(scroll, 300)) nextFrame(); shownScroll = glide.value; }
        ui.clip(r);
        for (size_t i = 0; i < shown.size(); ++i) {
            RectF c = RectF::xywh(r.l + (i % columns) * cw, r.t + (i / columns) * ch - shownScroll, cw, ch);
            bool seen = c.b > r.t && c.t < r.b;
            if (!seen && !query.text.empty()) break;
            auto* a = shown[i];
            std::string id = "app:" + narrow(a->id);
            bool first = i == 0 && !query.text.empty() && focus == "search";
            if (seen) {
                RectF b = c.inset(4);
                if (ui.pressed(id)) ui.fillRound(b, 14, t.fillPress); else if (ui.hot(id) || first) ui.fillRound(b, 14, t.fill);
                RectF ic = RectF::xywh(c.cx() - 28, c.t + 11, 56, 56);
                auto p2 = icons.find(a->id);
                if (p2 != icons.end()) ui.appIcon(p2->second, ic);
                else { ui.squircle(ic.inset(2), t.fill, t.fill); want(a->id); }
                ui.text(a->name, { b.l + 3, c.t + 72, b.r - 3, c.b - 5 }, t.text, { .size = 12, .align = Align::Center });
                if (ui.focused(id)) ui.strokeRound(b, 14, t.focus, 2);
            }
            Control k;
            k.id = id; k.r = { c.l, std::max(c.t, r.t), c.r, std::min(c.b, r.b) }; k.role = Role::ListItem; k.name = a->name;
            if (!seen) k.r = c;
            k.click = [this, aid = a->id] { run(aid); };
            k.context = [this, aid = a->id](POINT pt) {
                bool pinned = false;
                for (auto& j : Settings::get()["pins"].items()) pinned |= widen(j.string()) == aid;
                showMenu({ { L"Open", "", [this, aid] { run(aid); } }, { pinned ? L"Remove from Dock" : L"Keep in Dock", "", [aid, pinned] { Shell::get().dock.setHidden(aid, false); Shell::get().dock.setPinned(aid, !pinned); } } }, pt, false, hwnd);
            };
            ui.add(std::move(k));
        }
        ui.unclip();
        if (total > r.h()) {
            float h = std::max(30.f, r.h() * r.h() / total), y = r.t + (r.h() - h) * shownScroll / (total - r.h());
            ui.fillRound(RectF::xywh(r.r + 9, y, 6, h), 3, t.fillPress);
        }
    }
    void want(const std::wstring& id) {
        if (!asked.insert(id).second) return;
        Apps::get().icon(id, nullptr, px(56), [this, id, l = live](Pixels p) { if (*l && p) { icons[id] = p; invalidate(); } });
    }
    void onWheel(float n, float, float) override { scroll -= n * kCellH; invalidate(); }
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
                float y = static_cast<float>(to / columns) * kCellH, view = body().h() - 2 * 20 - 52 - 44 - (query.text.empty() ? 0 : 42);
                scroll = std::clamp(scroll, y + kCellH - view, y);
                setFocus("app:" + narrow(shown[to]->id));
            }
            return true;
        }
        return Flyout::onKey(vk, ctrl, shift, alt);
    }
};

// ---- Controls --------------------------------------------------------------------------

struct Controls : Flyout {
    static constexpr float kCard = 18;
    void paint(Ui& ui) override {
        auto& h = Hub::get();
        auto& t = theme();
        RectF r = body().inset(12);
        auto uri = [this](const wchar_t* u) { return [this, u] { close(); Shell::get().openWindows(u); }; };
        auto card = [&](RectF b) { ui.fillRound(b, kCard, t.highContrast ? t.surface : t.dark ? rgb(0xFFFFFF, .085f) : rgb(0xFFFFFF, .62f)); if (t.highContrast || !t.dark) ui.strokeRound(b, kCard, t.highContrast ? t.stroke : rgb(0x000000, .05f)); };
        // A round switch with its name, as in the first card.
        auto entry = [&](const std::string& id, RectF b, const std::string& icon, const std::wstring& title, const std::wstring& detail, bool on, std::function<void()> f) {
            float glow = ui.ease("on:" + id, on ? 1.f : 0.f, 260), press = ui.ease("press:" + id, ui.pressed(id) ? 1.f : 0.f, 200);
            RectF ic = RectF::xywh(b.l, b.cy() - 15, 30, 30);
            ui.circle(ic.cx(), ic.cy(), 15 - press, mix(ui.hot(id) ? t.fillPress : t.fillHover, t.accent, glow));
            ui.icon(icon, ic.inset(6.5f), on ? t.onAccent : t.text, 2);
            RectF in{ ic.r + 9, b.cy() - 16, b.r, b.cy() + 16 };
            if (detail.empty()) ui.text(title, in, t.text, { 13, 600 });
            else { ui.text(title, in.takeTop(16), t.text, { 13, 600 }); ui.text(detail, in, t.dim, { 11 }); }
            if (ui.focused(id)) ui.focusRing(b, 10);
            Control c;
            c.id = id; c.r = b; c.name = title + (detail.empty() ? L"" : L", " + detail); c.click = std::move(f);
            ui.add(std::move(c));
        };
        RectF top = r.takeTop(132, 10);
        float w = (top.w() - 10) / 2;
        RectF one = top.takeLeft(w, 10);
        card(one);
        one = one.inset(12, 10);
        entry("network", one.takeTop(54, 4), h.networkKind, h.networkKind == "wifi" ? L"Wi-Fi" : L"Network", h.online ? h.networkName : L"Not connected", h.online, uri(L"ms-availablenetworks:"));
        entry("bluetooth", one, "bluetooth", L"Bluetooth", L"Devices", true, uri(L"ms-settings:bluetooth"));
        RectF a = top.takeTop(61, 10), b = top;
        card(a); card(b);
        entry("theme", a.inset(12, 0), t.dark ? "moon" : "sun", L"Dark Mode", t.dark ? L"On" : L"Off", t.dark, [] { Settings::get().set("appearance", theme().dark ? "light" : "dark"); refreshTheme(); });
        if (h.hasBattery) entry("battery", b.inset(12, 0), h.charging ? "bolt" : "battery", format(L"%.0f%%", h.battery * 100), h.charging ? L"Plugged in" : h.saver ? L"Battery saver" : L"On battery", h.charging, uri(L"ms-settings:batterysaver"));
        else entry("display", b.inset(12, 0), "desktop", L"Display", L"Settings", false, uri(L"ms-settings:display"));
        RectF box = r;
        card(box);
        RectF in = box.inset(14, 11);
        RectF head = in.takeTop(18, 8);
        ui.button("output", head.takeRight(24), "more", L"", uri(L"ms-settings:sound"), { .iconSize = 16 }).name = L"Sound settings";
        ui.label(L"Sound", head.takeLeft(56), { 13, 600 });
        ui.label(h.hasAudio ? h.audioDevice : L"No sound device", head, { .size = 11, .align = Align::End }, t.dim);
        if (!h.hasAudio) return;
        // One thick bar that fills with the volume.
        RectF bar = in.takeTop(26);
        float v = ui.ease("volume", h.volume, 120);
        ui.fillRound(bar, 13, t.fillHover);
        RectF full = bar;
        full.r = bar.l + 26 + (bar.w() - 26) * (h.muted ? 0 : v);
        ui.fillRound(full, 13, t.highContrast ? t.accent : rgb(0xFFFFFF, h.muted ? .5f : 1));
        if (!t.highContrast) ui.strokeRound(full, 13, rgb(0x000000, .10f));
        ui.icon(h.muted ? "mute" : "volume", RectF::xywh(bar.l + 6, bar.cy() - 8, 16, 16), t.highContrast ? t.onAccent : rgb(0x3A3A3C), 2);
        if (ui.focused("volume")) ui.focusRing(bar, 13);
        Control c;
        c.id = "volume"; c.r = bar; c.role = Role::Slider; c.name = L"Volume"; c.number = h.volume; c.step = .05f; c.change = [](float x) { Hub::get().setMuted(false); Hub::get().setVolume(x); };
        ui.add(std::move(c));
        Control m;
        m.id = "mute"; m.r = RectF::xywh(bar.l, bar.t, 24, 26); m.name = h.muted ? L"Unmute" : L"Mute"; m.click = [] { Hub::get().setMuted(!Hub::get().muted); };
        ui.add(std::move(m));
    }
};

// What the clock opens: today, a clock and the month, as cards.
struct Calendar : Flyout {
    int shift = 0;
    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = body().inset(12);
        auto card = [&](RectF b) { ui.fillRound(b, 20, t.highContrast ? t.surface : t.dark ? rgb(0xFFFFFF, .085f) : rgb(0xFFFFFF, .70f)); if (t.highContrast || !t.dark) ui.strokeRound(b, 20, t.highContrast ? t.stroke : rgb(0x000000, .05f)); return b.inset(16, 14); };
        SYSTEMTIME now;
        GetLocalTime(&now);
        wchar_t b[80] = {};
        RectF top = r.takeTop(150, 12);
        RectF day = card(top.takeLeft((top.w() - 12) / 2, 12));
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, L"dddd", b, 80, nullptr);
        ui.label(b, day.takeTop(18), { 13, 650 }, t.dark ? rgb(0xFF8A80) : t.bad); // lighter, to read on warm glass
        ui.label(std::to_wstring(now.wDay), day.takeTop(50), { .size = 42, .weight = 400, .numeric = true });
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, L"MMMM yyyy", b, 80, nullptr);
        ui.label(b, day.takeBottom(18), { 13, 500 }, t.dim);
        card(top);
        float cx = top.cx(), cy = top.cy(), rad = 62;
        ui.circle(cx, cy, rad, t.highContrast ? t.surface : rgb(0xFFFFFF));
        if (t.highContrast) ui.strokeRound(RectF::xywh(cx - rad, cy - rad, 2 * rad, 2 * rad), rad, t.stroke);
        Color ink = t.highContrast ? t.text : rgb(0x1D1D1F);
        auto hand = [&](float turn, float from, float to, Color c, float width) { float a = turn * 6.2831853f; ui.line(cx + from * std::sin(a), cy - from * std::cos(a), cx + to * std::sin(a), cy - to * std::cos(a), c, width); };
        for (int i = 1; i <= 12; ++i) {
            float a = i / 12.f * 6.2831853f, d = 48;
            ui.text(std::to_wstring(i), RectF::xywh(cx + d * std::sin(a) - 12, cy - d * std::cos(a) - 9, 24, 18), ink, { .size = 12, .weight = 600, .align = Align::Center });
        }
        float minute = now.wMinute / 60.f, hour = (now.wHour % 12 + minute) / 12;
        hand(hour, 0, 30, ink, 4.5f);
        hand(minute, 0, 44, ink, 3);
        ui.circle(cx, cy, 3.6f, rgb(0xFF9F0A));

        r = card(r);
        int month = now.wMonth - 1 + shift, year = now.wYear + (month >= 0 ? month / 12 : -((11 - month) / 12));
        month = ((month % 12) + 12) % 12;
        SYSTEMTIME first{};
        first.wYear = static_cast<WORD>(year); first.wMonth = static_cast<WORD>(month + 1); first.wDay = 1;
        FILETIME ft;
        SystemTimeToFileTime(&first, &ft);
        FileTimeToSystemTime(&ft, &first); // fills in the weekday
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &first, L"MMMM yyyy", b, 80, nullptr);
        RectF head = r.takeTop(26, 8);
        ui.button("nextmonth", head.takeRight(26), "forward", L"", [this] { ++shift; invalidate(); }, { .iconSize = 14 }).name = L"Next month";
        if (shift) ui.button("today", head.takeRight(52), "", L"Today", [this] { shift = 0; invalidate(); }, { .text = 12 });
        ui.button("prevmonth", head.takeRight(26), "back", L"", [this] { --shift; invalidate(); }, { .iconSize = 14 }).name = L"Previous month";
        ui.label(b, head.inset(4, 0), { 14, 650 });
        DWORD start = 6; // Monday = 0
        GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK | LOCALE_RETURN_NUMBER, reinterpret_cast<wchar_t*>(&start), sizeof start / sizeof(wchar_t));
        int lead = (first.wDayOfWeek + 6 - static_cast<int>(start)) % 7;
        lead = (lead + 7) % 7;
        static const int lengths[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int days = lengths[month] + (month == 1 && ((year % 4 == 0 && year % 100) || year % 400 == 0));
        float w = r.w() / 7;
        RectF names = r.takeTop(22);
        for (int i = 0; i < 7; ++i) {
            GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTESTDAYNAME1 + (start + i) % 7, b, 80);
            ui.text(b, RectF::xywh(names.l + i * w, names.t, w, names.h()), t.dim, { 11, 600, Align::Center });
        }
        for (int d = 1; d <= days; ++d) {
            int at = lead + d - 1;
            RectF c = RectF::xywh(r.l + (at % 7) * w, r.t + (at / 7) * 30, w, 30);
            bool today = shift == 0 && d == now.wDay, rest = (at + static_cast<int>(start)) % 7 > 4;
            if (today) ui.circle(c.cx(), c.cy(), 13.5f, t.highContrast ? t.accent : rgb(0xF53B30));
            ui.text(std::to_wstring(d), c, today ? t.onAccent : rest ? t.dim : t.text, { .size = 13, .weight = today ? 600 : 450, .align = Align::Center, .numeric = true });
        }
        RectF foot = r.takeBottom(28);
        ui.button("clockset", RectF::xywh(foot.cx() - 75, foot.t, 150, 28), "", L"Date & Time Settings", [this] { close(); Shell::get().openWindows(L"ms-settings:dateandtime"); }, { .radius = 14, .filled = true, .text = 12 });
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
    Edges::get().reveal(false);
    p->openAt(680, 560, Shell::get().dock.bandRect(), true, true, 26);
}

void openControls(RECT anchor) {
    if (!begin("Controls")) return;
    auto c = std::make_unique<Controls>();
    c->name = "Controls";
    auto* p = c.get();
    g_open = std::move(c);
    p->data = Hub::get().subscribe({ "volume", "network", "battery" }, [p](auto&) { p->invalidate(); });
    bool above = anchor.top > GetSystemMetrics(SM_CYSCREEN) / 2;
    p->openAt(330, 250, above ? Shell::get().dock.bandRect() : anchor, above, false, 26);
}

void openCalendar(RECT anchor) {
    if (!begin("Calendar")) return;
    auto c = std::make_unique<Calendar>();
    c->name = "Calendar";
    auto* p = c.get();
    g_open = std::move(c);
    p->data = Hub::get().subscribe({ "clock" }, [p](auto&) { p->invalidate(); });
    p->how = Flyout::Motion::Slide;
    p->openAt(324, 490, anchor, false, false, 28);
}

void closeFlyout() { g_open.reset(); }
void dismissFlyout(bool giveBack) { if (g_open && !g_open->closing) { g_open->close(giveBack); retire(std::move(g_open), ms(320)); } }
bool flyoutOpen(bool fromBar) { return g_open && !g_open->closing && g_open->fromBar == fromBar; }

} // namespace vt
