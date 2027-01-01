#include "widgets.h"
#include <shlwapi.h>

namespace vt {

using widget::NodeType;

// ---- Renderer --------------------------------------------------------------------------

Json WidgetRenderer::lookup(const std::string& path) const {
    if (path.rfind("settings.", 0) == 0) {
        std::string id = path.substr(9);
        if (auto* v = settings.find(id)) return *v;
        for (auto& s : widget->package.manifest.settings) if (s.id == id) return s.fallback;
        return {};
    }
    return Hub::get().value(path);
}

Color WidgetRenderer::color(const std::string& c) const {
    auto& t = theme();
    if (c[0] == '#') return t.highContrast ? t.text : rgb(static_cast<uint32_t>(std::stoul(c.substr(1), nullptr, 16)));
    return c == "dim" ? t.dim : c == "accent" ? t.accent : c == "good" ? t.good : c == "warn" ? t.warn : c == "bad" ? t.bad : t.text;
}

static void walk(const widget::Node& n, const std::function<void(const widget::Node&)>& f) { f(n); for (auto& c : n.children) walk(c, f); }

std::set<std::string> WidgetRenderer::providers() const {
    auto& m = widget->package.manifest;
    std::set<std::string> p = m.data;
    auto live = [&](const widget::Node& n) {
        for (auto* b : { &n.text, &n.value, &n.when })
            for (auto* ticking : { "clock.seconds", "media.position", "media.progress" }) if (b->source.find(ticking) != std::string::npos) p.insert("seconds");
    };
    walk(m.layout, live);
    return p;
}

void WidgetRenderer::sample() {
    auto& m = widget->package.manifest;
    auto record = [&](const widget::Node& n) {
        if (n.type != NodeType::Graph) return;
        auto& h = history_[&n];
        h.push_back(static_cast<float>(widget::evaluate(n.value, [this](auto& p) { return lookup(p); }) / n.max));
        if (h.size() > 60) h.erase(h.begin());
    };
    walk(m.layout, record);
    if (m.hasCompact) walk(m.compact, record);
}

static TextStyle styleOf(const widget::Node& n) {
    TextStyle s{ static_cast<float>(n.size), static_cast<int>(n.weight) };
    s.align = n.align == "center" ? Align::Center : n.align == "end" ? Align::End : Align::Start;
    s.wrap = n.lines > 1;
    s.numeric = true;
    return s;
}

WidgetRenderer::Size WidgetRenderer::measure(const widget::Node& n, float maxW) {
    auto look = [this](auto& p) { return lookup(p); };
    if (!widget::truthy(n.when, look)) return { -1, -1 };
    Size s{ 0, 0 };
    float pad = static_cast<float>(n.padding), gap = static_cast<float>(n.gap);
    switch (n.type) {
    case NodeType::Text: {
        auto t = widen(widget::expand(n.text, look));
        auto st = styleOf(n);
        st.align = Align::Start;
        DWRITE_TEXT_METRICS m{};
        Gfx::get().layout(t.empty() ? L" " : t, st, st.wrap ? maxW : 10000, 10000)->GetMetrics(&m);
        float line = m.lineCount ? m.height / m.lineCount : m.height;
        s = { std::ceil(m.widthIncludingTrailingWhitespace) + 1, std::ceil(line * std::min<UINT32>(m.lineCount, n.lines)) };
        break;
    }
    case NodeType::Icon: s = { static_cast<float>(n.size), static_cast<float>(n.size) }; break;
    case NodeType::Image: s = { 48, 48 }; break;
    case NodeType::Progress: s = { 0, 6 }; break;
    case NodeType::Ring: s = { 56, 56 }; break;
    case NodeType::Graph: s = { 0, 40 }; break;
    case NodeType::Divider: s = { 1, 1 }; break;
    case NodeType::Spacer: break;
    case NodeType::Button: {
        auto t = widen(widget::expand(n.text, look));
        s = { t.empty() ? 34 : Gfx::get().measure(t, { 13, 500 }) + 24 + (n.icon.empty() ? 0 : 24), 32 };
        break;
    }
    case NodeType::Column: case NodeType::Row: case NodeType::Stack: {
        int shown = 0;
        for (auto& c : n.children) {
            Size k = measure(c, std::max(0.f, maxW - 2 * pad));
            if (k.w < 0) continue;
            if (n.type == NodeType::Row) { s.w += k.w; s.h = std::max(s.h, k.h); }
            else if (n.type == NodeType::Column) { s.w = std::max(s.w, k.w); s.h += k.h; }
            else { s.w = std::max(s.w, k.w); s.h = std::max(s.h, k.h); }
            ++shown;
        }
        float gaps = gap * std::max(0, shown - 1);
        if (n.type == NodeType::Row) s.w += gaps; else if (n.type == NodeType::Column) s.h += gaps;
        s.w += 2 * pad;
        s.h += 2 * pad;
        break;
    }
    }
    if (n.width > 0) s.w = static_cast<float>(n.width);
    if (n.height > 0) s.h = static_cast<float>(n.height);
    return s;
}

static void runAction(const std::string& a) {
    auto& h = Hub::get();
    if (a.rfind("media.", 0) == 0) h.mediaCommand(a.substr(6));
    else if (a == "timer.toggle") h.toggleTimer();
    else if (a == "timer.reset") h.resetTimer();
    else if (a.rfind("timer.start:", 0) == 0) h.startTimer(std::stoi(a.substr(12)));
    else if (a.rfind("open:https://", 0) == 0) ShellExecuteW(nullptr, L"open", widen(a.substr(5)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void WidgetRenderer::draw(Ui& ui, const widget::Node& n, RectF r, const std::string& id) {
    auto look = [this](auto& p) { return lookup(p); };
    if (!widget::truthy(n.when, look)) return;
    Color c = color(n.color);
    switch (n.type) {
    case NodeType::Text: ui.label(widen(widget::expand(n.text, look)), r, styleOf(n), c); return;
    case NodeType::Icon: ui.icon(n.icon, r, c); return;
    case NodeType::Image: {
        auto& px = widget->images[n.text.source];
        if (!px) if (auto f = widget->package.files.find(n.text.source); f != widget->package.files.end()) px = pixelsFromMemory(f->second, 800);
        ui.image(px, r, 1, 8);
        return;
    }
    case NodeType::Progress: ui.progress(r, static_cast<float>(widget::evaluate(n.value, look) / n.max), n.color == "text" ? theme().accent : c); return;
    case NodeType::Ring: {
        float w = std::max(3.f, std::min(r.w(), r.h()) * .1f), rad = (std::min(r.w(), r.h()) - w) / 2;
        ui.arc(r.cx(), r.cy(), rad, 0, 1, theme().fillPress, w);
        ui.arc(r.cx(), r.cy(), rad, 0, std::clamp(static_cast<float>(widget::evaluate(n.value, look) / n.max), 0.f, 1.f), n.color == "text" ? theme().accent : c, w);
        auto t = widen(widget::expand(n.text, look));
        if (!t.empty()) ui.label(t, r, { .size = static_cast<float>(n.size), .weight = 600, .align = Align::Center, .numeric = true });
        return;
    }
    case NodeType::Graph: {
        auto& h = history_[&n];
        std::vector<D2D1_POINT_2F> p;
        RectF in = r.inset(0, 2);
        for (size_t i = 0; i < h.size(); ++i) p.push_back({ in.r - (h.size() - 1 - i) * in.w() / 59, in.b - in.h() * std::clamp(h[i], 0.f, 1.f) });
        ui.polyline(p, n.color == "text" ? theme().accent : c, 1.8f, &in);
        return;
    }
    case NodeType::Divider: ui.divider(r); return;
    case NodeType::Spacer: return;
    case NodeType::Button: {
        auto t = widen(widget::expand(n.text, look));
        auto& b = ui.button(id, r, n.icon, t, [a = n.action] { runAction(a); }, { .radius = 10, .filled = true });
        if (t.empty()) b.name = widen(n.action);
        return;
    }
    default: break;
    }
    RectF in = r.inset(static_cast<float>(n.padding));
    bool row = n.type == NodeType::Row;
    if (n.type == NodeType::Stack) {
        for (size_t i = 0; i < n.children.size(); ++i) {
            auto& k = n.children[i];
            Size s = measure(k, in.w());
            bool fill = k.grow > 0 || k.type == NodeType::Row || k.type == NodeType::Column;
            float w = fill ? in.w() : std::min(s.w, in.w()), h = fill ? in.h() : std::min(s.h, in.h());
            float x = n.align == "center" ? in.cx() - w / 2 : n.align == "end" ? in.r - w : in.l;
            float y = n.justify == "center" ? in.cy() - h / 2 : n.justify == "end" ? in.b - h : in.t;
            draw(ui, k, RectF::xywh(x, y, w, h), id + "." + std::to_string(i));
        }
        return;
    }
    struct Part { const widget::Node* n; Size s; float grow; size_t i; };
    std::vector<Part> parts;
    float used = 0, grow = 0;
    for (size_t i = 0; i < n.children.size(); ++i) {
        auto& k = n.children[i];
        Size s = measure(k, in.w());
        if (s.w < 0) continue;
        float g = static_cast<float>(k.grow);
        bool flexible = (row && (k.type == NodeType::Progress || k.type == NodeType::Graph) && k.width <= 0) || k.type == NodeType::Spacer;
        if (g <= 0 && flexible && (row ? k.width : k.height) <= 0) g = 1;
        used += row ? s.w : s.h;
        grow += g;
        parts.push_back({ &k, s, g, i });
    }
    if (parts.empty()) return;
    float gap = static_cast<float>(n.gap), room = (row ? in.w() : in.h()) - used - gap * (parts.size() - 1);
    float at = row ? in.l : in.t;
    if (grow <= 0 && room > 0) {
        if (n.justify == "center") at += room / 2;
        else if (n.justify == "end") at += room;
        else if (n.justify == "between" && parts.size() > 1) gap += room / (parts.size() - 1);
    }
    for (auto& p : parts) {
        float main = row ? p.s.w : p.s.h;
        if (room > 0 && grow > 0) main += room * p.grow / grow;
        else if (room < 0 && row && p.n->type == NodeType::Text) main = std::max(0.f, main + room); // long text gives way first
        if (row && room < 0 && p.n->type == NodeType::Text) room = std::min(0.f, room + p.s.w - main);
        float crossMax = row ? in.h() : in.w(), cross = row ? p.s.h : p.s.w;
        auto type = p.n->type;
        bool stretch = n.align == "stretch" || (!row && (type == NodeType::Progress || type == NodeType::Graph || type == NodeType::Divider || type == NodeType::Row || type == NodeType::Column || type == NodeType::Text) && p.n->width <= 0) ||
                       (row && (type == NodeType::Column || type == NodeType::Divider) && p.n->height <= 0);
        cross = stretch ? crossMax : std::min(cross, crossMax);
        float off = n.align == "center" || (row && !stretch) ? (crossMax - cross) / 2 : n.align == "end" ? crossMax - cross : 0;
        RectF box = row ? RectF::xywh(at, in.t + off, main, cross) : RectF::xywh(in.l + off, at, cross, main);
        draw(ui, *p.n, box, id + "." + std::to_string(p.i));
        at += main + gap;
    }
}

void WidgetRenderer::paint(Ui& ui, const widget::Node& root, RectF r) { ui.clip(r); draw(ui, root, r, "w"); ui.unclip(); }

// ---- Island pages made from widgets ----------------------------------------------------

struct WidgetModule : Module {
    WidgetRenderer view;
    mutable ULONGLONG sampled = 0;
    explicit WidgetModule(WidgetRef w, Json settings) : view(w, std::move(settings)) {
        auto& m = w->package.manifest;
        id = "widget:" + m.id;
        title = widen(m.name);
        icon = "widget";
        data = view.providers();
    }
    float height() const override { return std::clamp(static_cast<float>(view.widget->package.manifest.height), 80.f, 280.f); }
    float compactWidth() const override { return 150; }
    void tick() { if (data.count("system") && GetTickCount64() - sampled > 1500) { sampled = GetTickCount64(); view.sample(); } }
    void compact(Ui& ui, RectF r) override {
        tick();
        auto& m = view.widget->package.manifest;
        if (!m.hasCompact) { ui.text(title, r, theme().text, { 12, 600, Align::Center }); return; }
        view.paint(ui, m.compact, r);
    }
    void expanded(Ui& ui, RectF r) override { tick(); view.paint(ui, view.widget->package.manifest.layout, r); }
};

// ---- Library ---------------------------------------------------------------------------

Widgets& Widgets::get() { static Widgets* w = new Widgets; return *w; }

static std::wstring userFolder() { auto f = dataFolder() + L"\\widgets"; CreateDirectoryW(f.c_str(), nullptr); return f; }

static void collect(const std::wstring& folder, const std::string& prefix, widget::Files& out, int depth) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L".." || (fd.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_HIDDEN))) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 4) collect(folder + L"\\" + n, prefix + narrow(n) + "/", out, depth + 1); continue; }
        if (out.size() > widget::kMaxFiles) break;
        if (auto s = readFile(folder + L"\\" + n, widget::kMaxFileBytes)) out[prefix + narrow(n)] = std::move(*s);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

WidgetRef Widgets::loadFolder(const std::wstring& folder, bool builtIn, std::wstring* error) {
    try {
        widget::Files files;
        collect(folder, "", files, 0);
        auto w = std::make_shared<InstalledWidget>();
        w->package = widget::load(std::move(files));
        w->folder = folder;
        w->builtIn = builtIn;
        return w;
    } catch (const std::exception& e) {
        if (error) *error = widen(e.what());
        else log(L"widget %s was skipped: %S", folder.c_str(), e.what());
        return nullptr;
    }
}

void Widgets::reload() {
    library_.clear();
    auto scan = [&](const std::wstring& root, bool builtIn) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
            if (auto w = loadFolder(root + L"\\" + fd.cFileName, builtIn)) {
                auto old = std::find_if(library_.begin(), library_.end(), [&](auto& o) { return o->package.manifest.id == w->package.manifest.id; });
                if (old != library_.end()) *old = w; else library_.push_back(w);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };
    scan(moduleFolder() + L"\\widgets", true);
    scan(userFolder(), false);
    std::sort(library_.begin(), library_.end(), [](auto& a, auto& b) { return a->package.manifest.name < b->package.manifest.name; });
    loaded_ = true;
}

WidgetRef Widgets::find(const std::string& id) const { for (auto& w : library_) if (w->package.manifest.id == id) return w; return nullptr; }

std::vector<std::unique_ptr<Module>> Widgets::islandModules() {
    if (!loaded_) reload();
    std::vector<std::unique_ptr<Module>> v;
    for (auto& w : library_) if (w->package.manifest.island) v.push_back(std::make_unique<WidgetModule>(w, Settings::get()["widgetModules"][w->package.manifest.id]));
    return v;
}

static bool removeTree(const std::wstring& path) {
    std::wstring from = path + std::wstring(1, L'\0');
    SHFILEOPSTRUCTW op{ nullptr, FO_DELETE, from.c_str(), nullptr, FOF_NO_UI };
    return SHFileOperationW(&op) == 0;
}

static bool writeTree(const std::wstring& folder, const widget::Files& files) {
    CreateDirectoryW(folder.c_str(), nullptr);
    for (auto& [name, data] : files) {
        std::wstring path = folder;
        std::wstring rest = widen(name);
        for (size_t s; (s = rest.find(L'/')) != std::wstring::npos; rest = rest.substr(s + 1)) { path += L"\\" + rest.substr(0, s); CreateDirectoryW(path.c_str(), nullptr); }
        if (!writeFile(path + L"\\" + rest, data)) return false;
    }
    return true;
}

std::wstring Widgets::import(const std::wstring& path) {
    widget::Package p;
    try {
        if (PathIsDirectoryW(path.c_str())) { widget::Files f; collect(path, "", f, 0); p = widget::load(std::move(f)); }
        else {
            auto bytes = readFile(path, widget::kMaxPackageBytes);
            if (!bytes) return L"The file could not be read, or is larger than 8 MB.";
            p = widget::readPackage(*bytes);
        }
    } catch (const std::exception& e) { return widen(e.what()); }
    std::wstring dest = userFolder() + L"\\" + widen(p.manifest.id), staging = dest + L".new";
    if (PathIsDirectoryW(staging.c_str())) removeTree(staging);
    if (!writeTree(staging, p.files)) { removeTree(staging); return L"The widget could not be saved: " + errorText(HRESULT_FROM_WIN32(GetLastError())); }
    if (PathIsDirectoryW(dest.c_str()) && !removeTree(dest)) { removeTree(staging); return L"The earlier version of this widget is in use."; }
    if (!MoveFileExW(staging.c_str(), dest.c_str(), 0)) return L"The widget could not be installed: " + errorText(HRESULT_FROM_WIN32(GetLastError()));
    log(L"installed widget %S %S", p.manifest.id.c_str(), p.manifest.version.c_str());
    reload();
    openPlaced();
    Shell::get().island.reloadModules();
    return {};
}

std::wstring Widgets::exportTo(const std::string& id, const std::wstring& path) {
    auto w = find(id);
    if (!w) return L"That widget is not installed.";
    try { if (!writeFile(path, widget::writePackage(w->package.files))) return errorText(HRESULT_FROM_WIN32(GetLastError())); }
    catch (const std::exception& e) { return widen(e.what()); }
    return {};
}

void Widgets::uninstall(const std::string& id) {
    auto w = find(id);
    if (!w || w->builtIn) return;
    removeTree(w->folder);
    reload();
    openPlaced();
    Shell::get().island.reloadModules();
}

std::wstring Widgets::createFromExample(std::wstring& folder) {
    auto w = find("vitrine.example");
    if (!w) return L"The example widget is missing from this installation.";
    PWSTR docs = nullptr;
    SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_CREATE, nullptr, &docs);
    std::wstring base = std::wstring(docs ? docs : L"") + L"\\Vitrine Widgets";
    CoTaskMemFree(docs);
    CreateDirectoryW(base.c_str(), nullptr);
    folder = base + L"\\My widget";
    for (int i = 2; PathFileExistsW(folder.c_str()); ++i) folder = base + format(L"\\My widget %d", i);
    auto files = w->package.files;
    Json m = Json::parse(files["manifest.json"]);
    m.set("id", "me.my-widget").set("name", "My widget");
    files["manifest.json"] = m.dump();
    return writeTree(folder, files) ? L"" : errorText(HRESULT_FROM_WIN32(GetLastError()));
}

// ---- On the desktop --------------------------------------------------------------------

static constexpr float kShade = 24;

struct Widgets::Placed : Window {
    std::string instance, id;
    std::unique_ptr<WidgetRenderer> view;
    Hub::Token data;
    bool hoverFrame = false, tracking = false, raised = false;

    void build(const Json& j, WidgetRef w) {
        instance = j["instance"].string();
        id = j["id"].string();
        view = std::make_unique<WidgetRenderer>(w, j["settings"]);
        auto& m = w->package.manifest;
        POINT at{ j["x"].integer(), j["y"].integer() };
        HMONITOR mon = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
        float k = monitorScale(mon);
        RECT work = monitorRect(mon, true);
        int cw = static_cast<int>((std::clamp(j["w"].integer(m.width), m.minWidth, m.maxWidth) + 2 * kShade) * k);
        int ch = static_cast<int>((std::clamp(j["h"].integer(m.height), m.minHeight, m.maxHeight) + 2 * kShade) * k);
        int shade = static_cast<int>(kShade * k);
        at.x = std::clamp<LONG>(at.x, work.left - shade, std::max(work.left - shade, work.right - cw + shade));
        at.y = std::clamp<LONG>(at.y, work.top - shade, std::max(work.top - shade, work.bottom - ch + shade));
        create({ .title = widen(m.name) + L" widget", .noActivate = true }, { at.x, at.y, at.x + cw, at.y + ch });
        addGlass(Glass::Kind::Frosted, 18, client().inset(kShade));
        SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        show(false);
        updateVisibility();
    }
    void raise(bool on) {
        if (raised == on) return;
        raised = on;
        SetWindowPos(hwnd, on ? HWND_TOPMOST : HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    bool overlapped() const {
        RECT r, x;
        GetWindowRect(hwnd, &r);
        for (auto& w : Apps::get().windows) { RECT f = frameBounds(w.hwnd); if (!w.minimized && IntersectRect(&x, &f, &r)) return true; }
        return false;
    }
    void updateVisibility() {
        RECT r = toScreen(client().inset(kShade));
        bool covered = Shell::get().fullscreen;
        for (auto& w : Apps::get().windows) {
            RECT f = frameBounds(w.hwnd), x;
            if (!w.minimized && IntersectRect(&x, &f, &r) && EqualRect(&x, &r)) covered = true;
        }
        if (covered) { data.reset(); return; }
        if (data) return;
        data = Hub::get().subscribe(view->providers(), [this](const std::string& p) { if (p == "system") view->sample(); invalidate(); });
        invalidate();
    }
    void paint(Ui& ui) override {
        RectF r = client().inset(kShade);
        view->paint(ui, view->widget->package.manifest.layout, r);
        if (!hoverFrame) return;
        auto& b = ui.button("more", RectF::xywh(r.r - 32, r.t + 6, 26, 26), "more", L"", [this] { RECT s = toScreen(find("more")->r); menu({ s.left, s.bottom }); }, { .radius = 13, .filled = true, .iconSize = 15 });
        b.name = L"Widget options";
        ui.line(r.r - 12, r.b - 6, r.r - 6, r.b - 12, theme().dim, 1.5f);
    }
    void menu(POINT p) {
        auto inst = instance;
        bool has = !view->widget->package.manifest.settings.empty();
        showMenu({ { L"Configure", "settings", [inst] { Widgets::get().configure(inst); }, has }, { L"Add more widgets", "plus", [] { openSettings("widgets"); } }, MenuItem::separator(),
                   { L"Remove from desktop", "minus", [inst] { Widgets::get().removePlaced(inst); } } }, p, false, nullptr);
    }
    void onSize() override { if (glass) { RectF r = client().inset(kShade); glass->setRect({ r.l * scale, r.t * scale, r.r * scale, r.b * scale }, false); } }
    void hoverTo(bool on) { if (on != hoverFrame) { hoverFrame = on; invalidate(); } }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        switch (m) {
        case WM_WINDOWPOSCHANGING: reinterpret_cast<WINDOWPOS*>(l)->hwndInsertAfter = raised ? HWND_TOPMOST : HWND_BOTTOM; return {};
        case WM_NCHITTEST: { // empty areas move the widget and its corner resizes it
            POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            ScreenToClient(hwnd, &p);
            float x = p.x / scale, y = p.y / scale;
            RectF r = client().inset(kShade);
            if (!r.contains(x, y)) return HTTRANSPARENT;
            if (at(x, y)) return HTCLIENT;
            return x > r.r - 18 && y > r.b - 18 ? HTBOTTOMRIGHT : HTCAPTION;
        }
        case WM_NCMOUSEMOVE:
            hoverTo(true);
            if (!tracking) { TRACKMOUSEEVENT t{ sizeof t, TME_LEAVE | TME_NONCLIENT, hwnd, 0 }; TrackMouseEvent(&t); tracking = true; }
            return {};
        case WM_NCMOUSELEAVE: {
            tracking = false;
            POINT p; GetCursorPos(&p);
            RECT r; GetWindowRect(hwnd, &r);
            if (!PtInRect(&r, p)) hoverTo(false);
            return {};
        }
        case WM_NCRBUTTONUP: menu({ GET_X_LPARAM(l), GET_Y_LPARAM(l) }); return 0;
        case WM_NCLBUTTONDBLCLK: return 0;
        case WM_GETMINMAXINFO: {
            auto& mf = view->widget->package.manifest;
            auto* mm = reinterpret_cast<MINMAXINFO*>(l);
            mm->ptMinTrackSize = { px(mf.minWidth + 2 * kShade), px(mf.minHeight + 2 * kShade) };
            mm->ptMaxTrackSize = { px(mf.maxWidth + 2 * kShade), px(mf.maxHeight + 2 * kShade) };
            return 0;
        }
        case WM_EXITSIZEMOVE: Widgets::get().savePlaced(); return 0;
        }
        return {};
    }
    void onLeave() override { POINT p; GetCursorPos(&p); RECT r; GetWindowRect(hwnd, &r); if (!PtInRect(&r, p)) hoverTo(false); }
    Json save() const {
        RECT r;
        GetWindowRect(hwnd, &r);
        Json j = Json::object();
        j.set("instance", instance).set("id", id).set("x", static_cast<int>(r.left)).set("y", static_cast<int>(r.top));
        j.set("w", static_cast<int>(std::lround((r.right - r.left) / scale - 2 * kShade))).set("h", static_cast<int>(std::lround((r.bottom - r.top) / scale - 2 * kShade)));
        j.set("settings", view->settings.isObject() ? view->settings : Json::object());
        return j;
    }
};

struct Widgets::Configure : Window {
    std::string instance;
    WidgetRenderer* view = nullptr;
    std::map<std::string, EditState> edits;

    Json current(const widget::Setting& s) const { auto* v = view->settings.find(s.id); return v ? *v : s.fallback; }
    void store(const std::string& id, Json v) {
        if (!view->settings.isObject()) view->settings = Json::object();
        view->settings.set(id, std::move(v));
        Widgets::get().savePlaced();
        for (auto& p : Widgets::get().placed_) if (p->instance == instance) p->invalidate();
        // The island uses the settings of the widget that was configured last.
        Json all = Settings::get()["widgetModules"];
        if (!all.isObject()) all = Json::object();
        all.set(view->widget->package.manifest.id, view->settings);
        Settings::get().set("widgetModules", std::move(all));
        Shell::get().island.reloadModules();
        invalidate();
    }
    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = client().inset(kShade + 18);
        RectF head = r.takeTop(30, 10);
        ui.button("close", head.takeRight(30), "close", L"", [] { post([] { Widgets::get().configure_.reset(); }); }, { .iconSize = 15 }).name = L"Close";
        ui.label(widen(view->widget->package.manifest.name), head, { 16, 650 });
        for (auto& s : view->widget->package.manifest.settings) {
            auto title = widen(s.title);
            auto v = current(s);
            if (s.type == "toggle") { ui.toggle(s.id, r.takeTop(34, 10), title, v.boolean(), [this, sid = s.id, on = v.boolean()] { store(sid, !on); }); continue; }
            ui.label(title, r.takeTop(18, 4), { 12 }, t.dim);
            if (s.type == "text") {
                auto it = edits.find(s.id);
                if (it == edits.end()) { it = edits.emplace(s.id, EditState{}).first; it->second.set(widen(v.string())); }
                ui.edit(s.id, r.takeTop(34, 12), title, it->second, L"", [this, sid = s.id] { store(sid, narrow(edits[sid].text.substr(0, 200))); });
            } else if (s.type == "number") {
                RectF row = r.takeTop(28, 12);
                ui.text(format(L"%.0f", v.number()), row.takeRight(44), t.text, { .size = 13, .align = Align::End, .numeric = true });
                ui.slider(s.id, row, title, static_cast<float>(v.number()), static_cast<float>(s.min), static_cast<float>(s.max), [this, sid = s.id](float f) { store(sid, std::round(f)); });
            } else {
                RectF row = r.takeTop(32, 12);
                float w = (row.w() - 6 * (s.options.size() - 1)) / s.options.size();
                for (auto& o : s.options) {
                    bool on = v.string() == o;
                    auto& c = ui.button(s.id + "=" + o, row.takeLeft(w, 6), "", widen(o), [this, sid = s.id, o] { store(sid, o); }, { .filled = !on, .primary = on, .text = 12 });
                    c.value = on ? L"Selected" : L"";
                }
            }
        }
    }
    bool onKey(int vk, bool, bool, bool) override { if (vk != VK_ESCAPE) return false; post([] { Widgets::get().configure_.reset(); }); return true; }
};

void Widgets::start() {
    if (!Settings::get()["widgets"].items().empty()) { if (!loaded_) reload(); openPlaced(); }
    Apps::get().geometryChanged.add([this] { visibilityChanged(); });
}
void Widgets::stop() { configure_.reset(); placed_.clear(); }
void Widgets::visibilityChanged() {
    if (placed_.empty()) return;
    for (auto& p : placed_) p->updateVisibility();
    followDesktop();
    // "Show desktop" animates, and nothing announces when it has settled.
    settle_.start(350, [this] { followDesktop(); settle_.start(900, [this] { followDesktop(); }, false); }, false);
}

// "Show desktop" puts the desktop itself in front of every ordinary window, widgets included.
// While it is in front, widgets are lifted over it, and they go back once an app is used.
void Widgets::followDesktop() {
    auto isDesktop = [](HWND h) { return h && (FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr || h == GetShellWindow()); };
    HWND front = GetForegroundWindow();
    wchar_t c[32] = {};
    GetClassNameW(front, c, 32);
    bool desktop = isDesktop(front) || !wcscmp(c, L"WorkerW") || !wcscmp(c, L"Progman");
    DWORD pid = 0;
    GetWindowThreadProcessId(front, &pid);
    bool app = !desktop && pid != GetCurrentProcessId() && isAppWindow(front) && !IsIconic(front);
    for (auto& p : placed_) {
        if (p->raised) { if (app) p->raise(false); continue; }
        if (app) continue; // helper windows of Explorer can hold the focus while the desktop is shown
        // With the desktop in front and no window in the way, lifting early costs nothing, and "Show
        // desktop" can then come without any event of its own.
        if (desktop && !p->overlapped()) { p->raise(true); continue; }
        for (HWND h = GetTopWindow(nullptr); h && h != p->hwnd; h = GetWindow(h, GW_HWNDNEXT)) if (IsWindowVisible(h) && isDesktop(h)) { p->raise(true); break; }
    }
}

void Widgets::openPlaced() {
    configure_.reset();
    placed_.clear();
    for (auto& j : Settings::get()["widgets"].items()) {
        auto w = find(j["id"].string());
        if (!w) { log(L"placed widget %S is not installed", j["id"].string().c_str()); continue; }
        try { auto p = std::make_unique<Placed>(); p->build(j, w); placed_.push_back(std::move(p)); }
        catch (const winrt::hresult_error& e) { log(L"widget window failed: %08X", static_cast<unsigned>(e.code())); }
    }
}

void Widgets::savePlaced() {
    Json a = Json::array();
    std::set<std::string> open;
    for (auto& p : placed_) { a.push(p->save()); open.insert(p->instance); }
    for (auto& j : Settings::get()["widgets"].items()) if (!open.count(j["instance"].string())) a.push(j); // kept until its package returns
    Settings::get().set("widgets", std::move(a));
}

void Widgets::place(const std::string& id) {
    if (!loaded_) reload();
    auto w = find(id);
    if (!w) return;
    RECT work = monitorRect(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), true);
    float k = monitorScale(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    int n = static_cast<int>(placed_.size());
    Json j = Json::object();
    j.set("instance", std::to_string(GetTickCount64()) + "-" + std::to_string(n)).set("id", id);
    int width = static_cast<int>((w->package.manifest.width + 2 * kShade) * k);
    int height = static_cast<int>((w->package.manifest.height + 2 * kShade) * k), step = static_cast<int>(20 * k), shade = static_cast<int>(kShade * k);
    POINT at{ work.right - width, work.top };
    // The first free place, from the top right corner down and then to the left.
    for (LONG x = at.x, found = 0; x >= work.left && !found; x -= step) for (LONG y = work.top; y + height <= work.bottom && !found; y += step) {
        RECT want{ x + shade, y + shade, x + width - shade, y + height - shade }, other, both;
        found = std::none_of(placed_.begin(), placed_.end(), [&](auto& p) { GetWindowRect(p->hwnd, &other); InflateRect(&other, -shade / 2, -shade / 2); return IntersectRect(&both, &want, &other) != 0; });
        if (found) at = { x, y };
    }
    j.set("x", static_cast<int>(at.x)).set("y", static_cast<int>(at.y)).set("settings", Json::object());
    auto p = std::make_unique<Placed>();
    p->build(j, w);
    placed_.push_back(std::move(p));
    savePlaced();
}

void Widgets::removePlaced(const std::string& instance) {
    Json a = Json::array();
    for (auto& j : Settings::get()["widgets"].items()) if (j["instance"].string() != instance) a.push(j);
    configure_.reset();
    placed_.erase(std::remove_if(placed_.begin(), placed_.end(), [&](auto& p) { return p->instance == instance; }), placed_.end());
    Settings::get().set("widgets", std::move(a));
}

void Widgets::configure(const std::string& instance) {
    for (auto& p : placed_) if (p->instance == instance) {
        float h = 2 * (kShade + 18) + 40;
        for (auto& s : p->view->widget->package.manifest.settings) h += s.type == "toggle" ? 44 : s.type == "text" ? 68 : s.type == "number" ? 62 : 66;
        RECT r = p->toScreen(p->client()), work = monitorRect(MonitorFromWindow(p->hwnd, MONITOR_DEFAULTTONEAREST), true);
        int w = p->px(320 + 2 * kShade), H = p->px(h);
        int x = std::clamp<int>(r.left - w > work.left ? r.left - w : r.right, work.left, work.right - w), y = std::clamp<int>(r.top, work.top, std::max<int>(work.top, work.bottom - H));
        configure_ = std::make_unique<Configure>();
        configure_->instance = instance;
        configure_->view = p->view.get();
        configure_->create({ .title = L"Configure widget", .topmost = true }, { x, y, x + w, y + H });
        configure_->addGlass(Glass::Kind::Frosted, 18, configure_->client().inset(kShade));
        configure_->show(true);
        return;
    }
}


} // namespace vt
