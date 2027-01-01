#include "shell.h"
#include "../guard/recover.h"
#include <powrprof.h>

namespace vt {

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
    m.push_back({ L"Lock", "lock", [] { LockWorkStation(); } });
    m.push_back({ L"Sleep", "sleep", [] { background([] { SetSuspendState(FALSE, FALSE, FALSE); }); } });
    m.push_back({ L"Restart", "restart", [] { leaveWindows(EWX_REBOOT); } });
    m.push_back({ L"Shut down", "power", [] { leaveWindows(EWX_SHUTDOWN | EWX_POWEROFF); } });
    m.push_back({ L"Sign out", "signout", [] { leaveWindows(EWX_LOGOFF); } });
}

void TopBar::open() {
    create({ .title = L"Vitrine Bar", .topmost = true, .noActivate = true }, { 0, 0, 10, 10 });
    addGlass(Glass::Kind::Frosted, 0, { 0, 0, 1, 1 });
    bar_.attach(hwnd, ABE_TOP, px(kHeight));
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
    show(false);
}

void TopBar::layout() {
    HMONITOR mon = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    scale = monitorScale(mon);
    RECT m = monitorRect(mon, false);
    SetWindowPos(hwnd, HWND_TOPMOST, m.left, m.top, m.right - m.left, px(kHeight), SWP_NOACTIVATE);
    // The shape runs past the screen edges so that only the lower edge shows a highlight.
    if (glass) glass->setRect({ -2 * scale, -4 * scale, m.right - m.left + 2 * scale, static_cast<float>(px(kHeight)) }, false);
    bar_.place(px(kHeight));
}

RECT TopBar::capsule() const {
    float w = Shell::get().island.restWidth();
    return toScreen(RectF::xywh(client().cx() - w / 2, 2, w, kHeight - 4));
}

void TopBar::paint(Ui& ui) {
    auto& hub = Hub::get();
    RectF r = client().inset(8, 4);
    auto item = [&](const std::string& id, RectF b, const std::string& icon, const std::wstring& text, int weight, const std::wstring& name) -> Control& {
        bool on = ui.hot(id) || ui.pressed(id);
        if (on) ui.fillRound(b, 7, theme().fillHover);
        RectF in = b.inset(8, 0);
        if (!icon.empty()) ui.icon(icon, text.empty() ? RectF::xywh(b.cx() - 8.5f, b.cy() - 8.5f, 17, 17) : in.takeLeft(17, 5), theme().text);
        if (!text.empty()) ui.text(text, in, theme().text, { .size = 13, .weight = weight, .numeric = true });
        if (ui.focused(id)) ui.strokeRound(b, 7, theme().focus, 2);
        Control c;
        c.id = id; c.r = b; c.name = name;
        c.click = [this, id] { openMenu(id); };
        return ui.add(std::move(c));
    };
    auto width = [](const std::wstring& s, int weight) { return Gfx::get().measure(s, { .size = 13, .weight = weight, .numeric = true }) + 17; };

    item("menu", r.takeLeft(34, 2), "logo", L"", 400, L"Vitrine menu");
    std::wstring app = appTitle_.empty() ? L"Desktop" : appTitle_;
    item("app", r.takeLeft(std::min(width(app, 650), 220.f), 2), "", app, 650, app + L" menu");
    item("go", r.takeLeft(width(L"Go", 450), 2), "", L"Go", 450, L"Go menu");
    item("view", r.takeLeft(width(L"View", 450), 2), "", L"View", 450, L"View menu");

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t time[40] = {}, date[40] = {};
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, time, 40);
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &t, L"ddd d MMM", date, 40, nullptr);
    std::wstring clock = std::wstring(date) + L"   " + time;
    item("clock", r.takeRight(width(clock, 550), 2), "", clock, 550, clock);
    if (hub.hasBattery) {
        auto pct = format(L"%.0f%%", hub.battery * 100);
        RectF b = r.takeRight(width(pct, 500) + 30, 2);
        item("battery", b, "", L"", 500, L"Battery " + pct + (hub.charging ? L", plugged in" : L""));
        RectF in = b.inset(8, 0), g = in.takeLeft(23, 5);
        RectF body = RectF::xywh(g.l, g.cy() - 5.5f, 20, 11);
        Color c = hub.battery <= .15f && !hub.charging ? theme().bad : theme().text;
        ui.strokeRound(body, 3.5f, alpha(c, .7f), 1.3f);
        ui.fillRound(RectF::xywh(body.r + 1, body.cy() - 2, 1.8f, 4), .9f, alpha(c, .7f));
        ui.fillRound(RectF::xywh(body.l + 2.4f, body.t + 2.4f, std::max(2.f, (body.w() - 4.8f) * hub.battery), body.h() - 4.8f), 1.5f, hub.charging ? theme().good : c);
        ui.text(pct, in, theme().text, { .size = 13, .weight = 500, .numeric = true });
    }
    item("sound", r.takeRight(32, 2), hub.muted || !hub.hasAudio ? "mute" : "volume", L"", 400, hub.hasAudio ? format(L"Volume %.0f%%", hub.volume * 100) + (hub.muted ? L", muted" : L"") : L"No sound device");
    item("network", r.takeRight(32, 2), hub.networkKind, L"", 400, hub.online ? L"Network, " + hub.networkName : L"Network, not connected");

    // The island floats above this spot and lets the pointer through while it is at rest.
    float w = Shell::get().island.restWidth();
    Control c;
    c.id = "island";
    c.r = RectF::xywh(client().cx() - w / 2, 0, w, kHeight);
    c.name = L"Island";
    c.click = [] { Shell::get().island.toggle(Shell::get().bar.ring); };
    c.context = [](POINT p) { showMenu({ { L"Island settings", "settings", [] { openSettings("island"); } } }, { p.x, p.y + 8 }, false, nullptr); };
    if (ui.focused("island")) ui.strokeRound(c.r.inset(-2, 0), 15, theme().focus, 2);
    ui.add(std::move(c));
}

static void openFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) Shell::get().openFiles(L"\"" + std::wstring(p) + L"\"");
    CoTaskMemFree(p);
}

void TopBar::openMenu(const std::string& id) {
    auto* c = find(id);
    if (!c) return;
    RECT r = toScreen(c->r);
    POINT at{ r.left, r.bottom + px(4) };
    std::vector<MenuItem> m;
    if (id == "sound" || id == "network" || id == "battery") { openControls(r); return; }
    if (id == "clock") { openCalendar(r); return; }
    if (id == "menu") {
        m = { { L"About Vitrine", "info", [] { openSettings("about"); } }, { L"Vitrine settings", "settings", [] { openSettings(); } },
              { L"Windows Settings", "window", [] { ShellExecuteW(nullptr, L"open", L"ms-settings:", nullptr, nullptr, SW_SHOWNORMAL); } },
              { L"Task Manager", "pulse", [] { chord({ VK_CONTROL, VK_SHIFT, VK_ESCAPE }); } }, MenuItem::separator() };
        sessionMenuItems(m);
        m.push_back(MenuItem::separator());
        m.push_back({ L"Quit Vitrine", "close", [] { Shell::get().quit(); } });
    } else if (id == "app") {
        HWND h = lastApp_;
        if (h && IsWindow(h)) {
            m = { { L"Minimize", "minimize", [h] { Apps::minimize(h); } },
                  { IsZoomed(h) ? L"Restore size" : L"Maximize", IsZoomed(h) ? "restore" : "maximize", [h] { PostMessageW(h, WM_SYSCOMMAND, IsZoomed(h) ? SC_RESTORE : SC_MAXIMIZE, 0); } },
                  { L"Close window", "close", [h] { Apps::close(h); }, true, false, L"Alt+F4" }, MenuItem::separator() };
            std::wstring key;
            for (auto& w : Apps::get().windows) if (w.hwnd == h) key = w.app;
            for (auto& w : Apps::get().windows) if (w.app == key) m.push_back({ w.title, w.minimized ? "minimize" : "window", [x = w.hwnd] { Apps::activate(x); }, true, w.hwnd == h });
        } else m = { { L"Open Files", "folder", [] { Shell::get().openFiles(); } }, { L"Personalize desktop", "picture", [] { ShellExecuteW(nullptr, L"open", L"ms-settings:personalization-background", nullptr, nullptr, SW_SHOWNORMAL); } } };
    } else if (id == "go") {
        m = { { L"Files", "folder", [] { Shell::get().openFiles(); } }, { L"Search files", "search", [] { Shell::get().openFiles(L"--search"); } }, MenuItem::separator(),
              { L"Home", "home", [] { openFolder(FOLDERID_Profile); } }, { L"Desktop", "desktop", [] { openFolder(FOLDERID_Desktop); } },
              { L"Documents", "document", [] { openFolder(FOLDERID_Documents); } }, { L"Downloads", "download", [] { openFolder(FOLDERID_Downloads); } },
              { L"Pictures", "picture", [] { openFolder(FOLDERID_Pictures); } }, MenuItem::separator(),
              { L"Recycle Bin", "trash", [] { ShellExecuteW(nullptr, L"open", L"shell:RecycleBinFolder", nullptr, nullptr, SW_SHOWNORMAL); } } };
    } else if (id == "view") {
        m = { { L"Show desktop", "desktop", [] { chord({ VK_LWIN, 'D' }); }, true, false, L"Win+D" }, { L"Task View", "grid", [] { chord({ VK_LWIN, VK_TAB }); }, true, false, L"Win+Tab" },
              { L"Notifications", "bell", [] { chord({ VK_LWIN, 'N' }); }, true, false, L"Win+N" }, { L"Quick settings", "settings", [] { chord({ VK_LWIN, 'A' }); }, true, false, L"Win+A" },
              MenuItem::separator(), { L"Add widgets", "widget", [] { openSettings("widgets"); } } };
    }
    showMenu(std::move(m), at, false, hwnd, ring);
}

void TopBar::onWheel(float n, float x, float y) {
    auto* c = at(x, y);
    auto& h = Hub::get();
    if (c && c->id == "sound") h.setVolume(h.volume + n * .02f);
}

void TopBar::focusKeyboard() { SetForegroundWindow(hwnd); setFocus("menu"); }

bool TopBar::onKey(int vk, bool, bool, bool) {
    if (vk == VK_ESCAPE) { if (lastApp_) SetForegroundWindow(lastApp_); ring = false; invalidate(); return true; }
    if (vk == VK_DOWN) return activate(focus);
    return false;
}

std::optional<LRESULT> TopBar::onMessage(UINT m, WPARAM w, LPARAM l) {
    return bar_.message(m, w, l, [this] { layout(); }, [](bool on) { Shell::get().setFullscreen(on); });
}

} // namespace vt
