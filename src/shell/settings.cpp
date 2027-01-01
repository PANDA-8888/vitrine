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
    float scroll = 0, contentHeight = 0;
    static constexpr float kShade = 30, kNav = 176;

    void say(std::wstring s, bool isError = false) { notice = std::move(s); bad = isError; invalidate(); }
    RectF body() const { return client().inset(kShade); }

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = body();
        RectF nav = r.takeLeft(kNav);
        ui.fill(RectF::xywh(nav.r, nav.t + 1, 1, nav.h() - 2), t.stroke);
        nav = nav.inset(12, 16);
        ui.label(L"Vitrine", nav.takeTop(30, 12).inset(8, 0), { 18, 700 });
        const std::tuple<const char*, const char*, const wchar_t*> pages[] = { { "general", "settings", L"General" }, { "dock", "desktop", L"Dock" }, { "island", "grid", L"Island" }, { "windows", "window", L"Snapping" },
            { "widgets", "widget", L"Widgets" }, { "recovery", "restart", L"Recovery" }, { "about", "info", L"About" } };
        for (auto& [id, icon, title] : pages) {
            RectF b = nav.takeTop(34, 3);
            bool on = page == id;
            if (on) ui.fillRound(b, 9, t.fillPress);
            auto& c = ui.button(std::string("page:") + id, b, icon, title, [this, id = std::string(id)] { page = id; scroll = 0; notice.clear(); invalidate(); }, { .align = Align::Start, .iconSize = 17, .text = 12.5f });
            c.role = Role::Tab;
            c.selected = on;
            if (on) ui.fillRound(RectF::xywh(b.l, b.cy() - 7, 3, 14), 1.5f, t.accent);
        }
        ui.button("close", RectF::xywh(r.r - 42, r.t + 10, 32, 32), "close", L"", [] { post([] { closeSettings(); Gfx::get().trim(); }); }, { .iconSize = 16 }).name = L"Close settings";
        r = r.inset(24, 16);
        for (auto& [id, icon, title] : pages) if (page == id) ui.label(title, r.takeTop(30, 10), { 19, 650 });
        if (!notice.empty()) {
            RectF n = r.takeTop(38, 10);
            ui.fillRound(n, 10, t.fill);
            ui.icon(bad ? "info" : "check", RectF::xywh(n.l + 10, n.cy() - 9, 18, 18), bad ? t.bad : t.good);
            ui.label(notice, { n.l + 36, n.t, n.r - 10, n.b }, { .size = 12, .wrap = true });
        }
        ui.clip(r);
        size_t from = controls().size();
        RectF p = r.offset(0, -scroll);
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
    }
    float viewHeight = 0;
    void clipControls(size_t from, RectF r) {
        auto& all = const_cast<std::vector<Control>&>(controls());
        for (size_t i = from; i < all.size(); ++i) { all[i].r.t = std::clamp(all[i].r.t, r.t, r.b); all[i].r.b = std::clamp(all[i].r.b, r.t, r.b); }
    }
    void onWheel(float n, float, float) override { scroll = std::clamp(scroll - n * 60, 0.f, std::max(0.f, contentHeight - viewHeight)); invalidate(); }

    void flag(Ui& ui, RectF& p, const char* key, const wchar_t* title, const wchar_t* detail, bool fallback, std::function<void()> then = {}) {
        bool on = Settings::get().flag(key, fallback);
        ui.toggle(key, p.takeTop(26), title, on, [this, key = std::string(key), on, then] { Settings::get().set(key, !on); if (then) then(); invalidate(); });
        ui.text(detail, [&] { RectF d = p.takeTop(34, 8); d.r -= 60; return d; }(), theme().dim, { .size = 11.5f, .wrap = true, .vertical = Align::Start });
    }
    void choice(Ui& ui, RectF& p, const wchar_t* title, const std::string& current, const std::vector<std::pair<std::string, std::wstring>>& options, std::function<void(const std::string&)> set) {
        ui.label(title, p.takeTop(22, 4), { 13 });
        RectF row = p.takeTop(32, 14);
        float w = std::min(110.f, (row.w() - 6 * (options.size() - 1)) / options.size());
        for (auto& [id, name] : options) {
            auto& c = ui.button("choice:" + narrow(title) + ":" + id, row.takeLeft(w, 6), "", name, [this, set, id = id] { set(id); invalidate(); }, { .filled = current != id, .primary = current == id, .text = 12 });
            c.value = current == id ? L"Selected" : L"";
        }
    }
    void note(Ui& ui, RectF& p, std::wstring_view s, float h) { ui.label(s, p.takeTop(h, 8), { .size = 12, .wrap = true, .vertical = Align::Start }, theme().dim); }

    void general(Ui& ui, RectF& p) {
        choice(ui, p, L"Appearance", Settings::get()["appearance"].string("auto"), { { "auto", L"Match Windows" }, { "light", L"Light" }, { "dark", L"Dark" } },
               [](const std::string& v) { Settings::get().set("appearance", v); refreshTheme(); });
        bool start = startsAtSignIn();
        ui.toggle("startup", p.takeTop(26), L"Start when I sign in", start, [this, start] { setStartsAtSignIn(!start); invalidate(); });
        ui.text(L"Runs alongside Explorer. You can turn it off here or in Task Manager.", p.takeTop(26, 8), theme().dim, { .size = 11.5f, .vertical = Align::Start });
        flag(ui, p, "hideTaskbar", L"Hide the Windows taskbar", L"The taskbar comes back when Vitrine closes, also after a crash.", true, [] { Shell::get().applySettings(); });
        choice(ui, p, L"Panels", Settings::get()["panels"].string("auto"), { { "auto", L"Match Windows" }, { "glass", L"Glass" }, { "solid", L"Solid" } },
               [](const std::string& v) { Settings::get().set("panels", v); refreshTheme(); });
        if (!theme().liveBackdrop && !theme().highContrast) note(ui, p, L"Transparency effects are off in Windows, so glass shows your blurred wallpaper instead of the windows behind it.", 36);
        flag(ui, p, "reduceMotion", L"Reduce motion", L"Changes appear immediately. Vitrine also follows the Windows animation setting.", false, [] { refreshTheme(); });
        auto& sh = Shell::get();
        std::wstring keys = std::wstring(L"Keyboard: ") + (sh.startOnS ? L"Ctrl+Alt+S" : L"Ctrl+Alt+Space") + L" opens Start, Ctrl+Alt+I the island, Ctrl+Alt+D the dock, Ctrl+Alt+M the menu bar and Ctrl+Alt+F Files.";
        if (!sh.takenKeys.empty()) keys += L" Another app already uses the shortcut for: " + sh.takenKeys + L".";
        note(ui, p, keys, sh.takenKeys.empty() ? 36.f : 52.f);
    }
    void dock(Ui& ui, RectF& p) {
        note(ui, p, L"Drag icons to reorder them. Right-click an icon to keep it in the dock or hide it. With the keyboard, use Alt+Shift+Left or Right.", 36);
        ui.label(L"Hidden apps", p.takeTop(26, 4), { 14, 600 });
        auto hidden = Settings::get()["hidden"].items();
        if (hidden.empty()) note(ui, p, L"No apps are hidden.", 22);
        for (auto& h : hidden) {
            RectF row = p.takeTop(38, 6);
            ui.fillRound(row, 10, theme().fill);
            auto key = widen(h.string());
            auto& b = ui.button("show:" + h.string(), RectF::xywh(row.r - 76, row.t + 4, 70, 30), "", L"Show", [this, key] { Shell::get().dock.setHidden(key, false); invalidate(); }, { .filled = true, .text = 12 });
            auto name = Apps::get().displayName(key);
            b.name = L"Show " + name;
            ui.label(name, row.inset(14, 0), { 13 });
        }
    }
    void island(Ui& ui, RectF& p) {
        auto ids = Island::chosen();
        auto all = Shell::get().island.available();
        auto titleOf = [&](const std::string& id) { for (auto& [a, t] : all) if (a == id) return t; return widen(id); };
        std::string compact = Settings::get()["islandCompact"].string("auto");
        ui.label(L"Modules", p.takeTop(24, 4), { 14, 600 });
        for (size_t i = 0; i < ids.size(); ++i) {
            RectF row = p.takeTop(38, 6);
            ui.fillRound(row, 10, theme().fill);
            auto name = titleOf(ids[i]);
            RectF in = row.inset(6, 4);
            auto swap = [this, ids](size_t a, size_t b) { auto v = ids; std::swap(v[a], v[b]); Island::choose(v); invalidate(); };
            ui.button("rm:" + ids[i], in.takeRight(30, 2), "minus", L"", [this, ids, i] { auto v = ids; v.erase(v.begin() + static_cast<std::ptrdiff_t>(i)); Island::choose(v); invalidate(); }, { .iconSize = 15 }).name = L"Remove " + name;
            if (i + 1 < ids.size()) ui.button("dn:" + ids[i], in.takeRight(30, 2), "down", L"", [swap, i] { swap(i, i + 1); }, { .iconSize = 15 }).name = L"Move " + name + L" down"; else in.takeRight(30, 2);
            if (i > 0) ui.button("up:" + ids[i], in.takeRight(30, 2), "up", L"", [swap, i] { swap(i, i - 1); }, { .iconSize = 15 }).name = L"Move " + name + L" up";
            ui.label(name, in.inset(8, 0), { 13 });
        }
        RectF row = p.takeTop(32, 14);
        for (auto& [id, title] : all) if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
            float w = Gfx::get().measure(title, { 12, 500 }) + 48;
            if (row.w() < w) row = p.takeTop(32, 14);
            ui.button("add:" + id, row.takeLeft(w, 6), "plus", title, [this, ids, id = id] { auto v = ids; v.push_back(id); Island::choose(v); invalidate(); }, { .filled = true, .iconSize = 14, .text = 12 }).name = L"Add " + title;
        }
        std::vector<std::pair<std::string, std::wstring>> options = { { "auto", L"Automatic" }, { "none", L"Simple mark" } };
        for (auto& id : ids) options.push_back({ id, titleOf(id) });
        if (options.size() > 5) options.resize(5);
        choice(ui, p, L"Shown in the capsule", compact, options, [](const std::string& v) { Settings::get().set("islandCompact", v); Shell::get().island.reloadModules(); });
        note(ui, p, L"Automatic shows playing media first, then a running timer.", 22);
    }
    void snapping(Ui& ui, RectF& p) {
        flag(ui, p, "snapTargets", L"Show snap targets while dragging windows", L"Drop a window on a target to place it. While this is on, Windows’ own drag-to-edge docking is paused. Win+Arrow keys keep working.", true,
             [] { auto& s = Snapper::get(); if (Settings::get().flag("snapTargets", true)) s.start(); else s.stop(); });
        p.takeTop(8);
        float gap = static_cast<float>(Settings::get()["snapGap"].number(8));
        ui.label(format(L"Space between windows: %.0f px", gap), p.takeTop(22, 2), { 13 });
        RectF s = p.takeTop(28, 10);
        s.r = s.l + 260;
        ui.slider("gap", s, L"Space between windows", gap, 0, 24, [this](float v) { Settings::get().set("snapGap", static_cast<double>(std::round(v))); invalidate(); });
    }
    void widgets(Ui& ui, RectF& p) {
        auto& w = Widgets::get();
        RectF row = p.takeTop(34, 10);
        ui.button("import", row.takeLeft(104, 6), "download", L"Import", [this] { auto f = pickFile(hwnd, false, L""); if (!f.empty()) { auto e = w_import(f); say(e.empty() ? L"The widget was installed." : e, !e.empty()); } }, { .primary = true, .iconSize = 16 });
        ui.button("importfolder", row.takeLeft(136, 6), "folder", L"Import folder", [this] { auto f = pickFolder(hwnd); if (!f.empty()) { auto e = w_import(f); say(e.empty() ? L"The widget was installed." : e, !e.empty()); } }, { .filled = true, .iconSize = 16 });
        ui.button("create", row.takeLeft(142, 6), "plus", L"Make your own", [this] {
            std::wstring folder, e = Widgets::get().createFromExample(folder);
            if (e.empty()) { Shell::get().openFiles(L"\"" + folder + L"\""); say(L"A copy of the example is open in Files. Edit it, then choose Import folder."); } else say(e, true);
        }, { .filled = true, .iconSize = 16 });
        for (auto& x : w.library()) {
            auto& m = x->package.manifest;
            RectF card = p.takeTop(72, 8);
            ui.fillRound(card, 12, theme().fill);
            RectF in = card.inset(14, 9);
            auto id = m.id;
            auto name = widen(m.name);
            auto& more = ui.button("more:" + id, RectF::xywh(in.r - 30, in.cy() - 15, 30, 30), "more", L"", [this, id, builtIn = x->builtIn, name] {
                RECT b = toScreen(Window::find("more:" + id)->r);
                showMenu({ { L"Export", "up", [this, id, name] { auto f = pickFile(hwnd, true, name); if (!f.empty()) { auto e = Widgets::get().exportTo(id, f); say(e.empty() ? L"Saved as " + f : e, !e.empty()); } } },
                           { L"Uninstall", "trash", [this, id] { Widgets::get().uninstall(id); say(L"The widget was removed."); }, !builtIn } }, { b.left, b.bottom }, false, hwnd, ring);
            }, { .iconSize = 16 });
            more.name = L"More for " + name;
            in.r -= 36;
            auto& add = ui.button("place:" + id, RectF::xywh(in.r - 116, in.cy() - 15, 116, 30), "plus", L"To desktop", [this, id] { Widgets::get().place(id); invalidate(); }, { .filled = true, .iconSize = 15, .text = 12 });
            add.name = L"Add " + name + L" to the desktop";
            in.r -= 126;
            ui.label(name, in.takeTop(20), { 13.5f, 600 });
            ui.label(widen(m.description), in, { .size = 11.5f, .wrap = true, .lines = 2, .vertical = Align::Start }, theme().dim);
        }
        if (w.library().empty()) note(ui, p, L"No widgets are installed.", 22);
        auto& placed = Settings::get()["widgets"].items();
        if (placed.empty()) return;
        ui.label(L"On the desktop", p.takeTop(28, 4), { 14, 600 });
        for (auto& j : placed) {
            RectF b = p.takeTop(38, 6);
            ui.fillRound(b, 10, theme().fill);
            auto inst = j["instance"].string();
            auto ref = w.find(j["id"].string());
            auto name = ref ? widen(ref->package.manifest.name) : widen(j["id"].string());
            RectF in = b.inset(6, 4);
            ui.button("rmw:" + inst, in.takeRight(30, 4), "minus", L"", [this, inst] { Widgets::get().removePlaced(inst); invalidate(); }, { .iconSize = 15 }).name = L"Remove " + name;
            if (ref && !ref->package.manifest.settings.empty()) ui.button("cfg:" + inst, in.takeRight(30, 4), "settings", L"", [inst] { Widgets::get().configure(inst); }, { .iconSize = 15 }).name = L"Configure " + name;
            ui.label(name, in.inset(8, 0), { 13 });
        }
    }
    static std::wstring w_import(const std::wstring& f) { return Widgets::get().import(f); }
    void recovery(Ui& ui, RectF& p) {
        auto ed = recover::edition();
        bool on = recover::isOurShell(recover::policyShell());
        note(ui, p, L"Vitrine normally runs on top of Explorer, and that is the recommended way to use it.", 22);
        ui.label(L"Replace Explorer at sign-in (experimental)", p.takeTop(24, 2), { 14, 600 });
        note(ui, p, ed.supported ? L"Windows starts Vitrine instead of the Explorer desktop for your account, through the Custom User Interface policy. Notification icons, toast notifications and startup apps that need Explorer are not available in this mode. If Vitrine fails to start, Explorer opens by itself."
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
                post([code, on] { if (g_settings) g_settings->say(code ? L"The setting was not changed." : on ? L"Explorer will start at your next sign-in." : L"Vitrine will replace Explorer at your next sign-in.", code != 0); });
            });
        }, { .filled = true });
        ui.label(L"If something goes wrong", p.takeTop(24, 2), { 14, 600 });
        note(ui, p, L"Hold Shift while signing in to skip Vitrine once. Or press Ctrl+Shift+Esc, choose Run new task, and enter the path below. It closes Vitrine, restores the taskbar and starts Explorer.", 50);
        RectF box = p.takeTop(34, 10);
        ui.fillRound(box, 9, theme().fill);
        ui.label(L"\"" + moduleFolder() + L"\\VitrineGuard.exe\" --restore", box.inset(12, 0), { 12 });
        ui.button("restore", p.takeTop(34, 8).takeLeft(190), "restart", L"Restore Explorer now", [] { ShellExecuteW(nullptr, L"open", (moduleFolder() + L"\\VitrineGuard.exe").c_str(), L"--restore", nullptr, SW_SHOWNORMAL); }, { .filled = true });
    }
    void about(Ui& ui, RectF& p) {
        ui.label(L"Vitrine " VITRINE_VERSION_W, p.takeTop(26), { 16, 650 });
        note(ui, p, L"A glass desktop shell for Windows 11. Open source under the MIT licence.", 22);
        ui.label(windowsVersion(), p.takeTop(22), { 12 }, theme().dim);
        ui.label(Gfx::get().software ? L"Graphics: software rendering" : L"Graphics: hardware accelerated", p.takeTop(22, 12), { 12 }, theme().dim);
        ui.button("log", p.takeTop(34).takeLeft(150), "document", L"Open the log", [] { ShellExecuteW(nullptr, L"open", (dataFolder() + L"\\vitrine.log").c_str(), nullptr, nullptr, SW_SHOWNORMAL); }, { .filled = true });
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
        return y < kShade + 48 && !at(p.x / scale, y) ? HTCAPTION : HTCLIENT;
    }
};

// Window events skip our own process, so the dock is told that this window is gone.
void closeSettings() { g_settings.reset(); Apps::get().rescanSoon(); }

} // namespace

void openSettings(const std::string& page, const std::wstring& notice, bool bad) {
    if (page == "widgets" && Widgets::get().library().empty()) Widgets::get().reload();
    if (!g_settings) {
        POINT c;
        GetCursorPos(&c);
        HMONITOR mon = MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST);
        RECT w = monitorRect(mon, true);
        float k = monitorScale(mon);
        int W = static_cast<int>((720 + 60) * k), H = static_cast<int>((540 + 60) * k), x = (w.left + w.right - W) / 2, y = std::max<int>(w.top, (w.top + w.bottom - H) / 2);
        g_settings = std::make_unique<SettingsWindow>();
        g_settings->create({ .title = L"Vitrine settings", .style = WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, .exStyle = WS_EX_APPWINDOW }, { x, y, x + W, y + H });
        g_settings->addGlass(Glass::Kind::Frosted, 20, g_settings->body());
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
