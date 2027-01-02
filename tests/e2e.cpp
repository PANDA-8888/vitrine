// End-to-end checks against real apps on a live desktop. It drives the mouse and keyboard, so
// run it on a machine nobody is using. Usage: e2e <folder with Vitrine.exe> <output folder>
#include <windows.h>
#include <unknwn.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#pragma comment(lib, "shcore")
#include <shobjidl.h>
#include <dwmapi.h>
#include <uiautomation.h>
#include <wincodec.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <thread>
#include <systemmediatransportcontrolsinterop.h>
#include <winrt/windows.foundation.h>
#include <winrt/windows.foundation.collections.h>
#include <winrt/windows.media.h>
#include <winrt/windows.storage.streams.h>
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

// A short film of a part of the screen: the frames are taken first and written afterwards.
static void record(const wchar_t* name, RECT area, int ms, std::function<void()> act) {
    HDC s = GetDC(nullptr), m = CreateCompatibleDC(s);
    int w = area.right - area.left, h = area.bottom - area.top;
    std::vector<std::pair<HBITMAP, DWORD>> frames;
    std::thread t(act);
    for (ULONGLONG from = GetTickCount64(), now = from; now - from < static_cast<ULONGLONG>(ms) && frames.size() < 90; now = GetTickCount64()) {
        HBITMAP b = CreateCompatibleBitmap(s, w, h);
        auto old = SelectObject(m, b);
        BitBlt(m, 0, 0, w, h, s, area.left, area.top, SRCCOPY | CAPTUREBLT);
        SelectObject(m, old);
        frames.push_back({ b, static_cast<DWORD>(now - from) });
        DwmFlush();
    }
    t.join();
    com_ptr<IWICImagingFactory> f;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory), f.put_void());
    std::wstring dir = g_out + L"\\film-" + name;
    CreateDirectoryW(dir.c_str(), nullptr);
    for (auto& [b, at] : frames) {
        com_ptr<IWICBitmap> bmp; com_ptr<IWICStream> st; com_ptr<IWICBitmapEncoder> e; com_ptr<IWICBitmapFrameEncode> fr;
        wchar_t path[512];
        swprintf(path, 512, L"%s\\%05lu.png", dir.c_str(), at);
        f->CreateBitmapFromHBITMAP(b, nullptr, WICBitmapIgnoreAlpha, bmp.put());
        f->CreateStream(st.put());
        if (SUCCEEDED(st->InitializeFromFilename(path, GENERIC_WRITE)) && SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, e.put())) && SUCCEEDED(e->Initialize(st.get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(e->CreateNewFrame(fr.put(), nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->WriteSource(bmp.get(), nullptr))) { fr->Commit(); e->Commit(); }
        DeleteObject(b);
    }
    DeleteDC(m); ReleaseDC(nullptr, s);
}

// Build machines start small and plain. A larger screen and a picture show what people see.
static void dressUp() {
    if (!_wgetenv(L"GITHUB_ACTIONS")) return;
    SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, reinterpret_cast<void*>(static_cast<INT_PTR>(FALSE)), SPIF_SENDCHANGE); // the shell moves even where Windows does not
    DEVMODEW d{};
    d.dmSize = sizeof d;
    d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    for (auto [w, h] : { std::pair{ 1920, 1080 }, std::pair{ 1600, 900 }, std::pair{ 1440, 900 }, std::pair{ 1280, 800 } }) {
        d.dmPelsWidth = w; d.dmPelsHeight = h;
        if (ChangeDisplaySettingsW(&d, 0) == DISP_CHANGE_SUCCESSFUL) break;
    }
    Sleep(1500);
    say(L"INFO", L"screen: " + std::to_wstring(GetSystemMetrics(SM_CXSCREEN)) + L"x" + std::to_wstring(GetSystemMetrics(SM_CYSCREEN)));
    const int w = 1920, h = 1080;
    BITMAPINFOHEADER bi{ sizeof bi, w, h, 1, 32, BI_RGB };
    BITMAPFILEHEADER bf{ 0x4D42, static_cast<DWORD>(sizeof bf + sizeof bi + w * h * 4), 0, 0, sizeof bf + sizeof bi };
    std::vector<DWORD> px(w * h);
    const wchar_t* arch = _wgetenv(L"RUNNER_ARCH");
    double light = arch && !wcscmp(arch, L"ARM64") ? .42 : 1; // one machine gets a dark picture
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { // soft hills of colour
        double u = x / double(w), v = y / double(h), c[3] = { .99 - .20 * v, .66 - .16 * v, .50 + .22 * v };
        static const double hills[][7] = { { .34, .10, 3.1, .4, .93, .42, .45 }, { .46, .11, 3.9, 2.2, .78, .28, .55 }, { .58, .12, 3.3, 4.2, .52, .24, .68 }, { .72, .10, 4.3, .9, .27, .22, .66 }, { .86, .09, 3.6, 3.0, .10, .14, .45 } };
        for (auto& k : hills) {
            double line = k[0] + k[1] * std::sin(u * k[2] + k[3]) * .8 + .03 * std::sin(u * k[2] * 2.3 + k[3] * 1.7), a = 1 / (1 + std::exp(-(v - line) * 260));
            double lit = 1.22 - 1.1 * std::clamp(v - line, 0.0, .6) + .10 * std::sin(u * 2.4 + k[3]);
            for (int i = 0; i < 3; ++i) c[i] += (k[4 + i] * lit - c[i]) * a;
        }
        auto q = [](double z) { return static_cast<DWORD>(std::clamp(z, 0.0, 1.0) * 255); };
        for (double& k : c) k *= light;
        px[static_cast<size_t>(h - 1 - y) * w + x] = q(c[0]) << 16 | q(c[1]) << 8 | q(c[2]);
    }
    std::wstring path = g_out + L"\\wallpaper.bmp";
    if (FILE* f = _wfopen(path.c_str(), L"wb")) { fwrite(&bf, sizeof bf, 1, f); fwrite(&bi, sizeof bi, 1, f); fwrite(px.data(), 4, px.size(), f); fclose(f); }
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, path.data(), SPIF_SENDCHANGE);
    Sleep(1500);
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
static RECT mainScreen() { MONITORINFO mi{ sizeof mi }; GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &mi); return mi.rcMonitor; }
// The dock, and the bar over a maximized window, are only there while the pointer is at their edge.
static bool raise(const wchar_t* title) {
    RECT m = mainScreen();
    bool dock = !wcscmp(title, L"Vitrine Dock");
    int x = (m.left + m.right) / 2 + (dock ? 0 : 260), y = dock ? m.bottom - 1 : m.top;
    bool was = shown(title);
    mouse(0, x, y + (dock ? -9 : 9)); Sleep(30);
    mouse(0, x, y); Sleep(20); mouse(0, x + 2, y);
    bool up = until([&] { return shown(title); }, 4000);
    if (!was) Sleep(900); // it glides in
    return up;
}
static void away() { RECT m = mainScreen(); mouse(0, (m.left + m.right) / 2, (m.top + m.bottom) / 2); }
static bool clickOn(HWND h, const wchar_t* id, bool right = false) {
    if (h && h == vitrine(L"Vitrine Dock")) raise(L"Vitrine Dock");
    else if (h && h == vitrine(L"Vitrine Bar") && !IsWindowVisible(h)) raise(L"Vitrine Bar");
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
    // A cover of its own: a sun over waves, in two colourings.
    bool warm = title[0] == L'A';
    const int side = 300;
    BITMAPINFOHEADER bi{ sizeof bi, side, side, 1, 32, BI_RGB };
    BITMAPFILEHEADER bf{ 0x4D42, static_cast<DWORD>(sizeof bf + sizeof bi + side * side * 4), 0, 0, sizeof bf + sizeof bi };
    std::vector<uint8_t> file(bf.bfSize);
    memcpy(file.data(), &bf, sizeof bf);
    memcpy(file.data() + sizeof bf, &bi, sizeof bi);
    for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
        double v = y / double(side), sun = std::hypot(x - 150.0, y - 120.0), wave = std::sin(x / 34.0 + y / 9.0);
        double rgb[3] = { warm ? 250 - 90 * v : 40 + 60 * v, warm ? 120 - 70 * v : 190 - 110 * v, warm ? 90 + 120 * v : 235 - 20 * v };
        if (sun < 62) { rgb[0] = 255; rgb[1] = warm ? 225 : 250; rgb[2] = warm ? 150 : 255; }
        if (v > .62 && wave > .1) for (double& k : rgb) k *= .62;
        uint8_t* p = &file[bf.bfOffBits + (static_cast<size_t>(side - 1 - y) * side + x) * 4];
        for (int k = 0; k < 3; ++k) p[k] = static_cast<uint8_t>(rgb[2 - k]);
        p[3] = 255;
    }
    winrt::Windows::Storage::Streams::InMemoryRandomAccessStream cover;
    winrt::Windows::Storage::Streams::DataWriter writer(cover);
    writer.WriteBytes(file);
    writer.StoreAsync().get();
    writer.DetachStream();
    cover.Seek(0);
    d.Thumbnail(winrt::Windows::Storage::Streams::RandomAccessStreamReference::CreateFromStream(cover));
    publish();
    c.PlaybackStatus(MediaPlaybackStatus::Playing);
    // A time line that can be dragged. Like real players it answers a jump slowly and reports it more than once.
    auto time = [&](double at) {
        using namespace std::chrono;
        SystemMediaTransportControlsTimelineProperties t;
        t.StartTime({}); t.MinSeekTime({});
        t.EndTime(seconds(200)); t.MaxSeekTime(seconds(200));
        t.Position(duration_cast<winrt::Windows::Foundation::TimeSpan>(duration<double>(at)));
        c.UpdateTimelineProperties(t);
    };
    time(20);
    c.PlaybackPositionChangeRequested([&](auto&&, PlaybackPositionChangeRequestedEventArgs const& a) {
        double to = std::chrono::duration<double>(a.RequestedPlaybackPosition()).count();
        SetPropW(h, L"Jumps", reinterpret_cast<HANDLE>(reinterpret_cast<INT_PTR>(GetPropW(h, L"Jumps")) + 1));
        SetPropW(h, L"At", reinterpret_cast<HANDLE>(static_cast<INT_PTR>(to + 1)));
        Sleep(120);
        for (int i = 0; i < 6; ++i) { time(to); Sleep(15); }
    });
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

static UINT_PTR taskbarState() { APPBARDATA a{ sizeof a }; return SHAppBarMessage(ABM_GETSTATE, &a); }
static UINT_PTR g_taskbarBefore;
// Windows' transparency effects: on is 1, off is 0.
static DWORD transparency() { DWORD v = 1, n = sizeof v; RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &v, &n); return v; }
static DWORD g_transparencyBefore;

static void clearDesktop() { // the test machine's own console windows would cover everything
    EnumWindows([](HWND h, LPARAM) -> BOOL { wchar_t c[64] = {}; GetClassNameW(h, c, 64); if (IsWindowVisible(h) && (!wcscmp(c, L"ConsoleWindowClass") || !wcscmp(c, L"CASCADIA_HOSTING_WINDOW_CLASS"))) ShowWindowAsync(h, SW_MINIMIZE); return TRUE; }, 0);
    Sleep(600);
    key({ VK_ESCAPE }); // closes the Windows Start menu when it opened by itself
    Sleep(600);
}

// GitHub's machines open notices and consoles of their own at any moment. They would cover the pictures.
// The Arm image of GitHub starts wsl.exe by itself, whose console takes the keyboard. The
// report names the program behind it, so a start by Vitrine would not go unnoticed.
static void stopWsl() {
    if (!_wgetenv(L"GITHUB_ACTIONS")) return;
    std::thread([] {
        for (;; Sleep(100)) {
            auto found = processes(L"wsl.exe");
            if (found.empty()) continue;
            std::vector<PROCESSENTRY32W> all;
            HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            PROCESSENTRY32W e{ sizeof e };
            for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) all.push_back(e);
            CloseHandle(s);
            for (DWORD id : found) {
                std::wstring chain;
                DWORD at = id;
                for (int i = 0; i < 5; ++i) {
                    auto it = std::find_if(all.begin(), all.end(), [&](auto& x) { return x.th32ProcessID == at; });
                    if (it == all.end()) { chain += L" < (ended)"; break; }
                    chain += (i ? L" < " : L"") + std::wstring(it->szExeFile);
                    at = it->th32ParentProcessID;
                }
                if (HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id)) {
                    if (TerminateProcess(h, 0)) say(L"NOTE", L"stopped a console of the test machine: " + chain);
                    WaitForSingleObject(h, 2000);
                    CloseHandle(h);
                }
            }
        }
    }).detach();
}

static void tidy() {
    if (!_wgetenv(L"GITHUB_ACTIONS")) return;
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        wchar_t c[64] = {};
        DWORD pid = 0;
        GetClassNameW(h, c, 64);
        GetWindowThreadProcessId(h, &pid);
        if (IsWindowVisible(h) && pid != static_cast<DWORD>(p) && (!wcscmp(c, L"#32770") || !wcscmp(c, L"ConsoleWindowClass") || !wcscmp(c, L"CASCADIA_HOSTING_WINDOW_CLASS"))) ShowWindowAsync(h, SW_HIDE);
        return TRUE;
    }, static_cast<LPARAM>(shell));
    Sleep(300);
}

static std::wstring dockId(const wchar_t* part);

static void startup() {
    clearDesktop();
    dressUp();
    HWND f = GetForegroundWindow();
    wchar_t t[200] = {}, c[100] = {};
    GetWindowTextW(f, t, 200);
    GetClassNameW(f, c, 100);
    say(L"INFO", std::wstring(L"in front before the test: ") + c + L" \"" + t + L"\"");
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    g_taskbarBefore = taskbarState();
    g_transparencyBefore = transparency();
    HANDLE p = run(g_bin + L"\\Vitrine.exe", L"");
    CloseHandle(p);
    away();
    check(until([] { return shown(L"Vitrine Dock") && shown(L"Vitrine Bar") && shown(L"Vitrine Island"); }, 15000), L"dock, bar and notch open");
    check(until([] { return !processes(L"VitrineGuard.exe").empty(); }), L"recovery guard is running");
    if (taskbar) check(until([&] { return !IsWindowVisible(taskbar); }), L"Windows taskbar is hidden");
    check(until([] { return elements(vitrine(L"Vitrine Dock"), L"app:").size() >= 2; }, 20000), L"dock shows installed pinned apps");
    check(until([] { return !dockId(L"vitrine.files").empty() && !dockId(L"vitrine.system").empty() && !dockId(L"vitrine.text").empty(); }) && dockId(L"microsoft.windows.explorer").empty() && dockId(L"immersivecontrolpanel").empty(), L"Files, Settings and Text Editor stand in the dock instead of the Windows apps");
    RECT w = workArea();
    HMONITOR m = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{ sizeof mi };
    GetMonitorInfoW(m, &mi);
    check(until([&] { w = workArea(); return w.top > 0 && w.bottom == mi.rcMonitor.bottom; }), L"the bar keeps its strip and the dock takes none: work area " + show(w));
    check(until([] { return !shown(L"Vitrine Dock"); }), L"the dock slides away by itself");
    Sleep(1500);
    screenshot(L"desktop");
    HWND dock = vitrine(L"Vitrine Dock");
    RECT m2 = mainScreen(), area{ m2.left + (m2.right - m2.left) / 2 - 480, m2.bottom - 200, m2.left + (m2.right - m2.left) / 2 + 480, m2.bottom };
    bool up = false;
    tidy();
    record(L"dock", area, 2600, [&] {
        up = raise(L"Vitrine Dock");
        winrt::init_apartment();
        POINT p{ area.left + 300, m2.bottom - 36 };
        glide({ (area.left + area.right) / 2, m2.bottom - 2 }, p, 20, 12); glide(p, { p.x + 300, p.y }, 50, 12);
    });
    check(up, L"the dock rises when the pointer rests at the bottom edge");
    auto icons = elements(dock, L"app:");
    if (!icons.empty()) { RECT r = icons[icons.size() / 2].second; mouse(0, (r.left + r.right) / 2, r.bottom - 30); Sleep(700); }
    screenshot(L"dock");
    away();
    check(until([] { return !shown(L"Vitrine Dock"); }), L"the dock leaves when the pointer does");
}

static HWND appWindow(const wchar_t* id) {
    struct Find { const wchar_t* id; HWND h; } f{ id, nullptr };
    EnumWindows([](HWND h, LPARAM p) -> BOOL { auto* f = reinterpret_cast<Find*>(p); if (GetPropW(h, f->id)) { f->h = h; return FALSE; } return TRUE; }, reinterpret_cast<LPARAM>(&f));
    return f.h;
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
    HWND own = nullptr;
    check(until([&] { own = appWindow(L"Vitrine.Text"); return own && IsWindowVisible(own); }, 15000), L"searching for Notepad finds and opens Text Editor, which replaces it");
    check(until([] { return !shown(L"Start"); }), L"Start closes after launching");
    check(until([] { return !dockId(L"vitrine.text").empty(); }), L"Text Editor has its own place in the dock");
    if (own) PostMessageW(own, WM_CLOSE, 0, 0);
    until([] { return processes(L"VitrineText.exe").empty(); });
    // The tests of the dock and of snapping use a window that is not ours.
    ShellExecuteW(nullptr, L"open", L"notepad.exe", nullptr, nullptr, SW_SHOWNORMAL);
    HWND n = newWindow(L"Notepad", L"Notepad", 25000);
    check(n != nullptr, L"the Notepad of Windows still opens");
    if (n) SetForegroundWindow(n);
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
    check(pick(L"Hide from Dock") && until([&] { return dockId(L"notepad").empty(); }), L"an app can be hidden while it runs");
    until([] { return slurp(g_data + L"\\settings.json").find("otepad") != std::string::npos; }, 3000);
    check(slurp(g_data + L"\\settings.json").find("otepad") != std::string::npos, L"the hidden app is saved");
    std::vector<std::wstring> before;
    for (auto& [i, r] : elements(dock, L"app:")) before.push_back(i);
    tell(L"--settings dock");
    HWND set = nullptr;
    check(until([&] { set = vitrine(L"Desktop Settings"); return set && IsWindowVisible(set); }), L"settings open");
    Sleep(300);
    screenshot(L"settings-dock");
    std::wstring own; // the settings window's own dock icon
    until([&] { for (auto& [i, r] : elements(dock, L"app:")) if (std::find(before.begin(), before.end(), i) == before.end() && property(dock, i.c_str()).find(L"Desktop Settings") != std::wstring::npos) own = i; return !own.empty(); });
    clickOn(set, L"page:general"); Sleep(500); screenshot(L"settings-general"); clickOn(set, L"page:dock"); Sleep(400);
    std::wstring showId;
    for (auto& [i, r] : elements(set, L"show:")) showId = i;
    check(!showId.empty() && clickOn(set, showId.c_str()) && until([&] { return !dockId(L"notepad").empty(); }), L"a hidden app can be shown again from settings");
    key({ VK_ESCAPE });
    check(!own.empty() && until([&] { return !element(dock, own.c_str()); }), L"settings leaves the dock when it closes");
    Sleep(600);
    // Reorder by dragging the last icon to the front
    raise(L"Vitrine Dock");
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

static POINT caption(HWND h) { RECT r = frame(h); return { r.right - MulDiv(160, GetDpiForWindow(h), 96), r.top + MulDiv(14, GetDpiForWindow(h), 96) }; } // clear of tabs and of the window buttons

// With an app on the whole screen, the bar and the notch step aside until the pointer asks for them.
static void hiding(HWND n) {
    away();
    RECT m = mainScreen(), r{};
    auto gone = [] { return !shown(L"Vitrine Bar") && !shown(L"Vitrine Island"); };
    bool hid = until(gone);
    GetWindowRect(n, &r);
    check(hid && r.top <= m.top && r.bottom >= m.bottom, L"a maximized window fills the screen and the bar and notch leave: " + show(r));
    Sleep(600);
    screenshot(L"maximized");
    RECT area{ m.left + (m.right - m.left) / 2 - 480, m.top, m.left + (m.right - m.left) / 2 + 480, m.top + 200 };
    bool up = false;
    record(L"bar", area, 1500, [&] { up = raise(L"Vitrine Bar"); });
    check(up && shown(L"Vitrine Island"), L"the bar and notch return when the pointer rests at the top edge");
    screenshot(L"maximized-bar");
    HWND bar = vitrine(L"Vitrine Bar");
    check(clickOn(bar, L"clock") && until([] { return shown(L"Calendar"); }), L"the returned bar can be used");
    Sleep(700);
    check(shown(L"Vitrine Bar"), L"the bar stays while its panel is open");
    screenshot(L"maximized-calendar");
    key({ VK_ESCAPE });
    away();
    check(until(gone), L"they leave again with the pointer");
    ShowWindow(n, SW_RESTORE);
    check(until([] { return shown(L"Vitrine Bar") && shown(L"Vitrine Island"); }), L"they stay once the window is smaller again");
    check(until([] { return workArea().top > 0; }), L"and the bar has its strip of the screen back");
    ShowWindow(n, SW_MAXIMIZE);
    check(until(gone), L"maximizing without a drag hides them too");
}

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
        bool targets = until([] { return shown(L"Snap targets"); }, 3000); // Notepad can be slow to start moving
        Sleep(450);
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
    hiding(n);
    ShowWindow(n, SW_RESTORE);
    Sleep(600);

    // A second monitor, with its own scale: across, snap there, and back.
    struct Other { HMONITOR first, second; } mon{ MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), nullptr };
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL { auto& o = *reinterpret_cast<Other*>(p); if (m != o.first) o.second = m; return TRUE; }, reinterpret_cast<LPARAM>(&mon));
    if (!mon.second) { say(L"NOTE", L"one monitor, so snapping across monitors was not tried"); return; }
    for (HMONITOR m : { mon.second, mon.first }) {
        MONITORINFO mi{ sizeof mi };
        GetMonitorInfoW(m, &mi);
        UINT d = 96, d2 = 96;
        GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &d, &d2);
        RECT a = mi.rcWork;
        int g = MulDiv(8, d, 96), in = MulDiv(20, d, 96) + MulDiv(76, d, 96) / 2, mid = a.left + (a.right - a.left) / 2;
        check(drag({ a.left + in, (a.top + a.bottom) / 2 }, false), L"snap targets follow to a monitor at " + std::to_wstring(d * 100 / 96) + L"%");
        RECT half{ a.left + g, a.top + g, mid - (g - g / 2), a.bottom - g };
        check(near_(frame(n), half, 2), L"left half there: wanted " + show(half) + L", got " + show(frame(n)));
        screenshot(m == mon.second ? L"snapped-second-monitor" : L"snapped-back");
    }
}

static void island() {
    HWND bar = vitrine(L"Vitrine Bar"), is = vitrine(L"Vitrine Island");
    RECT m = mainScreen(), area{ m.left + (m.right - m.left) / 2 - 300, m.top, m.left + (m.right - m.left) / 2 + 300, m.top + 320 };
    RECT b{};
    until([&] { auto e = element(bar, L"island"); return e && SUCCEEDED(e->get_CurrentBoundingRectangle(&b)) && b.right > b.left; });
    record(L"notch", area, 2600, [&] { click({ (b.left + b.right) / 2, (b.top + b.bottom) / 2 }); Sleep(1000); click({ m.left + (m.right - m.left) / 2, m.bottom - 260 }); });
    check(until([&] { return !element(is, L"close"); }), L"a click beside the open notch shrinks it again");
    Sleep(400);
    check(clickOn(bar, L"island") && until([&] { return element(is, L"close") != nullptr; }), L"the notch grows into its panel when clicked");
    Sleep(700);
    for (int i = 0; i < 3 && !element(is, L"close"); ++i) { // a build machine opened a window of its own over it
        say(L"NOTE", L"the notch was closed by another window, opening it again");
        clickOn(bar, L"island");
        Sleep(900);
    }
    check(GetForegroundWindow() == is, L"the open notch takes keyboard focus");
    screenshot(L"island-media-empty");
    clickOn(is, L"tab:timer");
    Sleep(500);
    check(clickOn(is, L"t5") && until([&] { return property(is, L"toggle") == L"Pause"; }), L"a timer starts from the notch");
    screenshot(L"island-timer");
    clickOn(is, L"tab:system");
    Sleep(9000); // the graphs need some history
    screenshot(L"island-system");
    if (!element(is, L"close")) { // another program's window took the focus, which closes the island
        say(L"NOTE", L"the island was closed by another window, opening it again");
        clickOn(bar, L"island");
        until([&] { return element(is, L"close") != nullptr; });
        clickOn(is, L"tab:system"); Sleep(500);
    }
    key({ VK_CONTROL, VK_TAB });
    check(until([&] { return element(is, L"tab:media") != nullptr; }), L"Ctrl+Tab changes module");
    key({ VK_ESCAPE });
    check(until([&] { return !element(is, L"close"); }), L"Escape shrinks the notch");
    Sleep(600);
    screenshot(L"island-compact-timer");
    key({ VK_CONTROL, VK_MENU, 'I' });
    bool open = until([&] { return element(is, L"close") != nullptr; });
    check(open, L"Ctrl+Alt+I opens the notch");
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
        // The island closes when another window takes the focus, as it should. Build machines open
        // such windows at any moment (a WSL update notice, for example), so open it again if needed.
        auto open = [&] {
            if (element(is, L"close")) return;
            say(L"NOTE", L"the island was closed by another window, opening it again");
            clickOn(bar, L"island");
            until([&] { return element(is, L"close") != nullptr; });
            clickOn(is, L"tab:media");
            until([&] { return elements(is, L"session").size() == 2; });
            Sleep(500);
        };
        open();
        bool alpha = label(L"Alpha track");
        clickOn(is, L"session1");
        check(until([&] { return label(alpha ? L"Beta track" : L"Alpha track"); }), L"switching sessions shows the other player");
        open();
        check(until([&] { return property(is, L"play") == L"Pause"; }) && clickOn(is, L"play") && until([&] { return property(is, L"play") == L"Play"; }), L"pause reaches the player and its state comes back");
        open();
        check(clickOn(is, L"next") && until([&] { return label(L"track 2"); }), L"next track reaches the player");
        // Dragging the time line: the song jumps once, when the button is let go.
        open();
        HWND player = label(L"Alpha track") ? w1 : w2;
        auto number = [&](const wchar_t* name) { return static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(player, name))); };
        auto line = [&] { RECT q{}; if (auto e = element(is, L"seek")) e->get_CurrentBoundingRectangle(&q); return q; };
        auto shell = processes(L"Vitrine.exe");
        RECT q{};
        if (check(until([&] { q = line(); return q.right > q.left; }), L"the time line can be dragged")) {
            auto at = [&](double f) { return POINT{ static_cast<LONG>(q.left + (q.right - q.left) * f), (q.top + q.bottom) / 2 }; };
            int before = number(L"Jumps"), during = 0;
            record(L"seek", area, 2600, [&] {
                mouse(0, at(.15).x, at(.15).y); Sleep(300);
                mouse(MOUSEEVENTF_LEFTDOWN, at(.15).x, at(.15).y);
                glide(at(.15), at(.8), 120, 8);
                Sleep(300);
                during = number(L"Jumps") - before;
                mouse(MOUSEEVENTF_LEFTUP, at(.8).x, at(.8).y);
            });
            bool there = until([&] { return std::abs(number(L"At") - 161) < 12; }, 3000);
            check(!during && there && number(L"Jumps") - before == 1, L"a drag along the time line jumps once, on release: " + std::to_wstring(during) + L" during, " + std::to_wstring(number(L"Jumps") - before) + L" in all, at second " + std::to_wstring(number(L"At") - 1));
            screenshot(L"island-seek");
            for (int i = 0; i < 25; ++i) { // as fast as a hand can go, while the player is still answering
                open();
                double a = .1 + .03 * i, b = .9 - .03 * i;
                mouse(0, at(a).x, at(a).y); mouse(MOUSEEVENTF_LEFTDOWN, at(a).x, at(a).y);
                glide(at(a), at(b), 30, 3);
                mouse(MOUSEEVENTF_LEFTUP, at(b).x, at(b).y);
                if (i % 5 == 4) clickOn(is, L"next");
            }
            Sleep(1500);
            check(processes(L"Vitrine.exe") == shell, L"the shell survives 25 fast drags in a row");
            ULONGLONG asked = GetTickCount64();
            bool answers = element(is, L"close") != nullptr || element(bar, L"island") != nullptr;
            check(answers && GetTickCount64() - asked < 500, L"and it still answers at once");
        }
    }
    key({ VK_ESCAPE });
    Sleep(500);
    screenshot(L"island-compact-media");
    if (both) { // the last check paused it
        clickOn(bar, L"island");
        until([&] { return element(is, L"play") != nullptr; });
        if (property(is, L"play") == L"Play") clickOn(is, L"play");
        check(until([&] { return property(is, L"play") == L"Pause"; }), L"play reaches the player");
        key({ VK_ESCAPE });
        Sleep(700);
    }
    record(L"music", { m.left + (m.right - m.left) / 2 - 240, m.top, m.left + (m.right - m.left) / 2 + 240, m.top + 260 }, 4600, [&] {
        Sleep(1500);
        click({ (b.left + b.right) / 2, (b.top + b.bottom) / 2 });
        Sleep(1900);
        click({ m.left + (m.right - m.left) / 2, m.bottom - 260 });
    });
    PostMessageW(w1, WM_CLOSE, 0, 0); PostMessageW(w2, WM_CLOSE, 0, 0);
    Sleep(300);
    TerminateProcess(one, 0); TerminateProcess(two, 0);
}

static void panels() {
    HWND bar = vitrine(L"Vitrine Bar"), taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    clickOn(bar, L"tray");
    check(until([&] { return IsWindowVisible(taskbar) != 0; }), L"the tray button brings up Windows' notification icons");
    check(until([] { HWND h = FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr); return h && IsWindowVisible(h); }, 4000), L"the hidden icons open");
    Sleep(500); screenshot(L"tray");
    key({ VK_ESCAPE });
    SetForegroundWindow(bar);
    check(until([&] { return !IsWindowVisible(taskbar); }, 20000), L"the Windows taskbar hides again afterwards");
    clickOn(bar, L"network");
    check(until([] { return shown(L"Controls"); }), L"the control panel opens from the bar");
    Sleep(500); screenshot(L"controls"); key({ VK_ESCAPE });
    clickOn(bar, L"clock");
    check(until([] { return shown(L"Calendar"); }), L"the calendar opens from the clock");
    Sleep(500); screenshot(L"calendar"); key({ VK_ESCAPE });
    Sleep(300);
    clickOn(bar, L"go");
    check(until([] { HWND h = vitrine(L"Menu"); return h && IsWindowVisible(h); }), L"bar menus open");
    Sleep(400); screenshot(L"bar-menu"); key({ VK_ESCAPE });
    Sleep(300);
    RECT m = mainScreen();
    RECT c{};
    if (auto e = element(bar, L"clock")) e->get_CurrentBoundingRectangle(&c);
    record(L"calendar", { m.right - 420, m.top, m.right, m.top + 580 }, 2000, [&] { click({ (c.left + c.right) / 2, (c.top + c.bottom) / 2 }); Sleep(900); click({ m.left + 300, m.bottom - 260 }); });
    until([] { return !shown(L"Calendar"); });
    // One click goes straight from one thing in the bar to the next.
    auto menuAt = [&](const wchar_t* id) {
        struct Look { RECT item; float scale; bool found; } look{ {}, GetDpiForWindow(bar) / 96.f, false };
        if (auto e = element(bar, id)) e->get_CurrentBoundingRectangle(&look.item);
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            auto& k = *reinterpret_cast<Look*>(p);
            wchar_t t[32] = {}, c[32] = {};
            GetWindowTextW(h, t, 32); GetClassNameW(h, c, 32);
            RECT r{};
            if (IsWindowVisible(h) && !wcscmp(t, L"Menu") && !wcscmp(c, L"VitrineWindow") && !(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT) && GetWindowRect(h, &r) && std::abs(r.left + 30 * k.scale - k.item.left) < 8) k.found = true;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&look));
        return look.found;
    };
    auto open = [](const wchar_t* title) { HWND h = vitrine(title); return h && IsWindowVisible(h) && !(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TRANSPARENT); };
    clickOn(bar, L"sound");
    bool first = until([&] { return open(L"Controls"); });
    Sleep(500);
    clickOn(bar, L"clock");
    check(first && until([&] { return open(L"Calendar") && !open(L"Controls"); }, 1500), L"with the volume open, a click on the clock opens the calendar");
    Sleep(500);
    clickOn(bar, L"sound");
    check(until([&] { return open(L"Controls") && !open(L"Calendar"); }, 1500), L"and a click on the volume goes back");
    Sleep(500);
    clickOn(bar, L"menu");
    check(until([&] { return menuAt(L"menu") && !open(L"Controls"); }, 1500), L"a click on the Windows logo closes the volume and opens its menu");
    for (auto* id : { L"app", L"file", L"edit", L"view", L"go", L"menu", L"file" }) {
        if (!element(bar, id)) continue;
        Sleep(450);
        clickOn(bar, id);
        Sleep(150);
        check(until([&] { return menuAt(id); }, 1500), std::wstring(L"the next click opens the menu of ") + id);
    }
    Sleep(400);
    clickOn(bar, L"clock");
    check(until([&] { return open(L"Calendar") && !open(L"Menu"); }, 1500), L"a click on the clock closes a menu and opens the calendar");
    Sleep(400);
    clickOn(bar, L"island");
    check(until([&] { return element(vitrine(L"Vitrine Island"), L"close") && !open(L"Calendar"); }, 2000), L"a click on the notch closes the calendar and opens the notch");
    Sleep(500);
    clickOn(bar, L"go");
    check(until([&] { return menuAt(L"go") && !element(vitrine(L"Vitrine Island"), L"close"); }, 2000), L"a click on a menu closes the notch and opens the menu");
    Sleep(400);
    clickOn(bar, L"go");
    check(until([&] { return !open(L"Menu"); }, 1500), L"a second click closes the menu");
    Sleep(300);
    record(L"switch", { m.left, m.top, m.left + 620, m.top + 420 }, 3000, [&] { clickOn(bar, L"menu"); Sleep(500); clickOn(bar, L"file"); Sleep(500); clickOn(bar, L"view"); });
    key({ VK_ESCAPE });
    Sleep(400);
    int mid = (m.left + m.right) / 2;
    record(L"start", { mid - 480, m.bottom - 800, mid + 480, m.bottom }, 3600, [&] {
        raise(L"Vitrine Dock"); Sleep(500);
        clickOn(vitrine(L"Vitrine Dock"), L"start"); Sleep(1200);
        click({ m.left + 300, m.bottom - 260 });
    });
    until([] { return !shown(L"Start"); });
}

// The same parts in the light appearance, for the pictures.
static void lightMode() {
    HWND bar = vitrine(L"Vitrine Bar"), s = nullptr;
    tell(L"--settings general");
    until([&] { s = vitrine(L"Desktop Settings"); return s && IsWindowVisible(s); });
    Sleep(600);
    check(clickOn(s, L"choice:Appearance:light"), L"the light appearance can be chosen");
    Sleep(700);
    screenshot(L"light-settings");
    key({ VK_ESCAPE });
    clickOn(vitrine(L"Vitrine Dock"), L"start");
    until([] { return shown(L"Start"); });
    Sleep(1200);
    screenshot(L"light-start");
    key({ VK_ESCAPE });
    Sleep(300);
    clickOn(bar, L"clock"); Sleep(800); screenshot(L"light-calendar"); key({ VK_ESCAPE });
    Sleep(300);
    clickOn(bar, L"controls"); Sleep(700); screenshot(L"light-controls"); key({ VK_ESCAPE });
    Sleep(300);
}

static std::vector<HWND> g_minimized; // other programs' windows, put back at the end

static void widgets(const std::wstring& package) {
    if (GetFileAttributesW(package.c_str()) == INVALID_FILE_ATTRIBUTES) { skip(L"no sample package at " + package); return; }
    tell(L"--import \"" + package + L"\"");
    check(until([] { return GetFileAttributesW((g_data + L"\\widgets\\test.imported\\manifest.json").c_str()) != INVALID_FILE_ATTRIBUTES; }), L"a widget package is imported");
    HWND s = nullptr;
    until([&] { s = vitrine(L"Desktop Settings"); return s && IsWindowVisible(s); });
    Sleep(500);
    screenshot(L"settings-widgets");
    for (auto* w : { L"test.imported", L"vitrine.glance", L"vitrine.monitor" }) { tell(std::wstring(L"--place ") + w); Sleep(200); }
    key({ VK_ESCAPE });
    check(until([] { return shown(L"Imported widget") && shown(L"Glance widget"); }), L"widgets are placed on the desktop");
    auto onTop = [] { HWND g = vitrine(L"Glance widget"); RECT r{}; GetWindowRect(g, &r); return WindowFromPoint({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }) == g; };
    EnumWindows([](HWND h, LPARAM) -> BOOL { if (IsWindowVisible(h) && (GetWindowLongW(h, GWL_STYLE) & WS_MINIMIZEBOX) && !IsIconic(h)) { g_minimized.push_back(h); ShowWindowAsync(h, SW_MINIMIZE); } return TRUE; }, 0);
    check(until(onTop), L"widgets show on the desktop when windows are minimized");
    key({ VK_LWIN, 'D' });
    Sleep(1500);
    if (!check(until(onTop), L"widgets stay visible with Show desktop")) {
        auto name = [](HWND h) { wchar_t c[80] = {}; if (h) GetClassNameW(h, c, 80); return std::wstring(c); };
        RECT r{}; GetWindowRect(vitrine(L"Glance widget"), &r);
        say(L"NOTE", L"in front: " + name(GetForegroundWindow()) + L", over the widget: " + name(WindowFromPoint({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 })));
    }
    screenshot(L"widgets");
    HWND g = vitrine(L"Glance widget");
    if (g) {
        RECT r; GetWindowRect(g, &r);
        POINT a{ r.left + 60, r.bottom - 50 }, b{ a.x - 220, a.y + 160 };
        mouse(0, a.x, a.y); Sleep(50); mouse(MOUSEEVENTF_LEFTDOWN, a.x, a.y); glide(a, b); mouse(MOUSEEVENTF_LEFTUP, b.x, b.y);
        RECT q; Sleep(300); GetWindowRect(g, &q);
        check(std::abs(q.left - (r.left - 220)) < 4, L"a widget can be moved: " + show(q));
    }
    key({ VK_LWIN, 'D' });
    Sleep(800);
}

static void recovery() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    auto ids = processes(L"Vitrine.exe");
    if (!check(ids.size() == 1, L"one shell process is running")) return;
    HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, ids[0]);
    TerminateProcess(p, 77);
    CloseHandle(p);
    if (taskbar) check(until([&] { return IsWindowVisible(taskbar) != 0; }, 3000), L"the taskbar comes back after a crash");
    if (!g_transparencyBefore) check(until([] { return transparency() == 0; }, 3000), L"a crash puts the transparency effects back too");
    check(until([&] { auto now = processes(L"Vitrine.exe"); return now.size() == 1 && now[0] != ids[0] && shown(L"Vitrine Bar"); }, 15000), L"the guard restarts the shell after a crash");
    check(until([] { return transparency() == 1; }), L"and glass has its transparency effects again");
    Sleep(1500);
    HANDLE r = run(g_bin + L"\\VitrineGuard.exe", L"--restore --quiet");
    DWORD code = 99;
    WaitForSingleObject(r, 30000);
    GetExitCodeProcess(r, &code);
    CloseHandle(r);
    check(code == 0 && processes(L"Vitrine.exe").empty(), L"recovery closes the shell");
    if (taskbar) {
        check(until([&] { return IsWindowVisible(FindWindowW(L"Shell_TrayWnd", nullptr)) != 0; }), L"recovery leaves Explorer's taskbar visible");
        check(until([] { return taskbarState() == g_taskbarBefore; }), L"the taskbar's own auto-hide setting is restored");
    }
    BOOL dock = FALSE;
    SystemParametersInfoW(SPI_GETDOCKMOVING, 0, &dock, 0);
    check(dock != FALSE, L"Windows edge docking is restored");
    check(until([] { return transparency() == g_transparencyBefore; }), std::wstring(L"Windows transparency effects are as they were before, ") + (g_transparencyBefore ? L"on" : L"off"));
    Sleep(800);
    screenshot(L"after-recovery");
}

// Opening and closing in the ordinary way, with the transparency effects off and then on beforehand.
static void openAndClose() {
    const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    auto ended = [] { return processes(L"Vitrine.exe").empty() && processes(L"VitrineGuard.exe").empty(); };
    until(ended, 15000);
    for (DWORD before : { 0ul, 1ul }) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key, L"EnableTransparency", REG_DWORD, &before, sizeof before);
        CloseHandle(run(g_bin + L"\\Vitrine.exe", L""));
        bool on = until([] { return shown(L"Vitrine Bar") && transparency() == 1; }, 15000);
        Sleep(1000);
        tell(L"--quit");
        bool gone = until(ended, 15000);
        check(on && gone && transparency() == before, std::wstring(L"transparency effects that were ") + (before ? L"on" : L"off") + L" are on while it runs and " + (before ? L"on" : L"off") + L" after it closes");
    }
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"EnableTransparency", REG_DWORD, &g_transparencyBefore, sizeof g_transparencyBefore);
}

// ---- File manager ----------------------------------------------------------------------

static void put(const std::wstring& path, const char* text) { if (FILE* f = _wfopen(path.c_str(), L"wb")) { fputs(text, f); fclose(f); } }
static bool exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static HWND filesWindow() { HWND out = nullptr; EnumWindows([](HWND h, LPARAM p) -> BOOL { if (GetPropW(h, L"Vitrine.Files")) { *reinterpret_cast<HWND*>(p) = h; return FALSE; } return TRUE; }, reinterpret_cast<LPARAM>(&out)); return out; }

static void fileManager() {
    std::wstring root = g_out + L"\\files";
    for (auto* d : { L"", L"\\alpha", L"\\alpha\\deep", L"\\beta" }) CreateDirectoryW((root + d).c_str(), nullptr);
    put(root + L"\\notes.txt", "The quick preview shows this text.\n");
    put(root + L"\\report.txt", "report");
    put(root + L"\\alpha\\deep\\needle-one.txt", "x");
    put(root + L"\\alpha\\needle-two.md", "x");
    CloseHandle(run(g_bin + L"\\VitrineFiles.exe", L"\"" + root + L"\""));
    HWND f = nullptr;
    if (!check(until([&] { f = filesWindow(); return f && IsWindowVisible(f); }, 15000), L"the file manager opens")) return;
    auto item = [&](const std::wstring& path) { return L"item:" + path; };
    auto has = [&](const std::wstring& path) { return until([&] { return element(f, item(path).c_str()) != nullptr; }, 8000); };
    check(has(root + L"\\notes.txt") && has(root + L"\\alpha"), L"it lists real files and folders");
    clickOn(f, item(root + L"\\notes.txt").c_str());
    Sleep(900);
    screenshot(L"files");
    key({ VK_SPACE }); Sleep(500); screenshot(L"files-quick-preview"); key({ VK_ESCAPE });
    // Open a folder, then go back
    clickOn(f, item(root + L"\\alpha").c_str());
    key({ VK_RETURN });
    check(has(root + L"\\alpha\\needle-two.md"), L"Enter opens a folder");
    key({ VK_MENU, VK_LEFT });
    check(has(root + L"\\notes.txt"), L"Alt+Left goes back");
    // Copy and paste into another folder, then again for a conflict
    clickOn(f, item(root + L"\\notes.txt").c_str());
    key({ VK_CONTROL, 'C' });
    clickOn(f, item(root + L"\\beta").c_str());
    key({ VK_RETURN });
    until([&] { return element(f, item(root + L"\\notes.txt").c_str()) == nullptr; });
    key({ VK_CONTROL, 'V' });
    check(until([&] { return exists(root + L"\\beta\\notes.txt"); }), L"copy and paste copies a file");
    check(has(root + L"\\beta\\notes.txt"), L"the copy appears in the list");
    // New folder and rename
    key({ VK_CONTROL, VK_SHIFT, 'N' });
    check(until([&] { return element(f, L"rename") != nullptr; }, 8000) && exists(root + L"\\beta\\New folder"), L"a new folder is made and ready to name");
    Sleep(200);
    type(L"Renamed");
    key({ VK_RETURN });
    check(until([&] { return exists(root + L"\\beta\\Renamed"); }), L"inline rename works");
    has(root + L"\\beta\\notes.txt");
    Sleep(500);
    clickOn(f, item(root + L"\\beta\\notes.txt").c_str());
    key({ VK_DELETE });
    check(until([&] { return !exists(root + L"\\beta\\notes.txt"); }, 10000), L"Delete moves the file to the Recycle Bin");
    SHQUERYRBINFO rb{ sizeof rb };
    SHQueryRecycleBinW(root.substr(0, 3).c_str(), &rb);
    check(rb.i64NumItems > 0, L"the Recycle Bin holds it");
    // Changes made elsewhere
    put(root + L"\\beta\\outside.txt", "x");
    check(has(root + L"\\beta\\outside.txt"), L"a file added by another program appears");
    // Search of an unindexed folder, scoped to it
    key({ VK_MENU, VK_UP });
    has(root + L"\\notes.txt");
    key({ VK_CONTROL, 'F' });
    Sleep(200);
    type(L"needle");
    check(has(root + L"\\alpha\\deep\\needle-one.txt") && has(root + L"\\alpha\\needle-two.md"), L"search finds files in subfolders that are not indexed");
    check(elements(f, L"item:").size() == 2, L"search stays inside the chosen folder: " + std::to_wstring(elements(f, L"item:").size()) + L" results");
    Sleep(400);
    screenshot(L"files-search");
    key({ VK_ESCAPE });
    // Tabs: a second launch opens a tab in the same window
    HANDLE p = run(g_bin + L"\\VitrineFiles.exe", L"\"" + root + L"\\alpha\"");
    WaitForSingleObject(p, 8000);
    CloseHandle(p);
    check(until([&] { return elements(f, L"tab").size() == 2; }) && processes(L"VitrineFiles.exe").size() == 1, L"opening another folder adds a tab to the same window");
    clickOn(f, L"view");
    Sleep(900);
    screenshot(L"files-grid");
    clickOn(f, L"view");
    PostMessageW(f, WM_CLOSE, 0, 0);
    check(until([] { return processes(L"VitrineFiles.exe").empty(); }), L"closing the window ends the process");
}

// ---- The apps that replace those of Windows ----------------------------------------------

static HWND openApp(const wchar_t* exe, const std::wstring& args, const wchar_t* id) {
    CloseHandle(run(g_bin + L"\\" + exe, args));
    HWND h = nullptr;
    if (!check(until([&] { h = appWindow(id); return h && IsWindowVisible(h); }, 15000), std::wstring(exe) + L" opens")) return nullptr;
    SetForegroundWindow(h);
    Sleep(1000);
    return h;
}
static void closeApp(HWND h, const wchar_t* exe) { if (h) PostMessageW(h, WM_CLOSE, 0, 0); check(until([&] { return processes(exe).empty(); }), std::wstring(exe) + L" ends when its window closes"); }

static void textEditor() {
    auto path = g_out + L"\\letter.txt";
    put(path, "Dear reader,\r\nthis line has umlauts: Gr\xC3\xBC\xC3\x9F" "e\r\nand a last line\r\n");
    HWND h = openApp(L"VitrineText.exe", L"\"" + path + L"\"", L"Vitrine.Text");
    if (!h) return;
    check(until([&] { return property(h, L"tab0").find(L"letter.txt") != std::wstring::npos; }), L"the editor shows the file in a tab: " + property(h, L"tab0"));
    clickOn(h, L"text");
    key({ VK_CONTROL, VK_END });
    type(L"typed here");
    key({ VK_RETURN });
    type(L"and here");
    Sleep(300);
    screenshot(L"text-editor");
    key({ VK_CONTROL, 'S' });
    check(until([&] { return slurp(path).find("and a last line\r\ntyped here\r\nand here") != std::string::npos; }), L"what is typed is saved with the line ends of the file");
    check(slurp(path).find("Gr\xC3\xBC\xC3\x9F" "e") != std::string::npos, L"the encoding of the file is kept");
    key({ VK_CONTROL, 'Z' });
    key({ VK_CONTROL, 'S' });
    check(until([&] { return slurp(path).find("and here") == std::string::npos; }), L"undo works after saving");
    key({ VK_CONTROL, 'F' });
    Sleep(200);
    type(L"line");
    Sleep(500);
    screenshot(L"text-editor-find");
    key({ VK_ESCAPE });
    key({ VK_CONTROL, 'T' });
    Sleep(300);
    type(L"not saved yet");
    Sleep(400);
    closeApp(h, L"VitrineText.exe");
    h = openApp(L"VitrineText.exe", L"", L"Vitrine.Text");
    check(h && until([&] { return elements(h, L"tab").size() >= 2; }), L"unsaved text and open tabs are there again after a restart");
    screenshot(L"text-editor-restored");
    closeApp(h, L"VitrineText.exe");
}

static void calculator() {
    HWND h = openApp(L"VitrineCalculator.exe", L"", L"Vitrine.Calculator");
    if (!h) return;
    type(L"12*(3+4)");
    key({ VK_RETURN });
    check(until([&] { return property(h, L"display").find(L"84") != std::wstring::npos; }), L"12*(3+4) gives 84: " + property(h, L"display"));
    Sleep(300);
    screenshot(L"calculator");
    const std::pair<WORD, const wchar_t*> modes[] = { { WORD('2'), L"Scientific" }, { WORD('3'), L"Programmer" }, { WORD('4'), L"Convert" } };
    for (auto& [k, name] : modes) {
        key({ VK_CONTROL, k });
        check(until([&] { return property(h, L"mode").find(name) != std::wstring::npos; }), std::wstring(L"the calculator changes to ") + name + L": " + property(h, L"mode"));
        Sleep(700);
        screenshot((std::wstring(L"calculator-") + name).c_str());
    }
    key({ VK_CONTROL, '1' });
    Sleep(300);
    RECT whole = frame(h), cross{};
    for (auto& [id, r] : elements(h, L"closewindow")) cross = r;
    check(cross.right > cross.left && whole.right - cross.right < 4 && cross.top - whole.top < 4, L"the close button fills the top right corner, as in Windows: " + show(cross) + L" in " + show(whole));
    clickOn(h, L"closewindow");
    closeApp(nullptr, L"VitrineCalculator.exe");
}

static void photos() {
    HWND h = openApp(L"VitrinePhotos.exe", L"\"" + g_out + L"\"", L"Vitrine.Photos");
    if (!h) return;
    check(until([&] { return elements(h, L"picture").size() > 3; }, 10000), L"Photos shows the pictures of a folder");
    Sleep(2500);
    screenshot(L"photos");
    check(clickOn(h, L"picture1") && (key({ VK_RETURN }), until([&] { return element(h, L"image") != nullptr; }, 8000)), L"a picture opens large");
    Sleep(900);
    auto first = property(h, L"image");
    key({ VK_RIGHT });
    check(until([&] { auto now = property(h, L"image"); return !now.empty() && now != first; }), L"the arrow key shows the next picture");
    Sleep(900);
    screenshot(L"photos-viewer");
    closeApp(h, L"VitrinePhotos.exe");
}

static void activity() {
    HWND h = openApp(L"VitrineActivity.exe", L"", L"Vitrine.Activity");
    if (!h) return;
    check(until([&] { return elements(h, L"row:").size() > 8; }, 10000), L"Activity Monitor lists what runs");
    Sleep(7000);
    screenshot(L"activity");
    check(clickOn(h, L"maximize") && until([&] { return IsZoomed(h) != 0; }), L"the maximize button fills the screen");
    Sleep(900);
    for (auto& [id, r] : elements(h, L"closewindow")) mouse(0, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
    Sleep(500);
    screenshot(L"activity-maximized");
    check(clickOn(h, L"maximize") && until([&] { return IsZoomed(h) == 0; }), L"and gives the old size back");
    check(clickOn(h, L"minimize") && until([&] { return IsIconic(h) != 0; }), L"the minimize button puts the window away");
    ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
    Sleep(800);
    // A program of our own is ended from the list.
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    HANDLE victim = run(self, L"--idle");
    clickOn(h, L"search");
    type(std::to_wstring(GetProcessId(victim)).c_str());
    check(until([&] { return elements(h, L"row:").size() == 1; }, 8000), L"search finds one process by its number");
    auto rows = elements(h, L"row:");
    if (rows.size() == 1) {
        clickOn(h, rows[0].first.c_str());
        key({ VK_DELETE });
        HWND box = nullptr;
        check(until([&] { box = FindWindowW(L"#32770", L" "); return box && IsWindowVisible(box); }), L"it asks before it ends a program");
        Sleep(500);
        screenshot(L"activity-quit");
        if (box) { SendMessageW(box, TDM_CLICK_BUTTON, 101, 0); }
        check(WaitForSingleObject(victim, 5000) == WAIT_OBJECT_0, L"Force Quit ends it");
    }
    TerminateProcess(victim, 0);
    CloseHandle(victim);
    closeApp(h, L"VitrineActivity.exe");
}

static void settingsApp() {
    HWND h = openApp(L"VitrineSettings.exe", L"", L"Vitrine.System");
    if (!h) return;
    const std::pair<const wchar_t*, const wchar_t*> pages[] = { { L"network", L"networks" }, { L"bluetooth", L"adddevice" }, { L"display", L"resolution0" }, { L"sound", L"moresound" }, { L"appearance", L"choosewallpaper" }, { L"input", L"speed" }, { L"power", L"powermode" }, { L"apps", L"uninstall0" }, { L"defaults", L"replace:text" }, { L"storage", L"emptybin" }, { L"windows", L"place0" }, { L"about", L"update" } };
    for (auto& [page, has] : pages) {
        tidy();
        bool ok = clickOn(h, (std::wstring(L"page:") + page).c_str()) && until([&] { return element(h, has) != nullptr; }, 25000);
        check(ok, std::wstring(L"Settings shows its page: ") + page);
        Sleep(1200);
        screenshot((std::wstring(L"settings-app-") + page).c_str());
    }
    int before = 0, after = 0;
    SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &before, 0);
    tidy();
    clickOn(h, L"page:input");
    Sleep(400);
    if (_wgetenv(L"GITHUB_ACTIONS")) { // a setting of Windows is only changed on a machine that is thrown away
        for (auto& [id, r] : elements(h, L"speed")) { click({ r.right - (r.right - r.left) / 6, (r.top + r.bottom) / 2 }); break; }
        check(until([&] { SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &after, 0); return after > before; }), L"a slider changes the pointer speed in Windows: " + std::to_wstring(before) + L" to " + std::to_wstring(after));
        SystemParametersInfoW(SPI_SETMOUSESPEED, 0, reinterpret_cast<void*>(static_cast<INT_PTR>(before)), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    }
    clickOn(h, L"search");
    type(L"wallp");
    check(until([&] { return property(h, L"result0").find(L"Wallpaper") != std::wstring::npos; }), L"search finds a setting");
    Sleep(300);
    screenshot(L"settings-app-search");
    key({ VK_RETURN });
    check(until([&] { return element(h, L"choosewallpaper") != nullptr; }), L"Enter opens the first result");
    closeApp(h, L"VitrineSettings.exe");
}
static void ownApps() { textEditor(); tidy(); calculator(); tidy(); photos(); tidy(); activity(); tidy(); settingsApp(); }

// Folders and Win+E open in Files, and each app can be given back to Windows.
static void replacing() {
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    ShellExecuteW(nullptr, L"open", win, nullptr, nullptr, SW_SHOWNORMAL);
    HWND f = nullptr;
    check(until([&] { f = filesWindow(); return f && IsWindowVisible(f); }, 15000), L"a folder that another program opens is shown by Files");
    if (f) { PostMessageW(f, WM_CLOSE, 0, 0); until([] { return processes(L"VitrineFiles.exe").empty(); }); }
    f = nullptr;
    key({ VK_LWIN, 'E' });
    check(until([&] { f = filesWindow(); return f && IsWindowVisible(f); }, 15000), L"Win+E opens Files");
    if (f) { PostMessageW(f, WM_CLOSE, 0, 0); until([] { return processes(L"VitrineFiles.exe").empty(); }); }
    HWND h = openApp(L"VitrineSettings.exe", L"defaults", L"Vitrine.System");
    if (!h) return;
    for (auto* id : { L"replace:text", L"replace:files" }) check(clickOn(h, id), std::wstring(L"the switch is there: ") + id);
    check(until([] { return dockId(L"vitrine.text").empty() && !dockId(L"microsoft.windows.explorer").empty(); }), L"switched off, the Windows app is back in the dock");
    raise(L"Vitrine Dock");
    screenshot(L"dock-windows-apps");
    wchar_t v[600];
    DWORD n = sizeof v;
    check(RegGetValueW(HKEY_CURRENT_USER, L"Software\\Classes\\Directory\\shell\\open\\command", nullptr, RRF_RT_REG_SZ, nullptr, v, &n) != ERROR_SUCCESS, L"and folders open in Explorer again");
    for (auto* id : { L"replace:text", L"replace:files" }) clickOn(h, id);
    check(until([] { return !dockId(L"vitrine.text").empty() && !dockId(L"vitrine.files").empty() && dockId(L"microsoft.windows.explorer").empty(); }), L"switched on, ours take their places again");
    closeApp(h, L"VitrineSettings.exe");
}

// ---- Measurements ----------------------------------------------------------------------
// Whole process tree of the always-running shell. Frame times are the intervals between
// desktop compositor frames during an animation, so a late frame shows as a long interval.

static double cpuSeconds(const std::vector<DWORD>& ids) {
    double t = 0;
    for (DWORD id : ids) if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)) {
        FILETIME a, b, k, u;
        if (GetProcessTimes(p, &a, &b, &k, &u)) t += ((static_cast<ULONGLONG>(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (static_cast<ULONGLONG>(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 1e7;
        CloseHandle(p);
    }
    return t;
}
static double privateMB(const std::vector<DWORD>& ids) {
    double m = 0;
    for (DWORD id : ids) if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)) { PROCESS_MEMORY_COUNTERS_EX c{ sizeof c }; if (GetProcessMemoryInfo(p, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof c)) m += c.PrivateUsage / 1048576.0; CloseHandle(p); }
    return m;
}
static double gpuMB(const std::vector<DWORD>& ids) {
    double m = -1;
    for (DWORD id : ids) for (auto* kind : { L"Dedicated Usage", L"Shared Usage" }) {
        PDH_HQUERY q;
        PDH_HCOUNTER c;
        wchar_t path[200];
        swprintf(path, 200, L"\\GPU Process Memory(pid_%lu_*)\\%s", id, kind);
        if (PdhOpenQueryW(nullptr, 0, &q)) continue;
        DWORD size = 0, n = 0;
        if (!PdhAddEnglishCounterW(q, path, 0, &c) && !PdhCollectQueryData(q) && PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &n, nullptr) == static_cast<PDH_STATUS>(PDH_MORE_DATA)) {
            std::vector<BYTE> b(size);
            auto* v = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(b.data());
            if (!PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &n, v)) for (DWORD i = 0; i < n; ++i) m = std::max(0.0, m) + v[i].FmtValue.doubleValue / 1048576;
        }
        PdhCloseQuery(q);
    }
    return m;
}

static int measure() {
    FILE* out = _wfopen((g_out + L"\\performance.txt").c_str(), L"w, ccs=UTF-8");
    auto line = [&](const wchar_t* f, auto... a) { wchar_t b[300]; swprintf(b, 300, f, a...); wprintf(L"%s\n", b); fwprintf(out, L"%s\n", b); fflush(out); fflush(stdout); };
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    DWM_TIMING_INFO t{ sizeof t };
    DwmGetCompositionTimingInfo(nullptr, &t);
    double refresh = t.rateRefresh.uiDenominator ? static_cast<double>(t.rateRefresh.uiNumerator) / t.rateRefresh.uiDenominator : 0;
    line(L"Logical processors: %lu, screen %dx%d at %.0f Hz", si.dwNumberOfProcessors, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), refresh);
    mouse(0, GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2);
    double starts[3]{};
    for (int i = 0; i < 3; ++i) {
        if (i) { tell(L"--quit"); until([] { return processes(L"Vitrine.exe").empty() && processes(L"VitrineGuard.exe").empty(); }, 15000); Sleep(2000); }
        double from = static_cast<double>(GetTickCount64());
        CloseHandle(run(g_bin + L"\\Vitrine.exe", L""));
        until([] { return shown(L"Vitrine Dock") && shown(L"Vitrine Island"); }, 20000);
        if (!shown(L"Vitrine Dock")) { line(L"The shell did not start."); return 1; }
        starts[i] = GetTickCount64() - from;
        Sleep(1500);
    }
    line(L"Start to visible dock, 3 times: %.0f, %.0f and %.0f ms", starts[0], starts[1], starts[2]);
    Sleep(15000);
    auto tree = [] { auto a = processes(L"Vitrine.exe"), b = processes(L"VitrineGuard.exe"); a.insert(a.end(), b.begin(), b.end()); return a; };
    auto ids = tree();
    double c0 = cpuSeconds(ids);
    Sleep(30000);
    double used = cpuSeconds(ids) - c0;
    line(L"Idle processor time, %zu processes, 30 s: %.3f s = %.3f%% of one processor, %.3f%% of the machine", ids.size(), used, used / 30 * 100, used / 30 * 100 / si.dwNumberOfProcessors);
    line(L"Idle private memory: %.1f MB", privateMB(ids));
    double g = gpuMB(ids);
    if (g >= 0) line(L"Idle GPU memory: %.1f MB", g); else line(L"Idle GPU memory: not reported by this machine");
    auto frames = [&](const wchar_t* what, std::function<void()> act) {
        std::atomic<bool> stop{ false };
        std::vector<double> ms;
        std::thread w([&] {
            LARGE_INTEGER f, a, b;
            QueryPerformanceFrequency(&f);
            DwmFlush();
            QueryPerformanceCounter(&a);
            while (!stop) { if (FAILED(DwmFlush())) break; QueryPerformanceCounter(&b); ms.push_back((b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart); a = b; }
        });
        double c = cpuSeconds(ids);
        ULONGLONG s = GetTickCount64();
        act();
        double secs = (GetTickCount64() - s) / 1000.0, cpu = cpuSeconds(ids) - c;
        stop = true;
        w.join();
        if (ms.empty()) { line(L"%s: no frames reported", what); return; }
        std::sort(ms.begin(), ms.end());
        auto at = [&](double p) { return ms[std::min(ms.size() - 1, static_cast<size_t>(ms.size() * p))]; };
        line(L"%s: %zu frames, median %.1f ms, 95%% %.1f ms, 99%% %.1f ms, longest %.1f ms, processor %.1f%% of one", what, ms.size(), at(.5), at(.95), at(.99), ms.back(), cpu / secs * 100);
    };
    frames(L"Nothing moving", [] { Sleep(3000); });
    HWND bar = vitrine(L"Vitrine Bar"), dock = vitrine(L"Vitrine Dock");
    frames(L"Notch open and close, 5 times", [&] { for (int i = 0; i < 5; ++i) { clickOn(bar, L"island"); Sleep(700); key({ VK_ESCAPE }); Sleep(600); } });
    RECT d;
    GetWindowRect(dock, &d);
    raise(L"Vitrine Dock");
    auto apps = elements(dock, L"app:");
    if (!apps.empty()) { RECT a = apps.front().second, b = apps.back().second; frames(L"Pointer across the dock, 6 times", [&] { for (int i = 0; i < 6; ++i) { glide({ a.left, (a.top + a.bottom) / 2 }, { b.right, (a.top + a.bottom) / 2 }, 40, 12); glide({ b.right, (a.top + a.bottom) / 2 }, { a.left, (a.top + a.bottom) / 2 }, 40, 12); } }); }
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    HANDLE pl = run(self, L"--player Mover");
    if (HWND w = newWindow(L"", L"Player Mover")) {
        SetForegroundWindow(w);
        Sleep(500);
        POINT c = { frame(w).left + 120, frame(w).top + 12 };
        frames(L"Dragging a window with snap targets, 4 s", [&] { mouse(MOUSEEVENTF_LEFTDOWN, c.x, c.y); for (int i = 0; i < 4; ++i) { glide({ c.x, c.y }, { c.x + 400, c.y + 250 }, 40, 12); glide({ c.x + 400, c.y + 250 }, { c.x, c.y }, 40, 12); } mouse(MOUSEEVENTF_LEFTUP, c.x, c.y); });
        PostMessageW(w, WM_CLOSE, 0, 0);
    }
    TerminateProcess(pl, 0);
    Sleep(8000);
    line(L"Private memory after use: %.1f MB", privateMB(tree()));
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    ULONGLONG f0 = GetTickCount64();
    CloseHandle(run(g_bin + L"\\VitrineFiles.exe", std::wstring(L"\"") + win + L"\\System32\""));
    HWND fw = nullptr;
    until([&] { fw = filesWindow(); return fw && !elements(fw, L"item:").empty(); }, 20000);
    line(L"File manager start to %s\\System32 listed: %llu ms", win, GetTickCount64() - f0);
    Sleep(2000);
    line(L"File manager private memory: %.1f MB", privateMB(processes(L"VitrineFiles.exe")));
    if (fw) {
        key({ VK_CONTROL, 'F' });
        Sleep(200);
        ULONGLONG s = GetTickCount64();
        type(L"notepad");
        ULONGLONG typed = GetTickCount64();
        bool hit = until([&] { return !elements(fw, L"item:").empty(); }, 60000);
        line(L"Search System32 for a file name: %s %llu ms after the last key (%llu ms typing)", hit ? L"first result" : L"nothing after", GetTickCount64() - typed, typed - s);
        PostMessageW(fw, WM_CLOSE, 0, 0);
    }
    // From the start of an app to its window on the screen, ours next to the one from Windows. Each is
    // started three times. The first also loads files from disk, and the best of the rest is given.
    struct Pair { const wchar_t* exe; const wchar_t* id; const wchar_t* other; const wchar_t* title; };
    for (auto& p : { Pair{ L"VitrineText.exe", L"Vitrine.Text", L"notepad.exe", L"Notepad" }, Pair{ L"VitrineCalculator.exe", L"Vitrine.Calculator", L"calc.exe", L"Calculator" }, Pair{ L"VitrineSettings.exe", L"Vitrine.System", L"ms-settings:", L"Settings" }, Pair{ L"VitrineActivity.exe", L"Vitrine.Activity", L"taskmgr.exe", L"Task Manager" }, Pair{ L"VitrinePhotos.exe", L"Vitrine.Photos", nullptr, nullptr } }) {
        auto time = [&](auto start, auto find) {
            long long first = -1, best = -1;
            for (int i = 0; i < 3; ++i) {
                ULONGLONG from = GetTickCount64();
                start();
                HWND h = nullptr;
                for (; GetTickCount64() - from < 12000; Sleep(5)) { h = find(); int cloaked = 0; if (h && IsWindowVisible(h) && SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && !cloaked) break; h = nullptr; }
                if (!h) return std::wstring(L"not here");
                long long took = static_cast<long long>(GetTickCount64() - from);
                if (!i) first = took; else if (best < 0 || took < best) best = took;
                Sleep(1200);
                PostMessageW(h, WM_CLOSE, 0, 0);
                until([&] { return !IsWindow(h) || !IsWindowVisible(h); }, 5000);
                Sleep(1500);
            }
            return std::to_wstring(first) + L" ms, then " + std::to_wstring(best) + L" ms";
        };
        auto ours = time([&] { CloseHandle(run(g_bin + L"\\" + p.exe, L"")); }, [&] { return appWindow(p.id); });
        auto theirs = p.other ? time([&] { ShellExecuteW(nullptr, L"open", p.other, nullptr, nullptr, SW_SHOWNORMAL); }, [&] { return newWindow(L"", p.title, 0); }) : std::wstring(L"not measured");
        line(L"Start of %s: %s. Of the one from Windows: %s", p.exe, ours.c_str(), theirs.c_str());
    }
    HANDLE r = run(g_bin + L"\\VitrineGuard.exe", L"--restore --quiet");
    WaitForSingleObject(r, 30000);
    CloseHandle(r);
    fclose(out);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc > 2 && !wcscmp(argv[1], L"--player")) return player(argv[2]);
    if (argc > 1 && !wcscmp(argv[1], L"--idle")) { Sleep(120000); return 0; }
    bool measuring = argc > 3 && !wcscmp(argv[1], L"--measure");
    if (measuring) ++argv, --argc;
    if (argc < 3) { wprintf(L"usage: e2e <folder with Vitrine.exe> <output folder> [package.vwidget]\n"); return 2; }
    winrt::init_apartment();
    g_bin = argv[1];
    g_out = argv[2];
    CreateDirectoryW(g_out.c_str(), nullptr);
    g_data = g_out + L"\\data";
    CreateDirectoryW(g_data.c_str(), nullptr);
    // Glass is what this tests, so it is on even where Windows' own transparency is off.
    if (FILE* f = _wfopen((g_data + L"\\settings.json").c_str(), L"wb")) { fputs("{\"panels\":\"glass\",\"appearance\":\"dark\"}", f); fclose(f); }
    SetEnvironmentVariableW(L"VITRINE_TRACE", L"1");
    SetEnvironmentVariableW(L"VITRINE_DATA", g_data.c_str());
    if (!measuring) g_report = _wfopen((g_out + L"\\report.txt").c_str(), L"w, ccs=UTF-8");
    CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), g_uia.put_void());
    if (!g_uia) { say(L"FAIL", L"UI Automation is not available"); return 1; }
    stopWsl();
    if (measuring) return measure();
    startup();
    if (!shown(L"Vitrine Bar")) { say(L"DONE", L"the shell did not start, so nothing else was tried"); return 1; }
    tidy();
    HWND n = startMenu();
    tidy();
    if (n) { dockStates(n); snapping(n); } else skip(L"dock states and snapping need Notepad");
    if (n) { ShowWindow(n, SW_MINIMIZE); Sleep(600); } // panels are easier to judge over the wallpaper
    tidy(); island();
    tidy(); panels();
    tidy(); lightMode();
    if (n) { ShowWindow(n, SW_RESTORE); Sleep(400); }
    widgets(argc > 3 ? argv[3] : L"");
    if (n) PostMessageW(n, WM_CLOSE, 0, 0);
    tidy(); fileManager();
    tidy(); ownApps();
    tidy(); replacing();
    recovery();
    openAndClose();
    for (size_t i = g_minimized.size(); i-- > 0;) if (IsWindow(g_minimized[i]) && IsIconic(g_minimized[i])) ShowWindowAsync(g_minimized[i], SW_RESTORE);
    wchar_t b[100];
    swprintf(b, 100, L"%d passed, %d failed, %d skipped", g_passed, g_failed, g_skipped);
    say(L"DONE", b);
    return g_failed ? 1 : 0;
}
