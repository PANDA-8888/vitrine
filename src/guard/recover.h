// Explorer hand-over and recovery. Plain Win32 only, so the guard works even when the shell,
// its graphics device or its settings are broken.
#pragma once
#include <windows.h>
#include <shellapi.h>
#include "../ui/defaults.h"
#include <string>

namespace vt::recover {

inline constexpr wchar_t kKey[] = L"Software\\Vitrine";
inline constexpr wchar_t kTaskbarState[] = L"TaskbarState";
inline constexpr wchar_t kEdgeDocking[] = L"EdgeDockingPaused";
inline constexpr wchar_t kTransparency[] = L"TransparencyTurnedOn";
inline constexpr wchar_t kPersonalize[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
inline constexpr wchar_t kPolicyKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
inline constexpr wchar_t kReadyEvent[] = L"Local\\VitrineReady";
inline constexpr wchar_t kQuitMessage[] = L"VitrineQuit";

inline bool explorerIsShell() { return FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr; }

template <class F> void eachTaskbar(F f) {
    if (HWND h = FindWindowW(L"Shell_TrayWnd", nullptr)) f(h);
    for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr;) f(h);
}

// Auto-hides the Windows taskbar through its documented AppBar state and hides its window.
// The original state is stored first, so that any process can undo this later.
inline void hideTaskbar() {
    if (!explorerIsShell()) return;
    APPBARDATA a{ sizeof a };
    DWORD saved, n = sizeof saved;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kTaskbarState, RRF_RT_REG_DWORD, nullptr, &saved, &n) != ERROR_SUCCESS) {
        DWORD state = static_cast<DWORD>(SHAppBarMessage(ABM_GETSTATE, &a));
        RegSetKeyValueW(HKEY_CURRENT_USER, kKey, kTaskbarState, REG_DWORD, &state, sizeof state);
    }
    a.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    a.lParam = ABS_AUTOHIDE;
    SHAppBarMessage(ABM_SETSTATE, &a);
    eachTaskbar([](HWND h) { ShowWindowAsync(h, SW_HIDE); });
}

inline void restoreTaskbar() {
    DWORD state = 0, n = sizeof state;
    bool saved = RegGetValueW(HKEY_CURRENT_USER, kKey, kTaskbarState, RRF_RT_REG_DWORD, nullptr, &state, &n) == ERROR_SUCCESS;
    if (!explorerIsShell()) return; // kept for when Explorer is back
    eachTaskbar([](HWND h) { if (!IsWindowVisible(h)) ShowWindowAsync(h, SW_SHOWNA); });
    if (!saved) return;
    APPBARDATA a{ sizeof a };
    a.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
    a.lParam = static_cast<LPARAM>(state);
    SHAppBarMessage(ABM_SETSTATE, &a);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kKey, kTaskbarState);
}

// Windows' drag-to-edge docking is paused for the session while snap targets are on. The note in
// the registry lets another process turn it back on after a crash.
inline bool pauseEdgeDocking() {
    BOOL on = FALSE;
    DWORD one = 1, v = 0, n = sizeof v;
    if (SystemParametersInfoW(SPI_GETDOCKMOVING, 0, &on, 0) && on) {
        RegSetKeyValueW(HKEY_CURRENT_USER, kKey, kEdgeDocking, REG_DWORD, &one, sizeof one);
        return SystemParametersInfoW(SPI_SETDOCKMOVING, FALSE, nullptr, 0) != 0;
    }
    return RegGetValueW(HKEY_CURRENT_USER, kKey, kEdgeDocking, RRF_RT_REG_DWORD, nullptr, &v, &n) == ERROR_SUCCESS;
}
inline void resumeEdgeDocking() {
    DWORD v = 0, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kEdgeDocking, RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return;
    SystemParametersInfoW(SPI_SETDOCKMOVING, TRUE, nullptr, 0);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kKey, kEdgeDocking);
}

// Glass needs Windows' own "Transparency effects". Windows has no call for that switch, so this
// writes the value that its Settings page writes and announces it in the same way. A note is kept
// only when the switch was off, so a switch that was already on is never touched.
inline void announceColours() {
    DWORD_PTR r;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 200, &r);
}
inline bool turnOnTransparency() { // true when it was off; the caller announces it
    DWORD on = 1, one = 1, n = sizeof on;
    RegGetValueW(HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &on, &n);
    if (on) return false;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, kKey, kTransparency, REG_DWORD, &one, sizeof one) != ERROR_SUCCESS) return false; // never without the way back
    return RegSetKeyValueW(HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", REG_DWORD, &one, sizeof one) == ERROR_SUCCESS;
}
inline bool restoreTransparency(bool announce = true) {
    DWORD v = 0, off = 0, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, kTransparency, RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return false;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", REG_DWORD, &off, sizeof off) != ERROR_SUCCESS) return false;
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kKey, kTransparency);
    if (announce) announceColours();
    return true;
}

// "announce" is false where waiting for other windows could do harm: while crashing or signing out.
inline void restoreSession(bool announce = true) { resumeEdgeDocking(); restoreTaskbar(); defaults::restoreFolders(); restoreTransparency(announce); }

inline std::wstring folder() {
    wchar_t p[1024];
    DWORD n = GetModuleFileNameW(nullptr, p, 1024);
    std::wstring s(p, n);
    return s.substr(0, s.find_last_of(L'\\'));
}

inline std::wstring policyShell() {
    wchar_t v[1024];
    DWORD n = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, kPolicyKey, L"Shell", RRF_RT_REG_SZ, nullptr, v, &n) == ERROR_SUCCESS ? v : L"";
}
inline bool isOurShell(const std::wstring& s) { return s.find(L"VitrineGuard.exe") != std::wstring::npos; }

// The "Custom User Interface" policy applies to Pro, Enterprise and Education editions.
struct Edition { std::wstring name; bool supported = false; };
inline Edition edition() {
    wchar_t v[128] = {};
    DWORD n = sizeof v;
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"EditionID", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, v, &n);
    std::wstring e = v;
    auto starts = [&](const wchar_t* p) { return e.rfind(p, 0) == 0; };
    return { e, starts(L"Professional") || starts(L"Enterprise") || starts(L"Education") || starts(L"IoTEnterprise") };
}

} // namespace vt::recover
