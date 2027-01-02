#include "shell.h"
#include "widgets.h"

namespace vt {

// The notch is black in every appearance and hangs from the edge of the screen. Its shape runs kOver
// above the edge, which leaves the rounded corners at the bottom only.
static constexpr float kWidth = 440, kRestW = 190, kRestH = TopBar::kHeight - 1, kRestR = 11, kOpenR = 30, kOver = 48, kEar = 8, kTabs = 46;

// ---- Built-in modules ------------------------------------------------------------------

static std::wstring clockText(double s) {
    long long n = static_cast<long long>(std::max(0.0, s));
    return n >= 3600 ? format(L"%lld:%02lld:%02lld", n / 3600, n / 60 % 60, n % 60) : format(L"%lld:%02lld", n / 60, n % 60);
}

struct MediaModule : Module {
    MediaModule() { id = "media"; icon = "music"; title = L"Media"; data = { "media" }; }
    float height() const override { return Hub::get().sessions.size() > 1 ? 196.f : 158.f; }
    bool busy() const override { auto* m = Hub::get().media(); return m && (m->playing || !m->title.empty()); }
    float compactWidth() const override { return kRestW + 64; }
    void compact(Ui& ui, RectF r) override { // the cover on the left; the sound bars on the right are live visuals
        auto* m = Hub::get().media();
        if (!m) return;
        RectF a = RectF::xywh(r.l - 1, r.cy() - 11, 22, 22);
        if (m->art) ui.image(m->art, a, 1, 5.5f, true); else ui.icon("music", a.inset(1), theme().text);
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
        RectF head = r.takeTop(21);
        head.r -= Wave::kWide + 12; // the sound bars
        ui.label(m->title.empty() ? m->app : m->title, head, { 15, 600 });
        ui.label(m->artist.empty() ? m->app : m->artist, r.takeTop(19, 4), { 12.5f }, t.dim);
        if (m->duration > 0) {
            RectF line = r.takeTop(16);
            float pos = static_cast<float>(m->now());
            auto seek = [](float v) { Hub::get().seek(v); };
            if (m->canSeek) { if (auto at = ui.held("seek")) pos = *at; ui.slider("seek", line.inset(-8, 0), L"Position", pos, 0, static_cast<float>(m->duration), seek, seek); }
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
    float compactWidth() const override { return kRestW + 96; }
    void compact(Ui& ui, RectF r) override {
        auto& s = Hub::get().timer;
        Color c = theme().warn;
        ui.arc(r.l + 9, r.cy(), 7.5f, 0, 1, alpha(c, .28f), 2.6f);
        ui.arc(r.l + 9, r.cy(), 7.5f, 0, static_cast<float>(s.remaining() / std::max(1.0, s.total)), c, 2.6f);
        ui.text(s.rang ? L"Done" : clockText(std::ceil(s.remaining())), r, c, { .size = 13, .weight = 600, .align = Align::End, .numeric = true });
    }
    void expanded(Ui& ui, RectF r) override {
        auto& hub = Hub::get();
        auto& t = theme();
        auto& s = hub.timer;
        RectF dial = r.takeLeft(126, 20);
        dial.b = dial.t + 126;
        float left = static_cast<float>(s.remaining() / std::max(1.0, s.total));
        ui.arc(dial.cx(), dial.cy(), 56, 0, 1, alpha(t.warn, .22f), 7);
        ui.arc(dial.cx(), dial.cy(), 56, 0, left, t.warn, 7);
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
    float compactWidth() const override { return kRestW + 120; }
    void compact(Ui& ui, RectF r) override {
        auto& h = Hub::get();
        auto half = [&](RectF b, const char* ic, float v) { ui.icon(ic, b.takeLeft(16, 6), theme().dim); ui.text(format(L"%.0f%%", v * 100), b, theme().text, { .size = 12, .weight = 600, .numeric = true }); };
        half(r.takeLeft(56), "cpu", h.cpu);
        half(r.takeRight(54), "memory", h.memory);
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
    addGlass(Glass::Kind::Black, kRestR, { 0, 0, 1, 1 });
    glass->setShadow(0, 0);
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
    for (auto& w : waves_) w.create(1);
    compact_.visual.Children().InsertAtTop(waves_[0].visual);
    // The page is laid out at its final size and centred, so growing the shape reveals it.
    content.visual.AnchorPoint({ .5f, 0 });
    content.visual.RelativeOffsetAdjustment({ .5f, 0, 0 });
    waves_[1].visual.RelativeOffsetAdjustment({ .5f, 0, 0 });
    page_.Children().InsertAtTop(waves_[1].visual);
    for (int i = 0; i < 2; ++i) {
        ears_[i].create();
        glass->root.Children().InsertAtTop(ears_[i].visual);
    }
    reloadModules();
    layout();
}

void Island::layout() {
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    scale = monitorScale(mon);
    RECT m = monitorRect(mon, false);
    int w = px(kWidth + 100), h = px(400);
    SetWindowPos(hwnd, HWND_TOPMOST, (m.left + m.right - w) / 2, m.top, w, h, SWP_NOACTIVATE);
    content.visual.Offset({ 0, kOver * scale, 0 });
    compact_.visual.Offset({ 0, kOver * scale, 0 });
    for (auto& w : waves_) w.create(scale);
    for (int i = 0; i < 2; ++i) { // drawn once: a square with a quarter circle cut out of its outer corner
        ears_[i].resize(px(kEar), px(kEar));
        ears_[i].draw(scale, [&](Canvas& c) {
            winrt::com_ptr<ID2D1PathGeometry> g;
            winrt::com_ptr<ID2D1GeometrySink> s;
            winrt::check_hresult(Gfx::get().d2d->CreatePathGeometry(g.put()));
            winrt::check_hresult(g->Open(s.put()));
            float in = i ? 0 : kEar, out = kEar - in;
            s->BeginFigure({ out, 0 }, D2D1_FIGURE_BEGIN_FILLED);
            s->AddLine({ in, 0 });
            s->AddLine({ in, kEar });
            s->AddArc({ { out, 0 }, { kEar, kEar }, 0, i ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
            s->EndFigure(D2D1_FIGURE_END_CLOSED);
            s->Close();
            ThemeScope black(true, true);
            c.dc->FillGeometry(g.get(), c.brush(theme().surface));
        });
        auto e = Gfx::get().compositor.CreateExpressionAnimation(i ? L"Vector3(g.Offset.X + g.Size.X - o, 0, 0)" : L"Vector3(g.Offset.X - w + o, 0, 0)");
        e.SetReferenceParameter(L"g", glass->shape);
        e.SetScalarParameter(L"w", static_cast<float>(px(kEar)));
        e.SetScalarParameter(L"o", .5f); // overlaps a little, so no seam shows while it moves
        ears_[i].visual.StartAnimation(L"Offset", e);
    }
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
    want.insert({ "volume", "battery" }); // both are announced for a moment when they change
    auto old = std::move(data_); // keep shared sources running across the switch
    data_ = want.empty() ? nullptr : Hub::get().subscribe(want, [this](const std::string& p) {
        if (p == "volume" || p == "battery") { activity(p); if (p == "volume" || !expanded_) return; }
        if (p != "seconds") paintCompact();
        if (!expanded_) return;
        if (p == "seconds" && !(Hub::get().media() && Hub::get().media()->playing)) return;
        invalidate();
        if (p == "media") animate();
    });
}

RectF Island::target() const {
    float cx = client().cx(), more = hint_ && motion() ? 1.f : 0.f;
    if (!expanded_) return RectF::xywh(cx - restWidth_ / 2 - 6 * more, 0, restWidth_ + 12 * more, kRestH + 4 * more);
    auto* m = find(current_);
    return RectF::xywh(cx - kWidth / 2, 0, kWidth, kTabs + (m ? m->height() : 120) + 22);
}

void Island::animate(bool animated) {
    RectF r = target();
    // Opening has a little life in it, closing settles without going past.
    float damping = expanded_ ? .84f : hint_ ? .8f : 1.f, period = expanded_ ? 440.f : 420.f;
    glass->setRect({ r.l * scale, (r.t - kOver) * scale, r.r * scale, r.b * scale }, animated, damping, period);
    glass->setRadius((expanded_ ? kOpenR : hint_ ? kRestR + 2 : kRestR) * scale, animated, period);
    glass->setShadow(expanded_ ? 1.f : 0.f, animated ? (expanded_ ? 260 : 160) : 0);
    fadeTo(page_, expanded_ ? 1.f : 0.f, animated ? (expanded_ ? 240 : 110) : 0);
    fadeTo(compact_.visual, expanded_ ? 0.f : 1.f, animated ? (expanded_ ? 90 : 280) : 0);
    page_.CenterPoint({ kWidth / 2 * scale, kOver * scale, 0 });
    float shrink = expanded_ ? 1.f : .86f;
    if (animated && motion()) springTo(page_, L"Scale", Num3{ shrink, shrink, 1 }, period, expanded_ ? .9f : 1);
    else { page_.StopAnimation(L"Scale"); page_.Scale({ shrink, shrink, 1 }); }
}

void Island::hint(bool on) {
    if (on == hint_) return;
    hint_ = on;
    if (!expanded_) animate();
}

void Island::paintCompact() {
    if (!hwnd) return;
    ThemeScope black(true, true);
    auto* m = compactModule();
    float w = !activity_.empty() ? kRestW + 84 : m ? std::max(m->compactWidth(), kRestW) : kRestW;
    bool resized = std::fabs(w - restWidth_) > .5f;
    restWidth_ = w;
    compact_.resize(px(w), px(kRestH));
    compact_.draw(scale, [&](Canvas& c) {
        Ui ui(c, *this);
        RectF r = RectF::xywh(0, 0, w, kRestH);
        auto& hub = Hub::get();
        auto& t = theme();
        RectF in = r.inset(12, 0);
        if (activity_ == "volume") {
            ui.icon(hub.muted ? "mute" : "volume", RectF::xywh(in.l, in.cy() - 9, 18, 18), t.text, 1.9f);
            RectF bar = RectF::xywh(in.r - 62, in.cy() - 2.5f, 62, 5);
            ui.fillRound(bar, 2.5f, t.fillPress);
            float v = hub.muted ? 0 : hub.volume;
            if (v > .01f) { bar.r = bar.l + std::max(5.f, bar.w() * v); ui.fillRound(bar, 2.5f, t.text); }
        } else if (activity_ == "charging") {
            ui.icon("bolt", RectF::xywh(in.l, in.cy() - 9, 18, 18), t.good, 1.9f);
            ui.text(format(L"%.0f%%", hub.battery * 100), in, t.good, { .size = 13, .weight = 600, .align = Align::End, .numeric = true });
        } else if (m) m->compact(ui, in);
    });
    wave();
    if (resized) { if (!expanded_) animate(IsWindowVisible(hwnd)); Shell::get().bar.invalidate(); }
}

// ---- Live parts ------------------------------------------------------------------------

void Wave::create(float scale) {
    auto& c = Gfx::get().compositor;
    if (!visual) { visual = c.CreateContainerVisual(); brush_ = c.CreateColorBrush(uiColor(rgb(0xFFFFFF))); }
    scale_ = scale;
    build();
}

void Wave::build() {
    auto& c = Gfx::get().compositor;
    visual.Children().RemoveAll();
    visual.Size({ kWide * scale_, kHigh * scale_ });
    shapes_ = c.CreateShapeVisual();
    shapes_.Size({ kWide * scale_, kHigh * scale_ });
    visual.Children().InsertAtTop(shapes_);
    lines_.clear();
    for (int i = 0; i < kBars; ++i) {
        auto line = c.CreateLineGeometry();
        float x = (1.5f + i * (kWide - 3) / (kBars - 1)) * scale_, y = kHigh / 2 * scale_;
        line.Start({ x, y });
        line.End({ x, y + .1f });
        auto s = c.CreateSpriteShape(line);
        s.StrokeBrush(brush_);
        s.StrokeThickness(2.4f * scale_);
        s.StrokeStartCap(wuc::CompositionStrokeCap::Round);
        s.StrokeEndCap(wuc::CompositionStrokeCap::Round);
        shapes_.Shapes().Append(s);
        lines_.push_back(line);
    }
}

void Wave::colour(Color c) { brush_.Color(uiColor(c)); }

void Wave::level(float loud, bool still) {
    static const float shape[kBars] = { .50f, .82f, 1, .88f, .70f, .46f };
    for (int i = 0; i < kBars; ++i) {
        float wild = still ? .8f : .35f + .65f * static_cast<float>(rand()) / RAND_MAX;
        float h = std::max(.1f, (kHigh - 2.6f) * std::clamp(loud * shape[i] * wild * 1.25f, 0.f, 1.f)) * scale_ / 2;
        float x = (1.5f + i * (kWide - 3) / (kBars - 1)) * scale_, y = kHigh / 2 * scale_;
        if (motion()) { springTo(lines_[i], L"Start", Num2{ x, y - h }, 165, .9f); springTo(lines_[i], L"End", Num2{ x, y + h }, 165, .9f); }
        else { lines_[i].Start({ x, y - h }); lines_[i].End({ x, y + h }); }
    }
}

void Island::wave() {
    auto* m = Hub::get().media();
    auto* c = compactModule();
    bool closed = m && activity_.empty() && c && c->id == "media", page = m && current_ == "media";
    waves_[0].visual.IsVisible(closed);
    waves_[1].visual.IsVisible(page);
    waves_[0].visual.Offset({ (restWidth_ - 11 - Wave::kWide) * scale, (kRestH - Wave::kHigh) / 2 * scale, 0 });
    float down = kTabs + 4 + (Hub::get().sessions.size() > 1 ? 38.f : 0.f);
    waves_[1].visual.Offset({ (kWidth / 2 - 22 - Wave::kWide) * scale, (kOver + down + 2) * scale, 0 });
    if (!m || !(closed || page)) { beat_.stop(); return; }
    if (m->art != waveArt_ || !m->art) {
        waveArt_ = m->art;
        Color tone = m->art ? vividColour(m->art) : theme().good;
        for (auto& w : waves_) w.colour(tone);
    }
    if (m->playing && motion()) { if (!beat_.running()) beat_.start(90, [this] { beat(); }, true, 10); return; }
    beat_.stop();
    loud_ = 0;
    for (auto& w : waves_) w.level(m->playing ? .7f : 0.f, true);
}

void Island::beat() {
    if (!visible()) return; // an app fills the screen
    float p = Hub::get().loudness();
    quiet_ = p > .003f ? 0 : quiet_ + 1;
    float want = quiet_ > 12 ? .55f + .25f * std::sin(static_cast<float>(GetTickCount64() % 100000) / 430.f) : std::clamp(std::pow(p, .6f) * 1.2f, .08f, 1.f);
    loud_ += (want - loud_) * (want > loud_ ? .8f : .45f);
    waves_[expanded_ ? 1 : 0].level(loud_, false);
}

// What just changed is shown for a moment, as long as no panel with the same control is open.
void Island::activity(const std::string& provider) {
    auto& hub = Hub::get();
    std::string now;
    if (provider == "volume") {
        bool changed = lastVolume_ >= 0 && hub.hasAudio && (std::fabs(hub.volume - lastVolume_) > .004f || hub.muted != lastMuted_);
        lastVolume_ = hub.hasAudio ? hub.volume : -1;
        lastMuted_ = hub.muted;
        if (changed) now = "volume";
    } else {
        if (powerKnown_ && hub.hasBattery && hub.charging && !lastCharging_) now = "charging";
        lastCharging_ = hub.charging;
        powerKnown_ = true;
    }
    if (now.empty() || expanded_ || flyoutOpen(true)) return;
    activity_ = now;
    brief_.start(1700, [this] { activity_.clear(); paintCompact(); }, false);
    paintCompact();
}

void Island::toggle(bool keyboard) {
    if (expanded_) { collapse(); return; }
    if (flyoutRecentlyClosed("island")) return;
    Edges::get().reveal(true);
    closeMenu(false);
    dismissFlyout();
    expanded_ = true;
    brief_.stop();
    activity_.clear();
    if (auto* m = compactModule()) current_ = m->id;
    letThrough(false);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    subscribe();
    paintNow();
    animate();
    SetForegroundWindow(hwnd);
    setFocus("tab:" + current_, keyboard);
}

static ULONGLONG g_collapsed;
bool flyoutRecentlyClosed(const std::string& name) { return name == "island" && GetTickCount64() - g_collapsed < 250; }

void Island::collapse(bool giveBack) {
    if (!expanded_) return;
    expanded_ = false;
    g_collapsed = GetTickCount64();
    hideTooltip();
    letThrough(true);
    subscribe();
    paintCompact();
    animate();
    if (giveBack && GetForegroundWindow() == hwnd) if (auto h = Apps::get().active; h && h != hwnd) SetForegroundWindow(h);
}

void Island::show(const std::string& id) {
    if (!find(id)) return;
    current_ = id;
    wave();
    subscribe();
    invalidate();
    animate();
}

void Island::paint(Ui& ui) {
    if (!expanded_) return;
    ThemeScope black(true, true);
    auto& t = theme();
    RectF r = target().inset(22, 0);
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
    ui.button("close", tabs.takeRight(32, 2), "up", L"", [this] { collapse(); }, { .iconSize = 16 }).name = L"Close";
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
        m.push_back({ L"Show in the Notch", "", [id] { Settings::get().set("islandCompact", id); Shell::get().island.reloadModules(); }, true, Settings::get()["islandCompact"].string() == id });
        m.push_back({ L"Choose Automatically", "", [] { Settings::get().set("islandCompact", "auto"); Shell::get().island.reloadModules(); }, true, Settings::get()["islandCompact"].string("auto") == "auto" });
        m.push_back(MenuItem::separator());
        m.push_back({ L"Move Left", "back", [move] { move(-1); }, n > 0 });
        m.push_back({ L"Move Right", "forward", [move] { move(1); }, n + 1 < ids.size() });
        m.push_back({ L"Remove", "minus", [ids, n] { auto v = ids; v.erase(v.begin() + static_cast<std::ptrdiff_t>(n)); choose(v); } });
        m.push_back(MenuItem::separator());
    }
    for (auto& [aid, title] : available()) if (std::find(ids.begin(), ids.end(), aid) == ids.end())
        m.push_back({ L"Add " + title, "plus", [ids, aid = aid] { auto v = ids; v.push_back(aid); choose(v); Shell::get().island.show(aid); } });
    m.push_back({ L"Notch Settings…", "settings", [] { openSettings("island"); } });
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
