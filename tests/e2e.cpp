// End-to-end checks against real apps on a live desktop. It drives the mouse and keyboard, so
// run it on a machine nobody is using. Usage: e2e <folder with Vitrine.exe> <output folder>
#include <windows.h>
#include <unknwn.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <uiautomation.h>
#include <wincodec.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/windows.foundation.h>
#include <winrt/windows.foundation.collections.h>
#include <winrt/windows.media.h>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using winrt::com_ptr;
static std::wstring g_bin, g_out, g_data;
static int g_failed = 0, g_passed = 0, g_skipped = 0, g_shot = 0;
static FILE* g_report;
static com_ptr<IUIAutomation> g_uia;

static void say(const wchar_t* kind, const std::wstring& s) { wprintf(L"%s  %s\n", kind, s.c_str()); fflush(stdout); if (g_report) { fwprintf(g_report, L"%s  %s\n", kind, s.c_str()); fflush(g_report); } }
static bool check(bool ok, const std::wstring& what) { ok ? ++g_passed : ++g_failed; say(ok ? L"PASS" : L"FAIL", what); return ok; }
static void skip(const std::wstring& what) { ++g_skipped; say(L"SKIP", what); }
static bool until(std::function<bool()> f, int ms = 6000) { for (int t = 0; t < ms; t += 50) { if (f()) return true; Sleep(50); } return f(); }

static void screenshot(const wchar_t* name) {
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    HDC s = GetDC(nullptr), m = CreateCompatibleDC(s);
    HBITMAP b = CreateCompatibleBitmap(s, w, h);
    auto old = SelectObject(m, b);
    BitBlt(m, 0, 0, w, h, s, GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), SRCCOPY | CAPTUREBLT);
    SelectObject(m, old);
    com_ptr<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), f.put_void());
    com_ptr<IWICBitmap> bmp;
    com_ptr<IWICStream> st;
    com_ptr<IWICBitmapEncoder> e;
    com_ptr<IWICBitmapFrameEncode> fr;
    f->CreateBitmapFromHBITMAP(b, nullptr, WICBitmapIgnoreAlpha, bmp.put());
    f->CreateStream(st.put());
    wchar_t path[512];
    swprintf(path, 512, L"%s\\%02d-%s.png", g_out.c_str(), ++g_shot, name);
    if (SUCCEEDED(st->InitializeFromFilename(path, GENERIC_WRITE)) && SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, e.put())) &&
        SUCCEEDED(e->Initialize(st.get(), WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(fr.put(), nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) &&
        SUCCEEDED(fr->WriteSource(bmp.get(), nullptr))) { fr->Commit(); e->Commit(); }
    DeleteObject(b); DeleteDC(m); ReleaseDC(nullptr, s);
}

// ---- Input -----------------------------------------------------------------------------

static void mouse(DWORD flags, int x, int y) {
    INPUT i{};
    i.type = INPUT_MOUSE;
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    i.mi.dx = static_cast<LONG>(std::ceil((x - GetSystemMetrics(SM_XVIRTUALSCREEN)) * 65536.0 / w));
    i.mi.dy = static_cast<LONG>(std::ceil((y - GetSystemMetrics(SM_YVIRTUALSCREEN)) * 65536.0 / h));
    i.mi.dwFlags = flags | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &i, sizeof i);
}
static void glide(POINT a, POINT b, int steps = 24, int ms = 12) { for (int i = 1; i <= steps; ++i) { mouse(0, a.x + (b.x - a.x) * i / steps, a.y + (b.y - a.y) * i / steps); Sleep(ms); } }
static void click(POINT p, bool right = false) { mouse(0, p.x, p.y); Sleep(60); mouse(right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN, p.x, p.y); Sleep(40); mouse(right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP, p.x, p.y); Sleep(60); }
static void key(std::initializer_list<WORD> ks) {
    std::vector<INPUT> in;
    for (WORD k : ks) { INPUT i{}; i.type = INPUT_KEYBOARD; i.ki.wVk = k; in.push_back(i); }
    for (size_t n = ks.size(); n-- > 0;) { INPUT i = in[n]; i.ki.dwFlags = KEYEVENTF_KEYUP; in.push_back(i); }
    SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
    Sleep(60);
}
static void type(const wchar_t* s) { for (; *s; ++s) { INPUT i[2]{}; i[0].type = i[1].type = INPUT_KEYBOARD; i[0].ki.wScan = i[1].ki.wScan = *s; i[0].ki.dwFlags = KEYEVENTF_UNICODE; i[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP; SendInput(2, i, sizeof(INPUT)); Sleep(25); } }

// ---- Windows and automation ------------------------------------------------------------

static HWND vitrine(const wchar_t* title) { return FindWindowW(L"VitrineWindow", title); }
static bool shown(const wchar_t* title) { HWND h = vitrine(title); return h && IsWindowVisible(h); }
static RECT frame(HWND h) { RECT r{}; if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r); return r; }
static std::wstring show(RECT r) { wchar_t b[80]; swprintf(b, 80, L"%ld,%ld %ldx%ld", r.left, r.top, r.right - r.left, r.bottom - r.top); return b; }

static com_ptr<IUIAutomationElement> element(HWND h, const wchar_t* id) {
    com_ptr<IUIAutomationElement> root, out;
    com_ptr<IUIAutomationCondition> c;
    VARIANT v; v.vt = VT_BSTR; v.bstrVal = SysAllocString(id);
    if (h && SUCCEEDED(g_uia->ElementFromHandle(h, root.put()))) { g_uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, c.put()); root->FindFirst(TreeScope_Descendants, c.get(), out.put()); }
    VariantClear(&v);
    return out;
}
static std::vector<std::pair<std::wstring, RECT>> elements(HWND h, const wchar_t* prefix) {
    std::vector<std::pair<std::wstring, RECT>> out;
    com_ptr<IUIAutomationElement> root;
    com_ptr<IUIAutomationCondition> c;
    com_ptr<IUIAutomationElementArray> all;
    if (!h || FAILED(g_uia->ElementFromHandle(h, root.put()))) return out;
    g_uia->CreateTrueCondition(c.put());
    int n = 0;
    if (SUCCEEDED(root->FindAll(TreeScope_Descendants, c.get(), all.put())) && all) all->get_Length(&n);
    for (int i = 0; i < n; ++i) {
        com_ptr<IUIAutomationElement> e;
        BSTR id = nullptr;
        RECT r{};
        if (FAILED(all->GetElement(i, e.put())) || FAILED(e->get_CurrentAutomationId(&id)) || !id) continue;
        if (std::wstring(id).rfind(prefix, 0) == 0) { e->get_CurrentBoundingRectangle(&r); out.push_back({ id, r }); }
        SysFreeString(id);
    }
    return out;
}
static std::wstring property(HWND h, const wchar_t* id, bool help = false) {
    auto e = element(h, id);
    BSTR s = nullptr;
    if (e) help ? e->get_CurrentHelpText(&s) : e->get_CurrentName(&s);
    std::wstring out = s ? s : L"";
    SysFreeString(s);
    return out;
}
static bool clickOn(HWND h, const wchar_t* id, bool right = false) {
    RECT r{};
    com_ptr<IUIAutomationElement> e;
    if (!until([&] { e = element(h, id); return e && SUCCEEDED(e->get_CurrentBoundingRectangle(&r)) && r.right > r.left; }, 3000)) return false;
    click({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }, right);
    return true;
}

static HANDLE run(const std::wstring& exe, const std::wstring& args) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{ sizeof si };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}
static void tell(const std::wstring& args) { if (HANDLE p = run(g_bin + L"\\Vitrine.exe", args)) { WaitForSingleObject(p, 10000); CloseHandle(p); } }

static std::vector<DWORD> processes(const wchar_t* name) {
    std::vector<DWORD> out;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{ sizeof e };
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) if (!_wcsicmp(e.szExeFile, name)) out.push_back(e.th32ProcessID);
    CloseHandle(s);
    return out;
}
static std::string slurp(const std::wstring& path) { std::string s; if (FILE* f = _wfopen(path.c_str(), L"rb")) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); } return s; }

static HWND newWindow(const std::wstring& what, const wchar_t* title, int ms = 15000) {
    struct Find { const wchar_t* t; HWND h; } f{ title, nullptr };
    until([&] {
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            auto* f = reinterpret_cast<Find*>(p);
            wchar_t t[256] = {}, c[64] = {};
            GetWindowTextW(h, t, 256);
            GetClassNameW(h, c, 64);
            if (IsWindowVisible(h) && wcsstr(t, f->t) && wcscmp(c, L"VitrineWindow") && wcscmp(c, L"ConsoleWindowClass") && wcscmp(c, L"CASCADIA_HOSTING_WINDOW_CLASS")) { f->h = h; return FALSE; }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&f));
        return f.h != nullptr;
    }, ms);
    (void)what;
    return f.h;
}

// ---- A small media player used as a real system media session --------------------------

static int player(const wchar_t* title) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    SetCurrentProcessExplicitAppUserModelID((std::wstring(L"Vitrine.Test.") + title).c_str());
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TestPlayer";
    RegisterClassW(&wc);
    HWND h = CreateWindowW(L"TestPlayer", (std::wstring(L"Player ") + title).c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 120, 320, 200, nullptr, nullptr, wc.hInstance, nullptr);
    using namespace winrt::Windows::Media;
    auto interop = winrt::get_activation_factory<SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
    SystemMediaTransportControls c{ nullptr };
    winrt::check_hresult(interop->GetForWindow(h, winrt::guid_of<SystemMediaTransportControls>(), winrt::put_abi(c)));
    c.IsEnabled(true);
    c.IsPlayEnabled(true); c.IsPauseEnabled(true); c.IsNextEnabled(true);
    auto d = c.DisplayUpdater();
    d.Type(MediaPlaybackType::Music);
    int track = 1;
    auto publish = [&, title = std::wstring(title)] { d.MusicProperties().Title(title + L" track " + std::to_wstring(track)); d.MusicProperties().Artist(L"Test artist"); d.Update(); };
    publish();
    c.PlaybackStatus(MediaPlaybackStatus::Playing);
    c.ButtonPressed([&](auto&&, SystemMediaTransportControlsButtonPressedEventArgs const& a) {
        if (a.Button() == SystemMediaTransportControlsButton::Play) c.PlaybackStatus(MediaPlaybackStatus::Playing);
        if (a.Button() == SystemMediaTransportControlsButton::Pause) c.PlaybackStatus(MediaPlaybackStatus::Paused);
        if (a.Button() == SystemMediaTransportControlsButton::Next) { ++track; publish(); }
    });
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { DispatchMessageW(&m); if (!IsWindow(h)) break; }
    return 0;
}

// ---- Scenarios -------------------------------------------------------------------------

static RECT workArea() { RECT r; SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0); return r; }

static void startup() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    HANDLE p = run(g_bin + L"\\Vitrine.exe", L"");
    CloseHandle(p);
    check(until([] { return shown(L"Vitrine Dock") && shown(L"Vitrine Bar") && shown(L"Vitrine Island"); }, 15000), L"dock, bar and island open");
    check(until([] { return !processes(L"VitrineGuard.exe").empty(); }), L"recovery guard is running");
    if (taskbar) check(until([&] { return !IsWindowVisible(taskbar); }), L"Windows taskbar is hidden");
    check(until([] { return elements(vitrine(L"Vitrine Dock"), L"app:").size() >= 2; }, 20000), L"dock shows installed pinned apps");
    RECT w = workArea();
    HMONITOR m = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(m, &mi);
    check(until([&] { w = workArea(); return w.top > 0 && w.bottom < mi.rcMonitor.bottom; }), L"bar and dock reserve screen space: work area " + show(w));
    Sleep(1500);
    screenshot(L"desktop");
}

static HWND startMenu() {
    HWND dock = vitrine(L"Vitrine Dock");
    check(clickOn(dock, L"start") && until([] { return shown(L"Start"); }), L"Start opens from the dock");
    HWND s = vitrine(L"Start");
    Sleep(900);
    screenshot(L"start");
    size_t all = elements(s, L"app:").size();
    check(all > 5, L"Start lists installed apps: " + std::to_wstring(all));
    type(L"notepad");
    Sleep(500);
    auto hits = elements(s, L"app:");
    check(!hits.empty() && hits.size() < all, L"search narrows the list to " + std::to_wstring(hits.size()));
    screenshot(L"start-search");
    key({ VK_RETURN });
    HWND n = newWindow(L"Notepad", L"Notepad", 25000);
    check(n != nullptr, L"Notepad launches from search");
    check(until([] { return !shown(L"Start"); }), L"Start closes after launching");
    return n;
}

static std::wstring dockId(const wchar_t* part) { for (auto& [id, r] : elements(vitrine(L"Vitrine Dock"), L"app:")) { std::wstring s = id; for (auto& c : s) c = static_cast<wchar_t>(towlower(c)); if (s.find(part) != std::wstring::npos) return id; } return {}; }

static void dockStates(HWND n) {
    HWND dock = vitrine(L"Vitrine Dock");
    std::wstring id;
    check(until([&] { id = dockId(L"notepad"); return !id.empty(); }), L"Notepad appears in the dock as " + id);
    if (id.empty()) return;
    auto state = [&](const wchar_t* want) { return until([&] { return property(dock, id.c_str(), true).rfind(want, 0) == 0; }); };
    check(state(L"Active"), L"dock marks the active app");
    clickOn(dock, id.c_str());
    check(until([&] { return IsIconic(n) != 0; }) && state(L"Minimized"), L"clicking the active app minimizes it, and the dock shows that");
    screenshot(L"dock-minimized");
    clickOn(dock, id.c_str());
    check(until([&] { return !IsIconic(n) && GetForegroundWindow() == n; }), L"clicking again restores and focuses it");

    // Keep, then hide and restore
    clickOn(dock, id.c_str(), true);
    HWND menu = nullptr;
    check(until([&] { menu = vitrine(L"Menu"); return menu && IsWindowVisible(menu); }), L"dock context menu opens");
    Sleep(250);
    screenshot(L"dock-menu");
    auto pick = [&](const wchar_t* name) {
        for (auto& [i, r] : elements(vitrine(L"Menu"), L"item")) if (property(vitrine(L"Menu"), i.c_str()) == name) { click({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }); return true; }
        return false;
    };
    check(pick(L"Hide from dock") && until([&] { return dockId(L"notepad").empty(); }), L"an app can be hidden while it runs");
    until([] { return slurp(g_data + L"\\settings.json").find("\"hidden\"") != std::string::npos; }, 2000);
    check(slurp(g_data + L"\\settings.json").find("otepad") != std::string::npos, L"the hidden app is saved");
    tell(L"--settings dock");
    HWND set = nullptr;
    check(until([&] { set = vitrine(L"Vitrine settings"); return set && IsWindowVisible(set); }), L"settings open");
    Sleep(300);
    screenshot(L"settings-dock");
    std::wstring showId;
    for (auto& [i, r] : elements(set, L"show:")) showId = i;
    check(!showId.empty() && clickOn(set, showId.c_str()) && until([&] { return !dockId(L"notepad").empty(); }), L"a hidden app can be shown again from settings");
    key({ VK_ESCAPE });

    // Reorder by dragging the last icon to the front
    auto apps = elements(dock, L"app:");
    if (apps.size() >= 2) {
        auto& last = apps.back();
        POINT from{ (last.second.left + last.second.right) / 2, (last.second.top + last.second.bottom) / 2 }, to{ apps[0].second.left + 6, from.y };
        mouse(0, from.x, from.y); Sleep(80); mouse(MOUSEEVENTF_LEFTDOWN, from.x, from.y); Sleep(50);
        glide(from, to); screenshot(L"dock-drag"); mouse(MOUSEEVENTF_LEFTUP, to.x, to.y);
        check(until([&] { auto now = elements(dock, L"app:"); return !now.empty() && now[0].first == last.first; }), L"dragging reorders the dock");
        check(until([&] { auto s = slurp(g_data + L"\\settings.json"); auto o = s.find("\"order\""); return o != std::string::npos; }, 3000), L"the order is saved");
    }
}

static POINT caption(HWND h) { RECT r = frame(h); return { r.left + (r.right - r.left) * 45 / 100, r.top + 14 }; }

static void snapping(HWND n) {
    ShowWindow(n, SW_RESTORE);
    SetForegroundWindow(n);
    RECT w = workArea();
    SetWindowPos(n, nullptr, w.left + 150, w.top + 120, 560, 380, SWP_NOZORDER);
    Sleep(600);
    UINT dpi = GetDpiForWindow(n);
    auto px = [&](int v) { return MulDiv(v, dpi, 96); };
    int gap = px(8), pad = px(20) + px(76) / 2;
    auto drag = [&](POINT to, bool shot, bool escape = false) {
        POINT a = caption(n);
        mouse(0, a.x, a.y); Sleep(100);
        mouse(MOUSEEVENTF_LEFTDOWN, a.x, a.y); Sleep(80);
        glide(a, to);
        Sleep(450);
        bool targets = shown(L"Snap targets");
        if (shot) screenshot(L"snap-preview");
        if (escape) key({ VK_ESCAPE });
        HWND over = vitrine(L"Snap targets");
        bool stole = over && GetForegroundWindow() == over;
        mouse(MOUSEEVENTF_LEFTUP, to.x, to.y);
        Sleep(900);
        return targets && !stole;
    };
    auto near_ = [](RECT a, RECT b, int d = 1) { return std::abs(a.left - b.left) <= d && std::abs(a.top - b.top) <= d && std::abs(a.right - b.right) <= d && std::abs(a.bottom - b.bottom) <= d; };
    int midX = w.left + (w.right - w.left) / 2, midY = (w.top + w.bottom) / 2;
    RECT left{ w.left + gap, w.top + gap, midX - (gap - gap / 2), w.bottom - gap };
    check(drag({ w.left + pad, midY }, true), L"snap targets appear during a drag and do not take focus");
    check(near_(frame(n), left), L"left half: wanted " + show(left) + L", got " + show(frame(n)));
    screenshot(L"snapped-left");
    check(!shown(L"Snap targets"), L"targets disappear after the drop");
    RECT quarter{ midX + gap / 2, midY, w.right - gap, w.bottom - gap };
    drag({ w.right - pad, w.bottom - pad }, false);
    RECT got = frame(n);
    check(got.right == quarter.right && got.bottom == quarter.bottom && std::abs(got.left - quarter.left) <= 1, L"bottom right quarter: got " + show(got));
    // Dropping outside every target is an ordinary move.
    RECT before = frame(n);
    POINT a = caption(n), to{ midX + px(40), midY - px(60) };
    drag(to, false);
    RECT after = frame(n), want = before;
    OffsetRect(&want, to.x - a.x, to.y - a.y);
    check(near_(after, want, 3), L"dropping outside finishes the ordinary move: wanted " + show(want) + L", got " + show(after));
    // Escape cancels.
    before = frame(n);
    drag({ w.left + pad, midY }, false, true);
    check(near_(frame(n), before, 3), L"Escape cancels the drag without snapping");
    BOOL dock = TRUE;
    SystemParametersInfoW(SPI_GETDOCKMOVING, 0, &dock, 0);
    check(!dock, L"Windows edge docking is paused, so each drag has one outcome");
    drag({ midX - px(76) / 2 - px(6), w.top + pad }, false);
    check(IsZoomed(n) != 0, L"the maximize target maximizes");
    ShowWindow(n, SW_RESTORE);
}

static void island() {
    HWND bar = vitrine(L"Vitrine Bar"), is = vitrine(L"Vitrine Island");
    check(clickOn(bar, L"island") && until([&] { return element(is, L"close") != nullptr; }), L"the island expands when clicked");
    Sleep(700);
    check(GetForegroundWindow() == is, L"the open island takes keyboard focus");
    screenshot(L"island-media-empty");
    clickOn(is, L"tab:timer");
    Sleep(500);
    check(clickOn(is, L"t5") && until([&] { return property(is, L"toggle") == L"Pause"; }), L"a timer starts from the island");
    screenshot(L"island-timer");
    clickOn(is, L"tab:system");
    Sleep(2600);
    screenshot(L"island-system");
    key({ VK_CONTROL, VK_TAB });
    check(until([&] { return element(is, L"tab:media") != nullptr; }), L"Ctrl+Tab changes module");
    key({ VK_ESCAPE });
    check(until([&] { return !element(is, L"close"); }), L"Escape collapses the island");
    Sleep(600);
    screenshot(L"island-compact-timer");
    key({ VK_CONTROL, VK_MENU, 'I' });
    bool open = until([&] { return element(is, L"close") != nullptr; });
    check(open, L"Ctrl+Alt+I opens the island");
    clickOn(is, L"tab:timer");
    Sleep(200);
    clickOn(is, L"reset");
    key({ VK_ESCAPE });
    Sleep(400);

    // Media: two players are two real Windows media sessions.
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    HANDLE one = run(self, L"--player Alpha"), two = run(self, L"--player Beta");
    HWND w1 = newWindow(L"", L"Player Alpha"), w2 = newWindow(L"", L"Player Beta");
    Sleep(1500);
    clickOn(bar, L"island");
    until([&] { return element(is, L"close") != nullptr; });
    clickOn(is, L"tab:media");
    bool both = until([&] { return elements(is, L"session").size() == 2; }, 8000);
    if (!both) { // some server images do not run the media session service
        Sleep(300);
        screenshot(L"island-media-missing");
        check(false, L"both media sessions are discovered: found " + std::to_wstring(elements(is, L"session").size()));
    } else {
        check(true, L"both media sessions are discovered");
        Sleep(500);
        screenshot(L"island-media");
        auto label = [&](const wchar_t* text) { for (auto& [i, r] : elements(is, L"label")) if (property(is, i.c_str()).find(text) != std::wstring::npos) return true; return false; };
        bool alpha = label(L"Alpha track");
        clickOn(is, L"session1");
        check(until([&] { return label(alpha ? L"Beta track" : L"Alpha track"); }), L"switching sessions shows the other player");
        check(until([&] { return property(is, L"play") == L"Pause"; }) && clickOn(is, L"play") && until([&] { return property(is, L"play") == L"Play"; }), L"pause reaches the player and its state comes back");
        check(clickOn(is, L"next") && until([&] { return label(L"track 2"); }), L"next track reaches the player");
    }
    key({ VK_ESCAPE });
    Sleep(500);
    screenshot(L"island-compact-media");
    PostMessageW(w1, WM_CLOSE, 0, 0); PostMessageW(w2, WM_CLOSE, 0, 0);
    Sleep(300);
    TerminateProcess(one, 0); TerminateProcess(two, 0);
}

static void panels() {
    HWND bar = vitrine(L"Vitrine Bar");
    clickOn(bar, L"network");
    check(until([] { return shown(L"Controls"); }), L"the control panel opens from the bar");
    Sleep(500); screenshot(L"controls"); key({ VK_ESCAPE });
    clickOn(bar, L"clock");
    check(until([] { return shown(L"Calendar"); }), L"the calendar opens from the clock");
    Sleep(500); screenshot(L"calendar"); key({ VK_ESCAPE });
    Sleep(300);
    clickOn(bar, L"go");
    check(until([] { HWND h = vitrine(L"Menu"); return h && IsWindowVisible(h); }), L"bar menus open");
    Sleep(300); screenshot(L"bar-menu"); key({ VK_ESCAPE });
}

static void widgets(const std::wstring& package) {
    if (GetFileAttributesW(package.c_str()) == INVALID_FILE_ATTRIBUTES) { skip(L"no sample package at " + package); return; }
    tell(L"--import \"" + package + L"\"");
    check(until([] { return GetFileAttributesW((g_data + L"\\widgets\\test.imported\\manifest.json").c_str()) != INVALID_FILE_ATTRIBUTES; }), L"a widget package is imported");
    HWND s = nullptr;
    until([&] { s = vitrine(L"Vitrine settings"); return s && IsWindowVisible(s); });
    Sleep(500);
    screenshot(L"settings-widgets");
    for (auto* w : { L"test.imported", L"vitrine.glance", L"vitrine.monitor" }) { tell(std::wstring(L"--place ") + w); Sleep(200); }
    key({ VK_ESCAPE });
    check(until([] { return shown(L"Imported widget") && shown(L"Glance widget"); }), L"widgets are placed on the desktop");
    key({ VK_LWIN, 'D' });
    Sleep(2500);
    screenshot(L"widgets");
    key({ VK_LWIN, 'D' });
    HWND g = vitrine(L"Glance widget");
    if (g) {
        RECT r; GetWindowRect(g, &r);
        POINT a{ r.left + 60, r.bottom - 50 }, b{ a.x - 220, a.y + 160 };
        mouse(0, a.x, a.y); Sleep(50); mouse(MOUSEEVENTF_LEFTDOWN, a.x, a.y); glide(a, b); mouse(MOUSEEVENTF_LEFTUP, b.x, b.y);
        RECT q; Sleep(300); GetWindowRect(g, &q);
        check(std::abs(q.left - (r.left - 220)) < 4, L"a widget can be moved: " + show(q));
    }
}

static void recovery() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    auto ids = processes(L"Vitrine.exe");
    if (!check(ids.size() == 1, L"one shell process is running")) return;
    HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, ids[0]);
    TerminateProcess(p, 77);
    CloseHandle(p);
    if (taskbar) check(until([&] { return IsWindowVisible(taskbar) != 0; }, 3000), L"the taskbar comes back after a crash");
    check(until([&] { auto now = processes(L"Vitrine.exe"); return now.size() == 1 && now[0] != ids[0] && shown(L"Vitrine Dock"); }, 15000), L"the guard restarts the shell after a crash");
    Sleep(1500);
    HANDLE r = run(g_bin + L"\\VitrineGuard.exe", L"--restore --quiet");
    DWORD code = 99;
    WaitForSingleObject(r, 30000);
    GetExitCodeProcess(r, &code);
    CloseHandle(r);
    check(code == 0 && processes(L"Vitrine.exe").empty(), L"recovery closes the shell");
    if (taskbar) {
        check(until([&] { return IsWindowVisible(FindWindowW(L"Shell_TrayWnd", nullptr)) != 0; }), L"recovery leaves Explorer's taskbar visible");
        APPBARDATA a{ sizeof a };
        check(!(SHAppBarMessage(ABM_GETSTATE, &a) & ABS_AUTOHIDE), L"the taskbar's own auto-hide setting is restored");
    }
    BOOL dock = FALSE;
    SystemParametersInfoW(SPI_GETDOCKMOVING, 0, &dock, 0);
    check(dock != FALSE, L"Windows edge docking is restored");
    Sleep(800);
    screenshot(L"after-recovery");
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc > 2 && !wcscmp(argv[1], L"--player")) return player(argv[2]);
    if (argc < 3) { wprintf(L"usage: e2e <folder with Vitrine.exe> <output folder> [package.vwidget]\n"); return 2; }
    winrt::init_apartment();
    g_bin = argv[1];
    g_out = argv[2];
    CreateDirectoryW(g_out.c_str(), nullptr);
    g_data = g_out + L"\\data";
    CreateDirectoryW(g_data.c_str(), nullptr);
    DeleteFileW((g_data + L"\\settings.json").c_str());
    SetEnvironmentVariableW(L"VITRINE_DATA", g_data.c_str());
    g_report = _wfopen((g_out + L"\\report.txt").c_str(), L"w, ccs=UTF-8");
    CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), g_uia.put_void());
    if (!g_uia) { say(L"FAIL", L"UI Automation is not available"); return 1; }
    startup();
    HWND n = startMenu();
    if (n) { dockStates(n); snapping(n); } else skip(L"dock states and snapping need Notepad");
    island();
    panels();
    widgets(argc > 3 ? argv[3] : L"");
    if (n) PostMessageW(n, WM_CLOSE, 0, 0);
    recovery();
    wchar_t b[100];
    swprintf(b, 100, L"%d passed, %d failed, %d skipped", g_passed, g_failed, g_skipped);
    say(L"DONE", b);
    return g_failed ? 1 : 0;
}
