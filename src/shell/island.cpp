#include "shell.h"
#include "widgets.h"

namespace vt {

static constexpr float kWidth = 420, kTop = 2, kRestH = TopBar::kHeight - 4, kTabs = 48;

// ---- Built-in modules ------------------------------------------------------------------

static std::wstring clockText(double s) {
    long long n = static_cast<long long>(std::max(0.0, s));
    return n >= 3600 ? format(L"%lld:%02lld:%02lld", n / 3600, n / 60 % 60, n % 60) : format(L"%lld:%02lld", n / 60, n % 60);
}

struct MediaModule : Module {
    MediaModule() { id = "media"; icon = "music"; title = L"Media"; data = { "media" }; }
    float height() const override { return Hub::get().sessions.size() > 1 ? 196.f : 158.f; }
    bool busy() const override { auto* m = Hub::get().media(); return m && (m->playing || !m->title.empty()); }
    float compactWidth() const override {
        auto* m = Hub::get().media();
        return m ? std::clamp(Gfx::get().measure(m->title, { 12, 550 }) + 78, 130.f, 280.f) : 92;
    }
    void compact(Ui& ui, RectF r) override {
        auto* m = Hub::get().media();
        if (!m) return;
        RectF a = r.takeLeft(20, 8);
        a = RectF::xywh(a.l, a.cy() - 10, 20, 20);
        if (m->art) ui.image(m->art, a, 1, 6, true); else ui.icon("music", a, theme().text);
        RectF bars = r.takeRight(16, 6);
        for (int i = 0; i < 3; ++i) {
            static const float tall[] = { 9, 14, 7 };
            float h = m->playing ? tall[i] : 3;
            ui.fillRound(RectF::xywh(bars.l + i * 5.5f, bars.cy() - h / 2, 3, h), 1.5f, theme().accent);
        }
        ui.text(m->title, r, theme().text, { 12, 550 });
    }
    void expanded(Ui& ui, RectF r) override {
        auto& hub = Hub::get();
        auto& t = theme();
        auto* m = hub.media();
        if (!m) {
            ui.icon("music", RectF::xywh(r.cx() - 17, r.t + 28, 34, 34), t.dim);
            ui.label(L"Nothing is playing", r.takeTop(104), { .size = 14, .weight = 550, .align = Align::Center, .vertical = Align::End });
            ui.label(L"Play something in an app and its controls appear here.", r.takeTop(24), { .size = 12, .align = Align::Center }, t.dim);
            return;
        }
        if (hub.sessions.size() > 1) {
            RectF row = r.takeTop(28, 10);
            for (size_t i = 0; i < hub.sessions.size() && i < 4; ++i) {
                auto& s = hub.sessions[i];
                float w = std::min(Gfx::get().measure(s.app, { 12, 500 }) + 22, 120.f);
                if (row.w() < w) break;
                RectF b = row.takeLeft(w, 6);
                bool on = &s == m;
                if (on) ui.fillRound(b, 10, t.fillPress);
                auto& c = ui.button("session" + std::to_string(i), b, "", s.app, [sid = s.id] { Hub::get().selectMedia(sid); }, { .radius = 10, .text = 12 });
                c.role = Role::Tab;
                c.selected = on;
                c.value = on ? L"Selected" : L"";
            }
        }
        RectF art = r.takeLeft(92, 16);
        art.b = art.t + 92;
        if (m->art) ui.image(m->art, art, 1, 14, true);
        else { ui.fillRound(art, 14, t.fill); ui.icon("music", art.inset(28), t.dim); }
        ui.label(m->title.empty() ? m->app : m->title, r.takeTop(21), { 15, 600 });
        ui.label(m->artist.empty() ? m->app : m->artist, r.takeTop(19, 4), { 12.5f }, t.dim);
        if (m->duration > 0) {
            RectF line = r.takeTop(16);
            float pos = static_cast<float>(m->now());
            if (m->canSeek) ui.slider("seek", line.inset(-8, 0), L"Position", pos, 0, static_cast<float>(m->duration), [](float v) { Hub::get().mediaCommand("seek", v); });
            else ui.progress(RectF::xywh(line.l, line.cy() - 2, line.w(), 4), pos / static_cast<float>(m->duration), t.accent);
            RectF times = r; times.b = times.t + 14;
            ui.text(clockText(pos), times, t.dim, { .size = 11, .numeric = true });
            ui.text(clockText(m->duration), times, t.dim, { .size = 11, .align = Align::End, .numeric = true });
        } else r.takeTop(16);
        RectF k = RectF::xywh(r.cx() - 62, r.t + 2, 124, 36);
        auto put = [&](const char* cid, const char* ic, const wchar_t* name, const char* cmd, bool enabled, float size) {
            RectF b = k.takeLeft(36, 8);
            if (!enabled) { ui.icon(ic, RectF::xywh(b.cx() - size / 2, b.cy() - size / 2, size, size), alpha(t.dim, .5f)); return; }
            ui.button(cid, b, ic, L"", [cmd = std::string(cmd)] { Hub::get().mediaCommand(cmd); }, { .radius = 18, .iconSize = size }).name = name;
        };
        put("previous", "previous", L"Previous", "previous", m->canPrevious, 20);
        put("play", m->playing ? "pause" : "play", m->playing ? L"Pause" : L"Play", "toggle", m->canToggle, 26);
        put("next", "next", L"Next", "next", m->canNext, 20);
    }
};

struct TimerModule : Module {
    TimerModule() { id = "timer"; icon = "timer"; title = L"Timer"; data = { "timer" }; }
    float height() const override { return 142; }
    bool busy() const override { auto& t = Hub::get().timer; return t.active && (t.running || t.rang || t.left < t.total); }
    float compactWidth() const override { return 104; }
    void compact(Ui& ui, RectF r) override {
        auto& s = Hub::get().timer;
        RectF a = r.takeLeft(18, 8);
        ui.arc(a.cx(), a.cy(), 7.5f, 0, 1, theme().fillPress, 2.5f);
        ui.arc(a.cx(), a.cy(), 7.5f, 0, static_cast<float>(s.remaining() / std::max(1.0, s.total)), s.rang ? theme().warn : theme().accent, 2.5f);
        ui.text(s.rang ? L"Time’s up" : clockText(std::ceil(s.remaining())), r, theme().text, { .size = 12.5f, .weight = 600, .numeric = true });
    }
    void expanded(Ui& ui, RectF r) override {
        auto& hub = Hub::get();
        auto& t = theme();
        auto& s = hub.timer;
        RectF dial = r.takeLeft(126, 20);
        dial.b = dial.t + 126;
        float left = static_cast<float>(s.remaining() / std::max(1.0, s.total));
        ui.arc(dial.cx(), dial.cy(), 56, 0, 1, t.fill, 7);
        ui.arc(dial.cx(), dial.cy(), 56, 0, left, s.rang ? t.warn : t.accent, 7);
        ui.label(clockText(std::ceil(s.remaining())), dial.inset(8, 40), { .size = s.total >= 3600 ? 20.f : 27.f, .weight = 600, .align = Align::Center, .numeric = true });
        ui.label(s.rang ? L"Time’s up" : s.running ? L"Counting down" : s.active ? L"Paused" : L"Set a timer", r.takeTop(24, 6), { 15, 600 });
        RectF row = r.takeTop(32, 8);
        static const int minutes[] = { 1, 5, 10, 25 };
        float w = (row.w() - 18) / 4;
        for (int m : minutes) ui.button("t" + std::to_string(m), row.takeLeft(w, 6), "", format(L"%d m", m), [m] { Hub::get().startTimer(m * 60); }, { .filled = true, .text = 12 }).name = format(L"%d minutes", m);
        row = r.takeTop(36, 6);
        ui.button("toggle", row.takeLeft(row.w() / 2 - 20, 6), s.running ? "pause" : "play", s.running ? L"Pause" : L"Start", [] { Hub::get().toggleTimer(); }, { .radius = 11, .primary = true });
        ui.button("minus", row.takeLeft(36, 4), "minus", L"", [] { auto& x = Hub::get().timer; if (!x.running) { x.total = std::max(60.0, x.total - 60); Hub::get().resetTimer(); } }, { .filled = true }).name = L"One minute less";
        ui.button("plus", row.takeLeft(36, 4), "plus", L"", [] { auto& x = Hub::get().timer; if (x.running) { auto n = x.remaining() + 60; Hub::get().startTimer(n); } else { x.total = std::min(86400.0, x.total + 60); Hub::get().resetTimer(); } }, { .filled = true }).name = L"One minute more";
        ui.button("reset", row, "restart", L"", [] { Hub::get().resetTimer(); }, { .filled = true }).name = L"Reset timer";
    }
};

struct SystemModule : Module {
    SystemModule() { id = "system"; icon = "pulse"; title = L"System"; data = { "system", "battery" }; }
    float height() const override { return 156; }
    float compactWidth() const override { return 150; }
    void compact(Ui& ui, RectF r) override {
        auto& h = Hub::get();
        auto half = [&](RectF b, const char* ic, float v) { ui.icon(ic, b.takeLeft(16, 6), theme().dim); ui.text(format(L"%.0f%%", v * 100), b, theme().text, { .size = 12, .weight = 600, .numeric = true }); };
        half(r.takeLeft(r.w() / 2), "cpu", h.cpu);
        half(r, "memory", h.memory);
    }
    void expanded(Ui& ui, RectF r) override {
        auto& h = Hub::get();
        auto& t = theme();
        auto gb = [](double b) { return format(b >= 1e11 ? L"%.0f GB" : L"%.1f GB", b / (1ull << 30)); };
        auto graph = [&](RectF b, const wchar_t* name, float v, const std::wstring& detail, const std::vector<float>& hist, Color c) {
            ui.fillRound(b, 12, t.fill);
            RectF in = b.inset(12, 10), top = in.takeTop(18);
            ui.label(format(L"%.0f%%", v * 100), top.takeRight(50), { .size = 13, .weight = 650, .align = Align::End, .numeric = true });
            ui.label(name, top, { 12, 500 }, t.dim);
            ui.label(detail, in.takeBottom(15), { 11 }, t.dim);
            std::vector<D2D1_POINT_2F> p;
            in = in.inset(0, 3);
            for (size_t i = 0; i < hist.size(); ++i) p.push_back({ in.r - (hist.size() - 1 - i) * in.w() / 59, in.b - in.h() * std::clamp(hist[i], 0.f, 1.f) });
            ui.polyline(p, c, 1.8f, &in);
        };
        RectF row = r.takeTop(98, 8);
        float w = (row.w() - 8) / 2;
        graph(row.takeLeft(w, 8), L"Processor", h.cpu, L"Last two minutes", h.cpuHistory, t.accent);
        graph(row, L"Memory", h.memory, gb(h.memoryUsed) + L" of " + gb(h.memoryTotal), h.memoryHistory, t.good);
        RectF foot = r.takeTop(40);
        if (h.hasBattery) {
            RectF b = foot.takeRight(foot.w() / 2 - 4);
            ui.icon(h.charging ? "bolt" : "battery", b.takeLeft(20, 8), t.dim);
            ui.label(format(L"Battery %.0f%%", h.battery * 100) + (h.charging ? L", plugged in" : h.batteryMinutes > 0 ? format(L", %dh %02dm left", h.batteryMinutes / 60, h.batteryMinutes % 60) : L""), b, { 12 });
        }
        ui.icon("drive", foot.takeLeft(20, 8), t.dim);
        ui.label(gb(h.diskFree) + L" free of " + gb(h.diskTotal), foot, { 12 });
    }
};

std::vector<std::unique_ptr<Module>> builtInModules() {
    std::vector<std::unique_ptr<Module>> v;
    v.push_back(std::make_unique<MediaModule>());
    v.push_back(std::make_unique<TimerModule>());
    v.push_back(std::make_unique<SystemModule>());
    return v;
}

// ---- Island ----------------------------------------------------------------------------

std::vector<std::string> Island::chosen() {
    std::vector<std::string> v;
    auto& j = Settings::get()["islandModules"];
    if (!j.isArray()) return { "media", "timer", "system" };
    for (auto& m : j.items()) v.push_back(m.string());
    return v;
}
void Island::choose(const std::vector<std::string>& ids) {
    Json a = Json::array();
    for (auto& i : ids) a.push(i);
    Settings::get().set("islandModules", std::move(a));
    Shell::get().island.reloadModules();
}

void Island::open() {
    create({ .title = L"Vitrine Island", .topmost = true, .noActivate = true, .clickThrough = true, .owner = Shell::get().bar.hwnd }, { 0, 0, 10, 10 }) /* owned, so it always stays above the bar */;
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
    addGlass(Glass::Kind::Clear, kRestH / 2, { 0, 0, 1, 1 });
    auto& c = Gfx::get().compositor;
    page_ = c.CreateContainerVisual();
    page_.RelativeSizeAdjustment({ 1, 1 });
    page_.Opacity(0);
    glass->content.Children().InsertAtTop(page_);
    compact_.create();
    compact_.visual.AnchorPoint({ .5f, 0 });
    compact_.visual.RelativeOffsetAdjustment({ .5f, 0, 0 });
    glass->content.Children().InsertAtTop(compact_.visual);
    attachContent(page_);
    // The page is laid out at its final size and centred, so growing the glass reveals it.
    content.visual.AnchorPoint({ .5f, 0 });
    content.visual.RelativeOffsetAdjustment({ .5f, 0, 0 });
    content.visual.Offset({ 0, -kTop * scale, 0 });
    Apps::get().geometryChanged.add([this] { checkCovered(); });
    reloadModules();
    layout();
    Window::show(false);
    refreshLens();
}

void Island::layout() {
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    scale = monitorScale(mon);
    RECT m = monitorRect(mon, false);
    int w = px(kWidth + 80), h = px(380);
    SetWindowPos(hwnd, HWND_TOPMOST, (m.left + m.right - w) / 2, m.top, w, h, SWP_NOACTIVATE);
    paintCompact();
    animate(false);
}

Module* Island::find(const std::string& id) const {
    for (auto& m : modules_) if (m->id == id) return m.get();
    return nullptr;
}

std::vector<std::pair<std::string, std::wstring>> Island::available() {
    std::vector<std::pair<std::string, std::wstring>> out;
    for (auto& m : builtInModules()) out.push_back({ m->id, m->title });
    for (auto& m : Widgets::get().islandModules()) out.push_back({ m->id, m->title });
    return out;
}

void Island::reloadModules() {
    data_.reset();
    auto all = builtInModules();
    for (auto& m : Widgets::get().islandModules()) all.push_back(std::move(m));
    modules_.clear();
    for (auto& id : chosen()) for (auto& m : all) if (m && m->id == id) modules_.push_back(std::move(m));
    if (!find(current_)) current_ = modules_.empty() ? "" : modules_.front()->id;
    subscribe();
    if (!hwnd) return;
    paintCompact();
    invalidate();
    animate();
}

Module* Island::compactModule() const {
    std::string want = Settings::get()["islandCompact"].string("auto");
    if (want != "auto" && want != "none") return find(want);
    if (want == "none") return nullptr;
    for (auto& m : modules_) if (m->busy()) return m.get();
    return nullptr;
}

// At rest only the data that could appear in the capsule is live; the open page adds its own.
void Island::subscribe() {
    std::set<std::string> want;
    std::string mode = Settings::get()["islandCompact"].string("auto");
    if (mode == "auto") { for (auto& m : modules_) if (m->id == "media" || m->id == "timer") want.insert(m->data.begin(), m->data.end()); }
    else if (auto* m = find(mode)) want.insert(m->data.begin(), m->data.end());
    if (expanded_) if (auto* m = find(current_)) {
        want.insert(m->data.begin(), m->data.end());
        if (m->id == "media") want.insert("seconds");
    }
    auto old = std::move(data_); // keep shared sources running across the switch
    data_ = want.empty() ? nullptr : Hub::get().subscribe(want, [this](const std::string& p) {
        if (p != "seconds") paintCompact();
        if (!expanded_) return;
        if (p == "seconds" && !(Hub::get().media() && Hub::get().media()->playing)) return;
        invalidate();
        if (p == "media") animate();
    });
}

RectF Island::target() const {
    float cx = client().cx();
    if (!expanded_) return RectF::xywh(cx - restWidth_ / 2, kTop, restWidth_, kRestH);
    auto* m = find(current_);
    return RectF::xywh(cx - kWidth / 2, kTop, kWidth, kTabs + (m ? m->height() : 120) + 20);
}

void Island::animate(bool animated) {
    RectF r = target();
    glass->setRect({ r.l * scale, r.t * scale, r.r * scale, r.b * scale }, animated);
    glass->setSoft(expanded_);
    glass->setRadius((expanded_ ? 26.f : kRestH / 2) * scale, animated);
    fadeTo(page_, expanded_ ? 1.f : 0.f, animated ? (expanded_ ? 170 : 90) : 0);
    fadeTo(compact_.visual, expanded_ ? 0.f : 1.f, animated ? (expanded_ ? 80 : 190) : 0);
    lens_.start(animated && motion() ? 420 : 1, [this] { refreshLens(); }, false);
}

void Island::refreshLens() {
    if (!glass) return;
    RectF r = target();
    glass->updateLens(toScreen(r));
    checkCovered();
}

void Island::onThemeChanged() { refreshLens(); paintCompact(); }

void Island::paintCompact() {
    if (!hwnd) return;
    auto* m = compactModule();
    float w = m ? m->compactWidth() : 92;
    bool resized = std::fabs(w - restWidth_) > .5f;
    restWidth_ = w;
    compact_.resize(px(w), px(kRestH));
    compact_.draw(scale, [&](Canvas& c) {
        Ui ui(c, *this);
        RectF r = RectF::xywh(0, 0, w, kRestH);
        if (m) { m->compact(ui, r.inset(12, 0)); return; }
        // The resting mark: three panes of glass.
        for (int i = 0; i < 3; ++i) ui.fillRound(RectF::xywh(r.cx() - 19 + i * 14, r.cy() - 3, 10, 6), 3, i == 1 ? theme().accent : alpha(theme().text, .55f));
    });
    if (resized) { if (!expanded_) animate(IsWindowVisible(hwnd)); Shell::get().bar.invalidate(); }
}

void Island::toggle(bool keyboard) {
    if (expanded_) { collapse(); return; }
    if (flyoutRecentlyClosed("island")) return;
    expanded_ = true;
    if (auto* m = compactModule()) current_ = m->id;
    SetWindowLongW(hwnd, GWL_EXSTYLE, GetWindowLongW(hwnd, GWL_EXSTYLE) & ~WS_EX_TRANSPARENT);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    subscribe();
    paintNow();
    animate();
    SetForegroundWindow(hwnd);
    setFocus("tab:" + current_, keyboard);
}

static ULONGLONG g_collapsed;
bool flyoutRecentlyClosed(const std::string& name) { return name == "island" && GetTickCount64() - g_collapsed < 250; }

void Island::collapse() {
    if (!expanded_) return;
    expanded_ = false;
    g_collapsed = GetTickCount64();
    hideTooltip();
    SetWindowLongW(hwnd, GWL_EXSTYLE, GetWindowLongW(hwnd, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    subscribe();
    paintCompact();
    animate();
    if (GetForegroundWindow() == hwnd) if (auto h = Apps::get().active; h && h != hwnd) SetForegroundWindow(h);
}

void Island::show(const std::string& id) {
    if (!find(id)) return;
    current_ = id;
    subscribe();
    invalidate();
    animate();
}

void Island::paint(Ui& ui) {
    if (!expanded_) return;
    auto& t = theme();
    RectF r = target().inset(20, 0);
    RectF tabs = r.takeTop(kTabs);
    tabs = tabs.inset(-8, 8);
    for (auto& m : modules_) {
        bool on = m->id == current_;
        float w = on ? std::min(Gfx::get().measure(m->title, { 13, 500 }) + 50, 170.f) : 36;
        if (tabs.w() < w + 74) break;
        RectF b = tabs.takeLeft(w, 4);
        if (on) ui.fillRound(b, 11, t.fillPress);
        auto& c = ui.button("tab:" + m->id, b, m->icon, on ? m->title : L"", [this, id = m->id] { show(id); }, { .radius = 11 });
        c.role = Role::Tab;
        c.name = m->title;
        c.selected = on;
        if (!on) c.tip = m->title;
        c.context = [this, id = m->id](POINT p) { tabMenu(id, p); };
    }
    ui.button("close", tabs.takeRight(32, 2), "up", L"", [this] { collapse(); }, { .iconSize = 16 }).name = L"Close island";
    auto& s = ui.button("edit", tabs.takeRight(32), "more", L"", [this] { tabMenu(current_, toScreen(Window::find("edit")->r.l, Window::find("edit")->r.b)); }, { .iconSize = 17 });
    s.name = s.tip = L"Change modules";
    if (auto* m = find(current_)) { m->expanded(ui, r.inset(0, 4)); return; }
    ui.label(L"No modules yet", r.takeTop(60), { .size = 15, .weight = 600, .align = Align::Center, .vertical = Align::End });
    ui.button("add", RectF::xywh(r.cx() - 70, r.t + 12, 140, 34), "plus", L"Add a module", [] { openSettings("island"); }, { .primary = true });
}

void Island::tabMenu(const std::string& id, POINT p) {
    auto ids = chosen();
    auto it = std::find(ids.begin(), ids.end(), id);
    std::vector<MenuItem> m;
    if (it != ids.end()) {
        size_t n = static_cast<size_t>(it - ids.begin());
        auto move = [ids, n](int by) { auto v = ids; std::swap(v[n], v[n + by]); choose(v); };
        m.push_back({ L"Show in the capsule", "", [id] { Settings::get().set("islandCompact", id); Shell::get().island.reloadModules(); }, true, Settings::get()["islandCompact"].string() == id });
        m.push_back({ L"Choose the capsule automatically", "", [] { Settings::get().set("islandCompact", "auto"); Shell::get().island.reloadModules(); }, true, Settings::get()["islandCompact"].string("auto") == "auto" });
        m.push_back(MenuItem::separator());
        m.push_back({ L"Move left", "back", [move] { move(-1); }, n > 0 });
        m.push_back({ L"Move right", "forward", [move] { move(1); }, n + 1 < ids.size() });
        m.push_back({ L"Remove", "minus", [ids, n] { auto v = ids; v.erase(v.begin() + static_cast<std::ptrdiff_t>(n)); choose(v); } });
        m.push_back(MenuItem::separator());
    }
    for (auto& [aid, title] : available()) if (std::find(ids.begin(), ids.end(), aid) == ids.end())
        m.push_back({ L"Add " + title, "plus", [ids, aid = aid] { auto v = ids; v.push_back(aid); choose(v); Shell::get().island.show(aid); } });
    m.push_back({ L"Island settings", "settings", [] { openSettings("island"); } });
    showMenu(std::move(m), p, false, hwnd, ring);
}

bool Island::onKey(int vk, bool ctrl, bool shift, bool) {
    if (vk == VK_ESCAPE) { collapse(); return true; }
    if (ctrl && (vk == VK_TAB || vk == VK_NEXT || vk == VK_PRIOR) && !modules_.empty()) {
        size_t n = 0;
        for (size_t i = 0; i < modules_.size(); ++i) if (modules_[i]->id == current_) n = i;
        n = (n + (shift || vk == VK_PRIOR ? modules_.size() - 1 : 1)) % modules_.size();
        show(modules_[n]->id);
        setFocus("tab:" + current_);
        return true;
    }
    return false;
}

void Island::onWheel(float n, float, float y) {
    if (!expanded_ || y > kTabs || modules_.size() < 2) return;
    for (size_t i = 0; i < modules_.size(); ++i) if (modules_[i]->id == current_) {
        size_t to = n < 0 ? std::min(i + 1, modules_.size() - 1) : i ? i - 1 : 0;
        if (to != i) show(modules_[to]->id);
        return;
    }
}

void Island::onBackground(float x, float y, bool) { if (!target().contains(x, y)) collapse(); }
void Island::onDeactivate() { if (!menuOpen()) collapse(); }

} // namespace vt
