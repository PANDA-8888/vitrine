#include "shell.h"
#include "snapper.h"
#include "widgets.h"
#include "../guard/recover.h"
#include "../ui/defaults.h"
#include <dbt.h>
#include <wtsapi32.h>

namespace vt {

using namespace winrt;

void runArguments(const std::wstring& line);

Shell& Shell::get() { static Shell* s = new Shell; return *s; }

namespace {

enum Hotkey { HkStart = 1, HkIsland, HkDock, HkBar, HkFiles };
UINT g_quit, g_taskbarCreated, g_replaced;
HWINEVENTHOOK g_taskbarHook;

// Hidden top-level window: broadcasts do not reach message-only windows.
struct Listener : Window {
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        auto& s = Shell::get();
        if (m == g_quit) { s.quit(); return 0; }
        if (m == g_taskbarCreated) { // Explorer restarted, so its taskbar and AppBar registrations are new
            post([] { auto& sh = Shell::get(); sh.applySettings(); sh.dock.layout(); sh.bar.layout(); });
            return 0;
        }
        if (m == g_replaced) { post([] { Shell::get().replacementsChanged(); }); return 0; }
        switch (m) {
        case WM_HOTKEY:
            switch (w) {
            case HkStart: openStart(true); break;
            case HkIsland: s.island.toggle(true); break;
            case HkDock: s.dock.focusKeyboard(); break;
            case HkBar: s.bar.focusKeyboard(); break;
            case HkFiles: s.openFiles(); break;
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (s.quitting) return 0;
            if (w == SPI_SETDESKWALLPAPER || (l && !wcscmp(reinterpret_cast<const wchar_t*>(l), L"Wallpaper"))) s.wallpaperChanged();
            else if (w == SPI_SETHIGHCONTRAST || w == SPI_SETCLIENTAREAANIMATION || (l && (!wcscmp(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet")))) refreshTheme();
            return 0;
        case WM_SYSCOLORCHANGE: case WM_DWMCOLORIZATIONCOLORCHANGED: refreshTheme(); return 0;
        case WM_DISPLAYCHANGE: post([] { auto& sh = Shell::get(); sh.dock.layout(); sh.bar.layout(); sh.island.layout(); sh.wallpaperChanged(); }); return 0;
        case WM_POWERBROADCAST: Hub::get().powerChanged(); return TRUE;
        case WM_TIMECHANGE: Hub::get().timeChanged(); return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION: if (w) { Settings::get().saveNow(); recover::restoreSession(false); } return 0;
        case WM_COPYDATA: { // another launch passes its arguments on
            auto* d = reinterpret_cast<COPYDATASTRUCT*>(l);
            if (d->dwData != 1 || d->cbData > 8192 || d->cbData % sizeof(wchar_t)) return FALSE;
            std::wstring a(static_cast<const wchar_t*>(d->lpData), d->cbData / sizeof(wchar_t));
            post([a] { runArguments(a); });
            return TRUE;
        }
        }
        return {};
    }
};
std::unique_ptr<Listener> g_listener;

void CALLBACK taskbarShown(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG, DWORD, DWORD) {
    if (object != OBJID_WINDOW || Shell::get().taskbarWanted) return;
    wchar_t c[40] = {};
    GetClassNameW(h, c, 40);
    // Explorer shows its taskbars again when monitors or its auto-hide state change.
    if ((!wcscmp(c, L"Shell_TrayWnd") || !wcscmp(c, L"Shell_SecondaryTrayWnd")) && Settings::get().flag("hideTaskbar", true)) ShowWindowAsync(h, SW_HIDE);
}

LONG WINAPI crashed(EXCEPTION_POINTERS* e) {
    recover::restoreSession(false);
    log(L"crash %08X at %p (module base %p)", static_cast<unsigned>(e->ExceptionRecord->ExceptionCode), e->ExceptionRecord->ExceptionAddress, GetModuleHandleW(nullptr));
    return EXCEPTION_EXECUTE_HANDLER;
}

} // namespace

// "--settings [page]", "--start", "--island [module]", "--import <file>", "--quit"
void runArguments(const std::wstring& line) {
    int n = 0;
    LPWSTR* v = CommandLineToArgvW((L"x " + line).c_str(), &n);
    if (!v) return;
    for (int i = 1; i < n; ++i) {
        std::wstring a = v[i], next = i + 1 < n ? v[i + 1] : L"";
        bool has = !next.empty() && next[0] != L'-';
        if (a == L"--settings") openSettings(has ? narrow(next) : "general");
        else if (a == L"--start") openStart(true);
        else if (a == L"--island") { if (!Shell::get().island.expanded()) Shell::get().island.toggle(true); if (has) Shell::get().island.show(narrow(next)); }
        else if (a == L"--import" && has) {
            if (Widgets::get().library().empty()) Widgets::get().reload();
            auto e = Widgets::get().import(next);
            openSettings("widgets", e.empty() ? L"The widget was installed." : L"The widget was not installed. " + e, !e.empty());
        } else if (a == L"--place" && has) Widgets::get().place(narrow(next));
        else if (a == L"--quit") Shell::get().quit();
    }
    LocalFree(v);
}

static void applyFolders();

void Shell::start(bool asShell) {
    signInShell = asShell;
    g_quit = RegisterWindowMessageW(recover::kQuitMessage);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_replaced = RegisterWindowMessageW(defaults::kChanged);
    g_listener = std::make_unique<Listener>();
    g_listener->create({ .title = L"VitrineListener" }, { 0, 0, 1, 1 });
    for (UINT m : { g_quit, g_taskbarCreated }) ChangeWindowMessageFilterEx(g_listener->hwnd, m, MSGFLT_ALLOW, nullptr);
    const std::pair<int, UINT> keys[] = { { HkStart, VK_SPACE }, { HkIsland, 'I' }, { HkDock, 'D' }, { HkBar, 'M' }, { HkFiles, 'F' } };
    for (auto [id, vk] : keys) {
        bool ok = RegisterHotKey(g_listener->hwnd, id, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, vk);
        // Other apps like Ctrl+Alt+Space too, and Start must stay reachable from the keyboard.
        if (!ok && id == HkStart) { ok = startOnS = RegisterHotKey(g_listener->hwnd, id, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S'); if (ok) log(L"Ctrl+Alt+Space is taken by another app, so Start uses Ctrl+Alt+S"); }
        if (!ok) { log(L"shortcut %d is taken by another app", id); if (!takenKeys.empty()) takenKeys += L", "; takenKeys += id == HkStart ? L"Start" : id == HkIsland ? L"Notch" : id == HkDock ? L"Dock" : id == HkBar ? L"Menu bar" : L"Files"; }
    }

    g_taskbarHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, taskbarShown, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    applySettings();
    applyFolders();
    bool slides = false;
    wallpaperKey_ = wallpaperKey(slides);
    lookAtWallpaper();
    Apps::get().start();
    bar.open();
    dock.open();
    island.open();
    giveFocusBack = [] { if (auto h = Apps::get().active) SetForegroundWindow(h); };
    menuClosed = [this] { bar.invalidate(); };
    Edges::get().start();
    Snapper::get().start();
    Widgets::get().start();
    Gfx::get().trim();
}

void Shell::applySettings() {
    if (Settings::get().flag("hideTaskbar", true)) recover::hideTaskbar(); else recover::restoreTaskbar();
    applyTransparency();
}

// Glass panels want Windows' transparency effects. Other choices leave that switch as it was found.
void Shell::applyTransparency() {
    bool want = Settings::get()["panels"].string("glass") == "glass" && !theme().highContrast;
    if (!(want ? recover::turnOnTransparency() : recover::restoreTransparency(false))) return;
    log(L"Windows transparency effects %s", want ? L"turned on" : L"put back");
    theme().refresh();
    background([] { recover::announceColours(); }); // this also refreshes the shell's own windows
}

void Shell::wallpaperChanged() { wallpaper_.start(500, [this] { dock.refreshLens(); bar.layout(); Glass::refreshStill(); Gfx::get().trim(); }, false); }

// Windows does not announce every picture of a slideshow, and right after the start it can still
// name the previous one. A few early looks settle that. Later looks happen only with a slideshow.
void Shell::lookAtWallpaper() {
    static const UINT waits[] = { 2000, 5000, 10000 };
    bool early = looks_ < 3;
    look_.start(early ? waits[looks_] : 60000, [this, early] {
        ++looks_;
        background([this, early] {
            bool slides = false;
            auto key = wallpaperKey(slides);
            post([this, key, slides, early] {
                if (!key.empty() && key != wallpaperKey_) { wallpaperKey_ = key; wallpaperChanged(); }
                if (slides || early) lookAtWallpaper();
            });
        });
    }, false, early ? 0 : 10000);
}

void Shell::openFiles(const std::wstring& args) {
    AllowSetForegroundWindow(ASFW_ANY);
    auto exe = moduleFolder() + L"\\VitrineFiles.exe";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL)) <= 32) {
        log(L"Files could not start: %lu", GetLastError());
        ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
    }
}

// Folders open in Files while the shell runs and the user wants that.
static void applyFolders() {
    if (!defaults::replaces(*defaults::byKey("files"))) defaults::restoreFolders();
    else if (!defaults::takeFolders()) log(L"another file manager opens folders, so that stays as it is");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void Shell::replacementsChanged() {
    if (quitting) return;
    applyFolders();
    dock.followReplacements();
    Apps::get().replacementsChanged();
}

void Shell::openWindows(const std::wstring& uri) {
    AllowSetForegroundWindow(ASFW_ANY);
    auto& ours = *defaults::byKey("settings");
    if (defaults::replaces(ours) && defaults::ownPage(uri) && reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", defaults::path(ours).c_str(), uri.c_str(), nullptr, SW_SHOWNORMAL)) > 32) return;
    ShellExecuteW(nullptr, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Shell::quit(int code) {
    Settings::get().saveNow();
    Edges::get().stop();
    Snapper::get().stop();
    Widgets::get().stop();
    closeFlyout();
    if (g_taskbarHook) UnhookWinEvent(g_taskbarHook);
    look_.stop();
    Apps::get().stop();
    Hub::get().shutdown();
    quitting = true;
    recover::restoreSession();
    for (Window* w : { static_cast<Window*>(&dock), static_cast<Window*>(&bar) }) { APPBARDATA a{ sizeof a, w->hwnd }; SHAppBarMessage(ABM_REMOVE, &a); }
    PostQuitMessage(code);
}

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    std::wstring args = line;
    auto take = [&](const wchar_t* flag) {
        size_t at = args.find(flag);
        if (at == std::wstring::npos) return false;
        args.erase(at, wcslen(flag));
        return true;
    };
    bool guarded = take(L"--guarded"), asShell = take(L"--shell");
    Handle mutex(CreateMutexW(nullptr, TRUE, L"Local\\VitrineShell"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = nullptr;
        for (int i = 0; i < 40 && !(other = FindWindowW(L"VitrineWindow", L"VitrineListener")); ++i) Sleep(100);
        if (args.find_first_not_of(L" ") == std::wstring::npos) args = L"--settings";
        COPYDATASTRUCT d{ 1, static_cast<DWORD>(args.size() * sizeof(wchar_t)), args.data() };
        DWORD pid = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        DWORD_PTR r;
        return other && SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&d), SMTO_ABORTIFHUNG, 5000, &r) ? 0 : 1;
    }
    if (args.find(L"--quit") != std::wstring::npos) return 0;
    SetUnhandledExceptionFilter(crashed);
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    initUiThread();
    int code = 0;
    try {
        Settings::get().load();
        theme().refresh();
        Gfx::get().init();
        if (!guarded) { // the guard gives the taskbar back if this process dies
            auto g = moduleFolder() + L"\\VitrineGuard.exe";
            auto a = vt::format(L"--watch %lu", GetCurrentProcessId());
            ShellExecuteW(nullptr, L"open", g.c_str(), a.c_str(), nullptr, SW_SHOWNORMAL);
        }
        vt::Shell::get().start(asShell);
        Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, recover::kReadyEvent));
        if (ready) SetEvent(ready.get());
        log(L"started%s", asShell ? L" as the sign-in shell" : L"");
        if (args.find(L"--") != std::wstring::npos) post([args] { runArguments(args); });
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
        code = static_cast<int>(m.wParam);
    } catch (const winrt::hresult_error& e) {
        log(L"startup failed: %08X %s", static_cast<unsigned>(e.code()), e.message().c_str());
        recover::restoreSession();
        code = 1;
    }
    log(L"stopped with code %d", code);
    // Windows cleans up faster and more safely than static destructors that touch COM.
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
    return code;
}
