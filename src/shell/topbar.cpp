#include "shell.h"
#include "../guard/recover.h"
#include <powrprof.h>

namespace vt {

using winrt::com_ptr;

static void chord(std::initializer_list<WORD> keys) {
    std::vector<INPUT> in;
    for (WORD k : keys) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = k; in.push_back(i); }
    for (size_t n = keys.size(); n-- > 0;) { INPUT i = in[n]; i.ki.dwFlags = KEYEVENTF_KEYUP; in.push_back(i); }
    SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
}

static void leaveWindows(UINT how) {
    HANDLE t;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t)) {
        TOKEN_PRIVILEGES p{ 1, {} };
        LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &p.Privileges[0].Luid);
        p.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(t, FALSE, &p, 0, nullptr, nullptr);
        CloseHandle(t);
    }
    Settings::get().saveNow();
    if (!ExitWindowsEx(how, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED)) log(L"ExitWindowsEx failed: %lu", GetLastError());
}

void sessionMenuItems(std::vector<MenuItem>& m) {
    m.push_back({ L"Lock Screen", "", [] { LockWorkStation(); } });
    m.push_back({ L"Sleep", "", [] { background([] { SetSuspendState(FALSE, FALSE, FALSE); }); } });
    m.push_back({ L"Restart", "", [] { leaveWindows(EWX_REBOOT); } });
    m.push_back({ L"Shut Down", "", [] { leaveWindows(EWX_SHUTDOWN | EWX_POWEROFF); } });
    m.push_back({ L"Sign Out", "", [] { leaveWindows(EWX_LOGOFF); } });
}

void TopBar::open() {
    create({ .title = L"Vitrine Bar", .topmost = true, .noActivate = true }, { 0, 0, 10, 10 });
    addGlass(Glass::Kind::Frosted, 0, { 0, 0, 1, 1 });
    glass->setPlain();
    bar_.attach(hwnd, ABE_TOP, 0);
    layout();
    Apps::get().changed.add([this] {
        HWND a = Apps::get().active;
        std::wstring name;
        HWND app = nullptr;
        for (auto& w : Apps::get().windows) if (w.hwnd == a) { name = Apps::get().displayName(w.app); app = a; }
        DWORD pid = 0;
        if (a) GetWindowThreadProcessId(a, &pid);
        if (!app && pid == GetCurrentProcessId()) return; // using the bar itself keeps the last app
        if (name != appTitle_ || app != lastApp_) { appTitle_ = name; lastApp_ = app; invalidate(); }
    });
    data_ = Hub::get().subscribe({ "clock", "battery", "network", "volume" }, [this](auto&) { invalidate(); });
}

void TopBar::layout() {
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    scale = monitorScale(mon);
    RECT m = monitorRect(mon, false);
    SetWindowPos(hwnd, HWND_TOPMOST, m.left, m.top, m.right - m.left, px(kHeight), SWP_NOACTIVATE);
    if (glass) glass->setRect({ 0, 0, static_cast<float>(m.right - m.left), static_cast<float>(px(kHeight)) }, false);
    reserve();
    luma_ = -1;
    surroundings();
}

void TopBar::reserve() { bar_.place(Settings::get()["barMode"].string("auto") == "hide" || Edges::get().yields() ? 0 : px(kHeight)); }

// Over the desktop the bar has no body at all: its text floats on the wallpaper, white or black by
// what suits the picture. Over an app it is a frosted band in the colours of the theme.
void TopBar::surroundings() {
    if (!glass) return;
    if (luma_ < 0) {
        luma_ = -.5f; // asked
        RECT r = toScreen(client());
        background([this, r] {
            float v = brightness(wallpaperRegion(r));
            post([this, v] { luma_ = v < 0 ? 0 : v; overWindow_ = !Edges::get().underBar(); surroundings(); });
        });
    }
    bool over = Edges::get().underBar();
    if (over == overWindow_) return;
    overWindow_ = over;
    if (over) glass->setVeil({});
    else glass->setVeil(rgb(0x000000, 0));
    invalidate();
}

void TopBar::onPointer(float x, float y) {
    auto* c = at(x, y);
    Shell::get().island.hint(c && c->id == "island");
    // With one menu open, moving along the bar opens the next.
    static const std::set<std::string> menus = { "menu", "app", "file", "edit", "view", "go", "window" };
    if (!c || c->id == open_ || !press.empty()) return;
    if (menuOpen() && menus.count(open_) && menus.count(c->id)) { openMenu(c->id); hovered_ = true; }
}
void TopBar::onBackground(float, float, bool) { closeMenu(); dismissFlyout(true); Shell::get().island.collapse(); }
void TopBar::onLeave() { Shell::get().island.hint(false); }

void TopBar::paint(Ui& ui) {
    std::optional<ThemeScope> own;
    if (!overWindow_ && !theme().highContrast && !theme().reducedTransparency) own.emplace(luma_ < .66f);
    bool floating = own && luma_ < .66f;
    // White text gets a soft shadow, which keeps it readable on light spots of the picture.
    auto ink = [&](auto draw) {
        static const float soft[][3] = { { 0, 1, .20f }, { 0, 1.8f, .09f }, { .9f, .7f, .09f }, { -.9f, .7f, .09f }, { 0, -.4f, .07f } };
        if (floating) for (auto& o : soft) draw(o[0], o[1], rgb(0x000000, o[2]));
        draw(0.f, 0.f, theme().text);
    };
    auto& hub = Hub::get();
    auto& t = theme();
    RectF r = client().inset(10, 3);
    auto item = [&](const std::string& id, RectF b, const std::string& icon, const std::wstring& text, int weight, const std::wstring& name) -> Control& {
        bool on = ui.pressed(id) || (menuOpen() && open_ == id);
        float glow = ui.ease("bar:" + id, on ? 1.f : ui.hot(id) ? .6f : 0.f, 160);
        if (glow > .01f) ui.fillRound(b, 6, alpha(t.fillPress, glow));
        RectF in = b.inset(9, 0);
        RectF mark = text.empty() ? RectF::xywh(b.cx() - 9, b.cy() - 9, 18, 18) : icon.empty() ? in : in.takeLeft(17, 5);
        ink([&](float x, float y, Color c) {
            if (id == "menu") ui.windowsMark(RectF::xywh(b.cx() - 7.5f, b.cy() - 7.5f, 15, 15).offset(x, y), c);
            else if (!icon.empty()) ui.icon(icon, mark.offset(x, y), c, 1.9f);
            if (!text.empty()) ui.text(text, in.offset(x, y), c, { .size = 13, .weight = weight, .numeric = true });
        });
        if (ui.focused(id)) ui.strokeRound(b, 6, t.focus, 2);
        Control c;
        c.id = id; c.r = RectF{ b.l, 0, b.r, kHeight }; c.name = name;
        c.click = [this, id] { openMenu(id); };
        return ui.add(std::move(c));
    };
    auto width = [](const std::wstring& s, int weight) { return Gfx::get().measure(s, { .size = 13, .weight = weight, .numeric = true }) + 19; };

    item("menu", r.takeLeft(36, 0), "", L"", 400, L"Windows menu");
    std::wstring app = appTitle_.empty() ? L"Desktop" : appTitle_;
    float left = client().cx() - Shell::get().island.restWidth() / 2 - 16;
    auto menu = [&](const char* id, const std::wstring& s, int weight, float most) {
        float w = std::min(width(s, weight), most);
        if (r.l + w < left) item(id, r.takeLeft(w, 0), "", s, weight, s + L" menu");
    };
    menu("app", app, 700, 200);
    menu("file", L"File", 400, 99); menu("edit", L"Edit", 400, 99); menu("view", L"View", 400, 99); menu("go", L"Go", 400, 99); menu("window", L"Window", 400, 99);

    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t time[40] = {}, date[40] = {};
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &now, nullptr, time, 40);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &now, L"ddd MMM d", date, 40, nullptr);
    std::wstring clock = std::wstring(date) + L"  " + time;
    item("clock", r.takeRight(width(clock, 500), 0), "", clock, 500, clock);
    item("controls", r.takeRight(34, 0), "switches", L"", 400, L"Control center");
    item("network", r.takeRight(34, 0), hub.networkKind, L"", 400, hub.online ? L"Network, " + hub.networkName : L"Network, not connected");
    item("sound", r.takeRight(34, 0), hub.muted || !hub.hasAudio ? "mute" : "volume", L"", 400, hub.hasAudio ? format(L"Volume %.0f%%", hub.volume * 100) + (hub.muted ? L", muted" : L"") : L"No sound device");
    if (hub.hasBattery) {
        auto pct = format(L"%.0f%%", hub.battery * 100);
        RectF b = r.takeRight(width(pct, 400) + 31, 0);
        item("battery", b, "", L"", 500, L"Battery " + pct + (hub.charging ? L", plugged in" : L""));
        RectF in = b.inset(9, 0), g = in.takeRight(25);
        RectF body = RectF::xywh(g.l + 1, g.cy() - 5.75f, 21, 11.5f);
        Color c = hub.battery <= .15f && !hub.charging ? t.bad : t.text;
        ui.strokeRound(body, 3.6f, alpha(t.text, .45f), 1);
        ui.fillRound(RectF::xywh(body.r + 1, body.cy() - 2, 1.6f, 4), .8f, alpha(t.text, .5f));
        ui.fillRound(RectF::xywh(body.l + 2, body.t + 2, std::max(2.f, (body.w() - 4) * hub.battery), body.h() - 4), 2, hub.charging ? t.good : c);
        ink([&](float x, float y, Color c) { ui.text(pct, in.offset(x, y), c, { .size = 12, .weight = 400, .numeric = true }); });
    }
    item("tray", r.takeRight(30, 0), "down", L"", 400, L"Notification icons").tip = L"Notification icons";

    // The notch floats above this spot and lets the pointer through while it is at rest.
    float w = Shell::get().island.restWidth();
    Control c;
    c.id = "island";
    c.r = RectF::xywh(client().cx() - w / 2, 0, w, kHeight);
    c.name = L"Notch";
    c.click = [] { Shell::get().island.toggle(Shell::get().bar.ring); };
    c.context = [this](POINT p) { open_.clear(); showMenu({ { L"Notch settings", "", [] { openSettings("island"); } } }, { p.x, p.y + 8 }, false, hwnd); };
    if (ui.focused("island")) ui.strokeRound(c.r.inset(-3, 0), 12, t.focus, 2);
    ui.add(std::move(c));
}

static void openFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) Shell::get().openFiles(L"\"" + std::wstring(p) + L"\"");
    CoTaskMemFree(p);
}

// Runs a menu command in the app the menu speaks for, through the shortcut that app already knows.
static std::function<void()> send(HWND h, std::vector<WORD> keys) {
    return [h, keys] {
        if (!IsWindow(h)) return;
        Apps::activate(h);
        static Timer t;
        t.start(90, [h, keys] {
            if (GetForegroundWindow() != h) return;
            std::vector<INPUT> in;
            for (int up = 0; up < 2; ++up) for (size_t n = 0; n < keys.size(); ++n) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = keys[up ? keys.size() - 1 - n : n]; i.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0; in.push_back(i); }
            SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
        }, false);
    };
}

void TopBar::openMenu(const std::string& id) {
    auto* c = find(id);
    if (!c) return;
    if (menuOpen() && open_ == id) { if (!std::exchange(hovered_, false)) closeMenu(); return; } // the second click closes it
    RECT r = toScreen(c->r);
    POINT at{ r.left, r.bottom + px(1) };
    std::vector<MenuItem> m;
    if (id == "tray") { closeMenu(false); dismissFlyout(); openTray(); return; }
    if (id == "sound" || id == "network" || id == "battery" || id == "controls") { openControls(r); return; }
    if (id == "clock") { openCalendar(r); return; }
    HWND h = lastApp_ && IsWindow(lastApp_) ? lastApp_ : nullptr;
    bool app = h != nullptr;
    std::wstring key;
    for (auto& w : Apps::get().windows) if (w.hwnd == h) key = w.app;
    if (id == "menu") {
        m = { { L"About This PC", "", [] { ShellExecuteW(nullptr, L"open", L"ms-settings:about", nullptr, nullptr, SW_SHOWNORMAL); } }, MenuItem::separator(),
              { L"Windows Settings…", "", [] { ShellExecuteW(nullptr, L"open", L"ms-settings:", nullptr, nullptr, SW_SHOWNORMAL); } },
              { L"Desktop & Dock Settings…", "", [] { openSettings(); } },
              { L"Microsoft Store…", "", [] { ShellExecuteW(nullptr, L"open", L"ms-windows-store:", nullptr, nullptr, SW_SHOWNORMAL); } }, MenuItem::separator(),
              { L"Task Manager…", "", [] { chord({ VK_CONTROL, VK_SHIFT, VK_ESCAPE }); } }, MenuItem::separator() };
        sessionMenuItems(m);
        m.push_back(MenuItem::separator());
        m.push_back({ L"Return to the Windows Taskbar", "", [] { Shell::get().quit(); } });
    } else if (id == "app") {
        if (app) m = { { L"Hide " + appTitle_, "", [h] { Apps::minimize(h); } }, { L"Show Desktop", "", [] { chord({ VK_LWIN, 'D' }); }, true, false, L"Win+D" }, MenuItem::separator(),
                       { L"Quit " + appTitle_, "", [key] { for (auto& w : Apps::get().windows) if (w.app == key) Apps::close(w.hwnd); } } };
        else m = { { L"Change Wallpaper…", "", [] { ShellExecuteW(nullptr, L"open", L"ms-settings:personalization-background", nullptr, nullptr, SW_SHOWNORMAL); } }, { L"Add Widgets…", "", [] { openSettings("widgets"); } } };
    } else if (id == "file") {
        m = { { app ? L"New Window" : L"New Files Window", "", [key, app] { if (app) Apps::launch(key); else Shell::get().openFiles(); } }, { L"Find Files…", "", [] { Shell::get().openFiles(L"--search"); } }, MenuItem::separator(),
              { L"Save", "", send(h, { VK_CONTROL, 'S' }), app, false, L"Ctrl+S" }, { L"Print…", "", send(h, { VK_CONTROL, 'P' }), app, false, L"Ctrl+P" }, MenuItem::separator(),
              { L"Close Window", "", [h] { Apps::close(h); }, app, false, L"Alt+F4" } };
    } else if (id == "edit") {
        m = { { L"Undo", "", send(h, { VK_CONTROL, 'Z' }), app, false, L"Ctrl+Z" }, { L"Redo", "", send(h, { VK_CONTROL, 'Y' }), app, false, L"Ctrl+Y" }, MenuItem::separator(),
              { L"Cut", "", send(h, { VK_CONTROL, 'X' }), app, false, L"Ctrl+X" }, { L"Copy", "", send(h, { VK_CONTROL, 'C' }), app, false, L"Ctrl+C" }, { L"Paste", "", send(h, { VK_CONTROL, 'V' }), app, false, L"Ctrl+V" },
              { L"Select All", "", send(h, { VK_CONTROL, 'A' }), app, false, L"Ctrl+A" }, MenuItem::separator(), { L"Emoji & Symbols", "", send(h, { VK_LWIN, VK_OEM_PERIOD }), app, false, L"Win+." } };
    } else if (id == "view") {
        m = { { L"Task View", "", [] { chord({ VK_LWIN, VK_TAB }); }, true, false, L"Win+Tab" }, { L"Show Desktop", "", [] { chord({ VK_LWIN, 'D' }); }, true, false, L"Win+D" }, MenuItem::separator(),
              { L"Notifications", "", [] { chord({ VK_LWIN, 'N' }); }, true, false, L"Win+N" }, { L"Quick Settings", "", [] { chord({ VK_LWIN, 'A' }); }, true, false, L"Win+A" }, MenuItem::separator(),
              { L"Enter Full Screen", "", send(h, { VK_F11 }), app, false, L"F11" } };
    } else if (id == "go") {
        m = { { L"Home", "", [] { openFolder(FOLDERID_Profile); } }, { L"Desktop", "", [] { openFolder(FOLDERID_Desktop); } }, { L"Documents", "", [] { openFolder(FOLDERID_Documents); } },
              { L"Downloads", "", [] { openFolder(FOLDERID_Downloads); } }, { L"Pictures", "", [] { openFolder(FOLDERID_Pictures); } }, MenuItem::separator(),
              { L"This PC", "", [] { Shell::get().openFiles(); } }, { L"Recycle Bin", "", [] { ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL); } } };
    } else if (id == "window") {
        m = { { L"Minimize", "", [h] { Apps::minimize(h); }, app }, { app && IsZoomed(h) ? L"Restore Size" : L"Fill Screen", "", [h] { PostMessageW(h, WM_SYSCOMMAND, IsZoomed(h) ? SC_RESTORE : SC_MAXIMIZE, 0); }, app },
              { L"Move to Left Side", "", send(h, { VK_LWIN, VK_LEFT }), app, false, L"Win+←" }, { L"Move to Right Side", "", send(h, { VK_LWIN, VK_RIGHT }), app, false, L"Win+→" } };
        if (!Apps::get().windows.empty()) m.push_back(MenuItem::separator());
        for (auto& w : Apps::get().windows) m.push_back({ w.title, "", [x = w.hwnd] { Apps::activate(x); }, true, w.hwnd == h });
    }
    dismissFlyout();
    Shell::get().island.collapse(false);
    open_ = id;
    hovered_ = false;
    showMenu(std::move(m), at, false, hwnd, ring);
    invalidate();
}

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

void TopBar::openTray() {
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
    Edges::get().update(); // the dock makes room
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
        Edges::get().update();
    });
}

void TopBar::onWheel(float n, float x, float y) {
    auto* c = at(x, y);
    auto& h = Hub::get();
    if (c && c->id == "sound") h.setVolume(h.volume + n * .02f);
}

void TopBar::focusKeyboard() { Edges::get().reveal(true); SetForegroundWindow(hwnd); setFocus("menu"); }

bool TopBar::onKey(int vk, bool, bool, bool) {
    if (vk == VK_ESCAPE) { if (lastApp_) SetForegroundWindow(lastApp_); ring = false; invalidate(); return true; }
    if (vk == VK_DOWN) return activate(focus);
    return false;
}

std::optional<LRESULT> TopBar::onMessage(UINT m, WPARAM w, LPARAM l) {
    return bar_.message(m, w, l, [this] { layout(); }, [](bool on) { Edges::get().fullscreenApp(on); });
}

} // namespace vt
