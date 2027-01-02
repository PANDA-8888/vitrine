#include "shell.h"
#include "snapper.h"
#include "widgets.h"
#include "../guard/recover.h"
#include "../version.h"

namespace vt {

namespace {

constexpr wchar_t kRun[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

struct SettingsWindow;
std::unique_ptr<SettingsWindow> g_settings;
void closeSettings();

std::wstring windowsVersion() {
    OSVERSIONINFOW v{ sizeof v };
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) f(&v);
    DWORD ubr = 0, n = sizeof ubr;
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD, nullptr, &ubr, &n);
    return format(L"Windows build %lu.%lu, %s", v.dwBuildNumber, ubr, recover::edition().name.c_str());
}

std::wstring pickFile(HWND owner, bool save, const std::wstring& name) {
    winrt::com_ptr<IFileDialog> d;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileDialog), d.put_void()))) return {};
    COMDLG_FILTERSPEC f[] = { { L"Vitrine widget", L"*.vwidget" } };
    d->SetFileTypes(1, f);
    d->SetDefaultExtension(L"vwidget");
    if (!name.empty()) d->SetFileName(name.c_str());
    winrt::com_ptr<IShellItem> item;
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(d->Show(owner)) && SUCCEEDED(d->GetResult(item.put())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

std::wstring pickFolder(HWND owner) {
    winrt::com_ptr<IFileDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileDialog), d.put_void()))) return {};
    FILEOPENDIALOGOPTIONS o;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS);
    winrt::com_ptr<IShellItem> item;
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(d->Show(owner)) && SUCCEEDED(d->GetResult(item.put())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

struct SettingsWindow : Window {
    std::string page = "general";
    std::wstring notice;
    bool bad = false;
    float scroll = 0, shownScroll = 0, contentHeight = 0;
    Glide glide;
    static constexpr float kShade = 30, kNav = 212, kHead = 52;

    void say(std::wstring s, bool isError = false) { notice = std::move(s); bad = isError; invalidate(); }
    RectF body() const { return client().inset(kShade); }

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = body();
        RectF nav = r.takeLeft(kNav);
        struct Page { const char* id; const char* icon; const wchar_t* title; uint32_t colour; };
        static const Page pages[] = { { "general", "settings", L"General", 0x8E8E93 }, { "dock", "desktop", L"Desktop & Dock", 0x1C1C1E }, { "island", "timer", L"Notch", 0x000000 }, { "windows", "window", L"Window Snapping", 0x0A78FF },
            { "widgets", "widget", L"Widgets", 0xFF9F0A }, { "recovery", "restart", L"Recovery", 0x34C759 }, { "about", "info", L"About", 0x8E8E93 } };
        // The page lies on a solid sheet next to the glass of the sidebar.
        ui.clip({ r.l, r.t - 30, r.r + 30, r.b + 30 });
        ui.fillRound({ r.l - 40, r.t, r.r, r.b }, kCorner, alpha(t.surface, t.highContrast || t.reducedTransparency ? 1 : .93f));
        ui.unclip();
        ui.fill(RectF::xywh(r.l, r.t + 1, 1, r.h() - 2), t.stroke);
        nav = nav.inset(10, 0);
        nav.t += 16;
        for (auto& p : pages) {
            RectF b = nav.takeTop(32, 2);
            bool on = page == p.id;
            std::string id = std::string("page:") + p.id;
            if (on) ui.fillRound(b, 7, t.accent); else if (ui.hot(id)) ui.fillRound(b, 7, t.fill);
            RectF in = b.inset(8, 0), tile = RectF::xywh(in.l, b.cy() - 11, 22, 22);
            if (t.highContrast) ui.icon(p.icon, tile.inset(2), on ? t.onAccent : t.text);
            else { ui.squircle(tile, mix(rgb(p.colour), rgb(0xFFFFFF), .18f), rgb(p.colour)); ui.icon(p.icon, tile.inset(4), rgb(0xFFFFFF), 2.2f); }
            in.l += 31;
            ui.text(p.title, in, on ? t.onAccent : t.text, { 13, 450 });
            if (ui.focused(id)) ui.focusRing(b, 7);
            Control c;
            c.id = id; c.r = b; c.role = Role::Tab; c.name = p.title; c.selected = on;
            c.click = [this, pid = std::string(p.id)] { page = pid; scroll = shownScroll = 0; notice.clear(); invalidate(); };
            ui.add(std::move(c));
        }
        RectF head = r.takeTop(kHead), corner = { head.l, head.t + 6, head.r - 6, head.t + 38 };
        ui.windowButtons(corner, false, "close");
        head.l += 24;
        for (auto& p : pages) if (page == p.id) ui.label(p.title, head, { 16, 700 });
        r = r.inset(24, 0);
        r.b -= 16;
        if (!notice.empty()) {
            RectF n = r.takeTop(40, 12);
            sheet(ui, n);
            ui.icon(bad ? "info" : "check", RectF::xywh(n.l + 12, n.cy() - 9, 18, 18), bad ? t.bad : t.good, 2.2f);
            ui.label(notice, { n.l + 40, n.t, n.r - 10, n.b }, { .size = 12, .wrap = true });
        }
        if (shownScroll != scroll || glide.moving) { glide.value = shownScroll; if (glide.step(scroll, 300)) nextFrame(); shownScroll = glide.value; }
        ui.clip({ r.l - 4, r.t - 2, r.r + 4, r.b });
        size_t from = controls().size();
        RectF p = r.offset(0, -shownScroll);
        float top = p.t;
        if (page == "general") general(ui, p);
        else if (page == "dock") dock(ui, p);
        else if (page == "island") island(ui, p);
        else if (page == "windows") snapping(ui, p);
        else if (page == "widgets") widgets(ui, p);
        else if (page == "recovery") recovery(ui, p);
        else about(ui, p);
        contentHeight = p.t - top;
        ui.unclip();
        clipControls(from, r);
        viewHeight = r.h();
        if (contentHeight > viewHeight + 1) {
            float h = std::max(30.f, r.h() * r.h() / contentHeight), y = r.t + (r.h() - h) * shownScroll / (contentHeight - r.h());
            ui.fillRound(RectF::xywh(r.r + 13, y, 6, h), 3, t.fillPress);
        }
    }
    static constexpr float kCorner = 16;
    float viewHeight = 0;
    void clipControls(size_t from, RectF r) {
        auto& all = const_cast<std::vector<Control>&>(controls());
        for (size_t i = from; i < all.size(); ++i) { all[i].r.t = std::clamp(all[i].r.t, r.t, r.b); all[i].r.b = std::clamp(all[i].r.b, r.t, r.b); }
    }
    void onWheel(float n, float, float) override { scroll = std::clamp(scroll - n * 80, 0.f, std::max(0.f, contentHeight - viewHeight)); invalidate(); }

    // ---- Groups of rows, with a line between them -----------------------------------------

    void sheet(Ui& ui, const RectF& r) {
        auto& t = theme();
        ui.fillRound(r, 10, t.highContrast ? t.surface : t.dark ? rgb(0xFFFFFF, .055f) : rgb(0xFFFFFF));
        ui.strokeRound(r, 10, t.highContrast ? t.stroke : alpha(t.stroke, .7f));
    }
    struct Group { RectF left; bool first = true; };
    Group group(Ui& ui, RectF& p, float height) { RectF g = p.takeTop(height, 18); sheet(ui, g); return { g }; }
    RectF row(Ui& ui, Group& g, float height) {
        RectF r = g.left.takeTop(height).inset(14, 0);
        if (!g.first) ui.fill(RectF::xywh(r.l, r.t, r.w(), 1), alpha(theme().stroke, .8f));
        g.first = false;
        return r;
    }
    void header(Ui& ui, RectF& p, const wchar_t* s) { ui.label(s, p.takeTop(20, 7).inset(4, 0), { 13, 650 }); }
    void note(Ui& ui, RectF& p, std::wstring_view s, float h) { ui.label(s, p.takeTop(h, 12).inset(4, 0), { .size = 12, .wrap = true, .vertical = Align::Start }, theme().dim); }

    static constexpr float kFlag = 54, kPick = 46;
    void toggleRow(Ui& ui, Group& g, const std::string& id, const wchar_t* title, const wchar_t* detail, bool on, std::function<void()> click) {
        RectF r = row(ui, g, kFlag), words = r;
        words.r -= 56;
        words = words.inset(0, 9);
        ui.text(title, words.takeTop(18), theme().text, { 13, 450 });
        ui.text(detail, words, theme().dim, { .size = 11.5f });
        ui.toggle(id, RectF{ r.r - 60, r.t, r.r, r.b }, title, on, std::move(click)).r = r;
    }
    void flag(Ui& ui, Group& g, const char* key, const wchar_t* title, const wchar_t* detail, bool fallback, std::function<void()> then = {}) {
        bool on = Settings::get().flag(key, fallback);
        toggleRow(ui, g, key, title, detail, on, [this, key = std::string(key), on, then] { Settings::get().set(key, !on); if (then) then(); invalidate(); });
    }
    void choice(Ui& ui, Group& g, const wchar_t* title, const std::string& current, const std::vector<std::pair<std::string, std::wstring>>& options, std::function<void(const std::string&)> set) {
        RectF r = row(ui, g, kPick);
        float w = std::min(r.w() - 110, options.size() * 88.f);
        ui.segments(narrow(title), RectF::xywh(r.r - w, r.cy() - 13, w, 26), options, current, [this, set](const std::string& v) { set(v); invalidate(); });
        ui.label(title, { r.l, r.t, r.r - w - 8, r.b }, { 13, 450 });
    }
    void empty(Ui& ui, RectF& p, const wchar_t* s) { auto g = group(ui, p, kPick); ui.label(s, row(ui, g, kPick), { .size = 13, .align = Align::Center }, theme().dim); }

    void general(Ui& ui, RectF& p) {
        auto look = group(ui, p, 3 * kPick);
        choice(ui, look, L"Appearance", Settings::get()["appearance"].string("auto"), { { "auto", L"Windows" }, { "light", L"Light" }, { "dark", L"Dark" } },
               [](const std::string& v) { Settings::get().set("appearance", v); refreshTheme(); });
        choice(ui, look, L"Accent", Settings::get()["accent"].string("blue"), { { "blue", L"Blue" }, { "windows", L"Windows" } },
               [](const std::string& v) { Settings::get().set("accent", v); refreshTheme(); });
        choice(ui, look, L"Panels", Settings::get()["panels"].string("glass"), { { "glass", L"Glass" }, { "solid", L"Solid" }, { "auto", L"Windows" } },
               [](const std::string& v) { Settings::get().set("panels", v); Shell::get().applyTransparency(); refreshTheme(); });
        if (!theme().liveBackdrop && !theme().highContrast && !theme().reducedTransparency) { p.t -= 8; note(ui, p, Gfx::get().software ? L"This PC draws without a graphics card, so glass shows your blurred wallpaper instead of the windows behind it." : L"Windows’ transparency effects were turned off, so glass shows your blurred wallpaper instead of the windows behind it.", 34); }
        else if (!theme().reducedTransparency) { p.t -= 8; note(ui, p, L"Glass turns on Windows’ transparency effects. If they were off, they go back off when you quit.", 20); }
        bool start = startsAtSignIn();
        auto run = group(ui, p, 4 * kFlag);
        toggleRow(ui, run, "startup", L"Open at sign-in", L"Runs alongside Explorer. Task Manager can turn it off too.", start, [this, start] { setStartsAtSignIn(!start); invalidate(); });
        flag(ui, run, "hideTaskbar", L"Hide the Windows taskbar", L"It comes back when this is closed, also after a crash.", true, [] { Shell::get().applySettings(); });
        flag(ui, run, "reduceMotion", L"Reduce motion", L"Changes appear at once instead of moving.", false, [] { refreshTheme(); });
        flag(ui, run, "followMotion", L"Follow Windows’ animation setting", L"No movement here either while Animation effects are off in Windows.", false, [] { refreshTheme(); });
        header(ui, p, L"Keyboard shortcuts");
        auto& sh = Shell::get();
        const std::pair<const wchar_t*, const wchar_t*> keys[] = { { L"Start", sh.startOnS ? L"Ctrl+Alt+S" : L"Ctrl+Alt+Space" }, { L"Notch", L"Ctrl+Alt+I" }, { L"Dock", L"Ctrl+Alt+D" }, { L"Menu bar", L"Ctrl+Alt+M" }, { L"Files", L"Ctrl+Alt+F" } };
        auto g = group(ui, p, 5 * 34.f);
        for (auto& [name, k] : keys) { RectF r = row(ui, g, 34); ui.label(k, r.takeRight(150), { .size = 13, .align = Align::End }, theme().dim); ui.label(name, r, { 13, 450 }); }
        if (!sh.takenKeys.empty()) { p.t -= 8; note(ui, p, L"Another app already uses the shortcut for: " + sh.takenKeys + L".", 20); }
    }
    void dock(Ui& ui, RectF& p) {
        auto again = [] { auto& s = Shell::get(); s.dock.layout(); s.bar.layout(); Edges::get().update(); };
        header(ui, p, L"Dock");
        auto g = group(ui, p, kPick + 2 * kFlag);
        choice(ui, g, L"Hide the dock", Settings::get()["dockMode"].string("hide"), { { "hide", L"Always" }, { "auto", L"Full screen" }, { "always", L"Never" } }, [again](const std::string& v) { Settings::get().set("dockMode", v); again(); });
        flag(ui, g, "magnify", L"Magnification", L"Icons grow under the pointer.", true);
        flag(ui, g, "plates", L"Even icon shapes", L"Every app icon sits on a plate of the same shape.", true, [] { Shell::get().dock.onDpi(); });
        p.t -= 8;
        note(ui, p, L"A hidden dock rises when the pointer rests at the bottom edge. Drag icons to reorder them, or use Alt+Shift+Left and Right.", 34);
        header(ui, p, L"Menu bar and notch");
        auto b = group(ui, p, kPick);
        choice(ui, b, L"Hide the menu bar", Settings::get()["barMode"].string("auto"), { { "auto", L"Full screen" }, { "hide", L"Always" }, { "always", L"Never" } }, [again](const std::string& v) { Settings::get().set("barMode", v); again(); });
        p.t -= 8;
        note(ui, p, L"Full screen includes maximized windows. The bar returns when the pointer rests at the top edge.", 20);
        header(ui, p, L"Apps hidden from the dock");
        auto hidden = Settings::get()["hidden"].items();
        if (hidden.empty()) { empty(ui, p, L"None"); return; }
        auto h = group(ui, p, hidden.size() * 42.f);
        for (auto& x : hidden) {
            RectF r = row(ui, h, 42);
            auto key = widen(x.string());
            auto& btn = ui.button("show:" + x.string(), RectF::xywh(r.r - 64, r.cy() - 13, 64, 26), "", L"Show", [this, key] { Shell::get().dock.setHidden(key, false); invalidate(); }, { .filled = true, .text = 12 });
            auto name = Apps::get().displayName(key);
            btn.name = L"Show " + name;
            ui.label(name, r, { 13, 450 });
        }
    }
    void island(Ui& ui, RectF& p) {
        auto ids = Island::chosen();
        auto all = Shell::get().island.available();
        auto titleOf = [&](const std::string& id) { for (auto& [a, t] : all) if (a == id) return t; return widen(id); };
        header(ui, p, L"Pages in the notch");
        if (ids.empty()) empty(ui, p, L"None");
        else {
            auto g = group(ui, p, ids.size() * 42.f);
            for (size_t i = 0; i < ids.size(); ++i) {
                RectF in = row(ui, g, 42);
                auto name = titleOf(ids[i]);
                in = in.inset(0, 7);
                auto swap = [this, ids](size_t a, size_t b) { auto v = ids; std::swap(v[a], v[b]); Island::choose(v); invalidate(); };
                ui.button("rm:" + ids[i], in.takeRight(28, 2), "minus", L"", [this, ids, i] { auto v = ids; v.erase(v.begin() + static_cast<std::ptrdiff_t>(i)); Island::choose(v); invalidate(); }, { .iconSize = 15 }).name = L"Remove " + name;
                if (i + 1 < ids.size()) ui.button("dn:" + ids[i], in.takeRight(28, 2), "down", L"", [swap, i] { swap(i, i + 1); }, { .iconSize = 15 }).name = L"Move " + name + L" down"; else in.takeRight(28, 2);
                if (i > 0) ui.button("up:" + ids[i], in.takeRight(28, 2), "up", L"", [swap, i] { swap(i, i - 1); }, { .iconSize = 15 }).name = L"Move " + name + L" up";
                ui.label(name, in, { 13, 450 });
            }
        }
        RectF line;
        for (auto& [id, title] : all) if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
            float w = Gfx::get().measure(title, { 12, 500 }) + 46;
            if (line.w() < w) line = p.takeTop(28, 8);
            ui.button("add:" + id, line.takeLeft(w, 6), "plus", title, [this, ids, id = id] { auto v = ids; v.push_back(id); Island::choose(v); invalidate(); }, { .filled = true, .iconSize = 13, .text = 12 }).name = L"Add " + title;
        }
        if (line.h() > 0) p.t += 12;
        std::vector<std::pair<std::string, std::wstring>> options = { { "auto", L"Automatic" }, { "none", L"Nothing" } };
        for (auto& id : ids) if (options.size() < 5) options.push_back({ id, titleOf(id) });
        auto g = group(ui, p, kPick);
        choice(ui, g, L"At rest", Settings::get()["islandCompact"].string("auto"), options, [](const std::string& v) { Settings::get().set("islandCompact", v); Shell::get().island.reloadModules(); });
        p.t -= 8;
        note(ui, p, L"Automatic shows playing media first, then a running timer. Otherwise the notch is plain black.", 20);
    }
    void snapping(Ui& ui, RectF& p) {
        auto g = group(ui, p, kFlag + kPick);
        flag(ui, g, "snapTargets", L"Show targets while dragging windows", L"Drop a window on one to place it. Win+Arrow keys keep working.", true,
             [] { auto& s = Snapper::get(); if (Settings::get().flag("snapTargets", true)) s.start(); else s.stop(); });
        float gap = static_cast<float>(Settings::get()["snapGap"].number(8));
        RectF r = row(ui, g, kPick);
        ui.label(format(L"%.0f px", gap), r.takeRight(44), { .size = 13, .align = Align::End, .numeric = true }, theme().dim);
        ui.slider("gap", r.takeRight(200), L"Space between windows", gap, 0, 24, [this](float v) { Settings::get().set("snapGap", static_cast<double>(std::round(v))); invalidate(); });
        ui.label(L"Space between windows", r, { 13, 450 });
        p.t -= 8;
        note(ui, p, L"While targets are on, Windows’ own docking at the screen edges is paused.", 20);
    }
    void widgets(Ui& ui, RectF& p) {
        auto& w = Widgets::get();
        RectF line = p.takeTop(28, 16);
        ui.button("import", line.takeLeft(92, 6), "", L"Import…", [this] { auto f = pickFile(hwnd, false, L""); if (!f.empty()) { auto e = w_import(f); say(e.empty() ? L"The widget was installed." : e, !e.empty()); } }, { .primary = true, .text = 12.5f });
        ui.button("importfolder", line.takeLeft(124, 6), "", L"Import Folder…", [this] { auto f = pickFolder(hwnd); if (!f.empty()) { auto e = w_import(f); say(e.empty() ? L"The widget was installed." : e, !e.empty()); } }, { .filled = true, .text = 12.5f });
        ui.button("create", line.takeLeft(124, 6), "", L"Make Your Own", [this] {
            std::wstring folder, e = Widgets::get().createFromExample(folder);
            if (e.empty()) { Shell::get().openFiles(L"\"" + folder + L"\""); say(L"A copy of the example is open in Files. Edit it, then choose Import Folder."); } else say(e, true);
        }, { .filled = true, .text = 12.5f });
        if (w.library().empty()) empty(ui, p, L"No widgets are installed");
        else {
            auto g = group(ui, p, w.library().size() * 64.f);
            for (auto& x : w.library()) {
                auto& m = x->package.manifest;
                RectF in = row(ui, g, 64);
                auto id = m.id;
                auto name = widen(m.name);
                auto& more = ui.button("more:" + id, RectF::xywh(in.r - 28, in.cy() - 14, 28, 28), "more", L"", [this, id, builtIn = x->builtIn, name] {
                    RECT b = toScreen(Window::find("more:" + id)->r);
                    showMenu({ { L"Export…", "", [this, id, name] { auto f = pickFile(hwnd, true, name); if (!f.empty()) { auto e = Widgets::get().exportTo(id, f); say(e.empty() ? L"Saved as " + f : e, !e.empty()); } } },
                               { L"Uninstall", "", [this, id] { Widgets::get().uninstall(id); say(L"The widget was removed."); }, !builtIn } }, { b.left, b.bottom }, false, hwnd, ring);
                }, { .iconSize = 16 });
                more.name = L"More for " + name;
                in.r -= 36;
                auto& add = ui.button("place:" + id, RectF::xywh(in.r - 104, in.cy() - 13, 104, 26), "", L"Add to Desktop", [this, id] { Widgets::get().place(id); invalidate(); }, { .filled = true, .text = 12 });
                add.name = L"Add " + name + L" to the desktop";
                in.r -= 114;
                in = in.inset(0, 8);
                ui.label(name, in.takeTop(18), { 13, 550 });
                ui.label(widen(m.description), in, { .size = 11.5f, .wrap = true, .lines = 2, .vertical = Align::Start }, theme().dim);
            }
        }
        auto& placed = Settings::get()["widgets"].items();
        if (placed.empty()) return;
        header(ui, p, L"On the desktop");
        auto g = group(ui, p, placed.size() * 42.f);
        for (auto& j : placed) {
            RectF in = row(ui, g, 42).inset(0, 7);
            auto inst = j["instance"].string();
            auto ref = w.find(j["id"].string());
            auto name = ref ? widen(ref->package.manifest.name) : widen(j["id"].string());
            ui.button("rmw:" + inst, in.takeRight(28, 4), "minus", L"", [this, inst] { Widgets::get().removePlaced(inst); invalidate(); }, { .iconSize = 15 }).name = L"Remove " + name;
            if (ref && !ref->package.manifest.settings.empty()) ui.button("cfg:" + inst, in.takeRight(28, 4), "settings", L"", [inst] { Widgets::get().configure(inst); }, { .iconSize = 15 }).name = L"Configure " + name;
            ui.label(name, in, { 13, 450 });
        }
    }
    static std::wstring w_import(const std::wstring& f) { return Widgets::get().import(f); }
    void recovery(Ui& ui, RectF& p) {
        auto ed = recover::edition();
        bool on = recover::isOurShell(recover::policyShell());
        note(ui, p, L"The desktop normally runs on top of Explorer, and that is the recommended way to use it.", 20);
        header(ui, p, L"Replace Explorer at sign-in (experimental)");
        note(ui, p, ed.supported ? L"Windows starts this desktop instead of Explorer for your account, through the Custom User Interface policy. Notification icons, toast notifications and startup apps that need Explorer are not available in this mode. If it fails to start, Explorer opens by itself."
                                 : L"This Windows edition (" + ed.name + L") does not support the Custom User Interface policy. It needs Pro, Enterprise or Education.", 66);
        if (ed.supported || on) ui.button("shell", p.takeTop(34, 18).takeLeft(230), on ? "restart" : "lock", on ? L"Go back to Explorer" : L"Turn on sign-in replacement", [this, on] {
            auto guard = moduleFolder() + L"\\VitrineGuard.exe";
            SHELLEXECUTEINFOW e{ sizeof e };
            e.fMask = SEE_MASK_NOCLOSEPROCESS;
            e.lpFile = guard.c_str();
            e.lpParameters = on ? L"--disable-shell" : L"--enable-shell";
            if (!ShellExecuteExW(&e) || !e.hProcess) { say(L"The recovery tool could not be started.", true); return; }
            background([p = e.hProcess, on] {
                WaitForSingleObject(p, INFINITE);
                DWORD code = 1;
                GetExitCodeProcess(p, &code);
                CloseHandle(p);
                post([code, on] { if (g_settings) g_settings->say(code ? L"The setting was not changed." : on ? L"Explorer will start at your next sign-in." : L"Explorer will be replaced at your next sign-in.", code != 0); });
            });
        }, { .filled = true });
        header(ui, p, L"If something goes wrong");
        note(ui, p, L"Hold Shift while signing in to skip this desktop once. Or press Ctrl+Shift+Esc, choose Run new task, and enter the path below. It closes this desktop, restores the taskbar and starts Explorer.", 50);
        RectF box = p.takeTop(34, 10);
        sheet(ui, box);
        ui.label(L"\"" + moduleFolder() + L"\\VitrineGuard.exe\" --restore", box.inset(12, 0), { 12 });
        ui.button("restore", p.takeTop(34, 8).takeLeft(190), "restart", L"Restore Explorer now", [] { ShellExecuteW(nullptr, L"open", (moduleFolder() + L"\\VitrineGuard.exe").c_str(), L"--restore", nullptr, SW_SHOWNORMAL); }, { .filled = true });
    }
    void about(Ui& ui, RectF& p) {
        RectF top = p.takeTop(118, 14);
        ui.windowsMark(RectF::xywh(top.cx() - 29, top.t + 6, 58, 58));
        ui.label(L"Windows Desktop", RectF{ top.l, top.t + 78, top.r, top.t + 102 }, { .size = 20, .weight = 700, .align = Align::Center });
        const std::pair<const wchar_t*, std::wstring> rows[] = { { L"Windows", windowsVersion() }, { L"Graphics", Gfx::get().software ? L"Software rendering" : L"Hardware accelerated" },
            { L"This program", L"Vitrine " VITRINE_VERSION_W L", open source, not made by Microsoft" }, { L"Typeface", L"Inter, SIL Open Font License" } };
        auto g = group(ui, p, 4 * 38.f);
        for (auto& [name, v] : rows) { RectF r = row(ui, g, 38); ui.label(name, r.takeLeft(110), { 13, 450 }); ui.label(v, r, { .size = 13, .align = Align::End }, theme().dim); }
        ui.button("log", p.takeTop(28).takeLeft(110), "", L"Open the Log", [] { ShellExecuteW(nullptr, L"open", (dataFolder() + L"\\vitrine.log").c_str(), nullptr, nullptr, SW_SHOWNORMAL); }, { .filled = true, .text = 12.5f });
    }
    bool onKey(int vk, bool, bool, bool) override { if (vk != VK_ESCAPE) return false; post([] { closeSettings(); }); return true; }
    void onDrop(const std::vector<std::wstring>& files) override { page = "widgets"; for (auto& f : files) { auto e = w_import(f); say(e.empty() ? L"The widget was installed." : e, !e.empty()); } }
    std::optional<LRESULT> onMessage(UINT m, WPARAM, LPARAM l) override {
        if (m == WM_CLOSE) { post([] { closeSettings(); }); return 0; }
        if (m == WM_SHOWWINDOW || m == WM_ACTIVATE || m == WM_SIZE) Apps::get().rescanSoon();
        if (m != WM_NCHITTEST) return {};
        POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(hwnd, &p);
        float y = p.y / scale;
        return y < kShade + kHead && !at(p.x / scale, y) ? HTCAPTION : HTCLIENT;
    }
};

// Window events skip our own process, so the dock is told that this window is gone.
void closeSettings() {
    if (!g_settings) return;
    auto& w = *g_settings;
    bool front = GetForegroundWindow() == w.hwnd;
    DragAcceptFiles(w.hwnd, FALSE);
    SetWindowLongW(w.hwnd, GWL_EXSTYLE, (GetWindowLongW(w.hwnd, GWL_EXSTYLE) & ~WS_EX_APPWINDOW) | WS_EX_TOOLWINDOW);
    fadeTo(w.root, 0, 160);
    if (motion()) springTo(w.root, L"Scale", Num3{ .95f, .95f, 1 }, 300, 1);
    retire(std::move(g_settings), ms(170));
    Apps::get().rescan();
    if (front && giveFocusBack) giveFocusBack();
}

} // namespace

void openSettings(const std::string& page, const std::wstring& notice, bool bad) {
    if (page == "widgets" && Widgets::get().library().empty()) Widgets::get().reload();
    if (!g_settings) {
        POINT c;
        GetCursorPos(&c);
        HMONITOR mon = MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST);
        RECT w = monitorRect(mon, true);
        float k = monitorScale(mon);
        int W = static_cast<int>((760 + 60) * k), H = static_cast<int>((560 + 60) * k), x = (w.left + w.right - W) / 2, y = std::max<int>(w.top, (w.top + w.bottom - H) / 2);
        g_settings = std::make_unique<SettingsWindow>();
        g_settings->create({ .title = L"Desktop Settings", .style = WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, .exStyle = WS_EX_APPWINDOW }, { x, y, x + W, y + H });
        g_settings->addGlass(Glass::Kind::Frosted, SettingsWindow::kCorner, g_settings->body());
        for (WPARAM which : { ICON_BIG, ICON_SMALL }) SendMessageW(g_settings->hwnd, WM_SETICON, which, reinterpret_cast<LPARAM>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(2), IMAGE_ICON, which == ICON_BIG ? 32 : 16, which == ICON_BIG ? 32 : 16, LR_SHARED)));
        if (motion()) {
            g_settings->root.CenterPoint({ W / 2.f, H / 2.f, 0 });
            g_settings->root.Scale({ .9f, .9f, 1 });
            g_settings->root.Opacity(0);
            springTo(g_settings->root, L"Scale", Num3{ 1, 1, 1 }, 400, .9f);
            fadeTo(g_settings->root, 1, 180);
        }
        DragAcceptFiles(g_settings->hwnd, TRUE);
    }
    g_settings->page = page;
    if (!notice.empty()) g_settings->say(notice, bad);
    g_settings->show(true);
}

bool startsAtSignIn() {
    wchar_t v[1024];
    DWORD n = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, kRun, L"Vitrine", RRF_RT_REG_SZ, nullptr, v, &n) == ERROR_SUCCESS;
}
void setStartsAtSignIn(bool on) {
    std::wstring v = L"\"" + moduleFolder() + L"\\Vitrine.exe\"";
    if (on) RegSetKeyValueW(HKEY_CURRENT_USER, kRun, L"Vitrine", REG_SZ, v.c_str(), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t)));
    else RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, L"Vitrine");
}

} // namespace vt
