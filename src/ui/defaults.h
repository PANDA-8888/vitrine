// Vitrine's own apps, the Windows apps they stand in for, and the places where Windows lets a
// program take over. Everything is for the current user and is undone by restoreFolders() and
// the uninstaller.
#pragma once
#include <windows.h>
#include <shlwapi.h>
#include <string>
#include <utility>
#include <vector>

namespace vt::defaults {

struct App {
    const char* key;                         // for settings
    const wchar_t* id;                       // its place in the dock
    const wchar_t* exe;
    const wchar_t* name;
    const wchar_t* windows;                  // what Windows calls the app it replaces
    const wchar_t* words;                    // more words that Start finds it by
    std::vector<const wchar_t*> replaces;    // lower case: app ids, or the file name of a classic program
};

inline const std::vector<App>& apps() {
    static const std::vector<App> all = {
        { "files", L"Vitrine.Files", L"VitrineFiles.exe", L"Files", L"File Explorer", L"file explorer folders finder", { L"microsoft.windows.explorer" } },
        { "settings", L"Vitrine.System", L"VitrineSettings.exe", L"Settings", L"Windows Settings", L"control panel preferences options", { L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel" } },
        { "text", L"Vitrine.Text", L"VitrineText.exe", L"Text Editor", L"Notepad", L"notepad notes txt", { L"microsoft.windowsnotepad_8wekyb3d8bbwe!app", L"notepad.exe" } },
        { "calculator", L"Vitrine.Calculator", L"VitrineCalculator.exe", L"Calculator", L"Calculator", L"calc maths converter", { L"microsoft.windowscalculator_8wekyb3d8bbwe!app", L"win32calc.exe" } },
        { "photos", L"Vitrine.Photos", L"VitrinePhotos.exe", L"Photos", L"Photos", L"pictures images viewer", { L"microsoft.windows.photos_8wekyb3d8bbwe!app" } },
        { "activity", L"Vitrine.Activity", L"VitrineActivity.exe", L"Activity Monitor", L"Task Manager", L"task manager processes cpu memory", { L"taskmgr.exe" } },
    };
    return all;
}
inline const App* byKey(const std::string& k) { for (auto& a : apps()) if (k == a.key) return &a; return nullptr; }
inline const App* byId(const std::wstring& id) { for (auto& a : apps()) if (!_wcsicmp(a.id, id.c_str())) return &a; return nullptr; }
inline std::wstring leaf(const std::wstring& p) { return p.substr(p.find_last_of(L"\\/") + 1); }
inline const App* byExe(const std::wstring& path) { auto f = leaf(path); for (auto& a : apps()) if (!_wcsicmp(a.exe, f.c_str())) return &a; return nullptr; }
// The app that stands in for a Windows app, given its app id or the path of its program.
inline const App* standIn(const std::wstring& id, const std::wstring& target = {}) {
    for (auto& a : apps()) for (auto* r : a.replaces) if (!_wcsicmp(r, id.c_str()) || !_wcsicmp(r, leaf(id).c_str()) || (!target.empty() && !_wcsicmp(r, leaf(target).c_str()))) return &a;
    return nullptr;
}

// ---- The user's choice, one switch for each app. They are on until turned off. -----------

inline constexpr wchar_t kChoices[] = L"Software\\Vitrine\\Replace";
inline constexpr wchar_t kChanged[] = L"VitrineReplaceChanged"; // a registered message, sent to every window
inline std::wstring wide(const char* s) { return { s, s + strlen(s) }; }
inline bool replaces(const App& a) {
    DWORD v = 1, n = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, kChoices, wide(a.key).c_str(), RRF_RT_REG_DWORD, nullptr, &v, &n);
    return v != 0;
}
inline void choose(const App& a, bool on) {
    DWORD v = on;
    RegSetKeyValueW(HKEY_CURRENT_USER, kChoices, wide(a.key).c_str(), REG_DWORD, &v, sizeof v);
    PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(kChanged), 0, 0);
}
inline std::wstring here() { wchar_t p[1024]; DWORD n = GetModuleFileNameW(nullptr, p, 1024); std::wstring s(p, n); return s.substr(0, s.find_last_of(L'\\') + 1); }
inline std::wstring path(const App& a) { return here() + a.exe; }

// Which page of our Settings answers an address of Windows' own, or nothing.
inline const char* ownPage(const std::wstring& uri) {
    static constexpr std::pair<const wchar_t*, const char*> pages[] = { { L"ms-settings:", "network" }, { L"ms-settings:network", "network" }, { L"ms-settings:network-status", "network" }, { L"ms-settings:bluetooth", "bluetooth" },
        { L"ms-settings:display", "display" }, { L"ms-settings:sound", "sound" }, { L"ms-settings:apps-volume", "sound" }, { L"ms-settings:personalization", "appearance" }, { L"ms-settings:personalization-background", "appearance" },
        { L"ms-settings:mousetouchpad", "input" }, { L"ms-settings:batterysaver", "power" }, { L"ms-settings:powersleep", "power" }, { L"ms-settings:appsfeatures", "apps" }, { L"ms-settings:storagesense", "storage" }, { L"ms-settings:about", "about" } };
    for (auto& [u, page] : pages) if (!_wcsicmp(u, uri.c_str())) return page;
    return nullptr;
}

// ---- Folders -----------------------------------------------------------------------------
// Folders, drives and Win+E open in Files while Vitrine runs, through the same per-user keys that
// other file managers use. Virtual folders such as the Recycle Bin stay with Explorer.

inline constexpr const wchar_t* kFolderKeys[] = { L"Software\\Classes\\Directory\\shell", L"Software\\Classes\\Drive\\shell" };
inline constexpr wchar_t kExplorerWindow[] = L"Software\\Classes\\CLSID\\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}"; // what Win+E opens

inline std::wstring value(const std::wstring& key, const wchar_t* name = nullptr) {
    wchar_t b[1024];
    DWORD n = sizeof b;
    return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, b, &n) == ERROR_SUCCESS ? b : L"";
}
inline void put(const std::wstring& key, const wchar_t* name, const std::wstring& v) { RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, v.c_str(), static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t))); }
inline bool ours(const std::wstring& command) { return StrStrIW(command.c_str(), L"VitrineFiles.exe") != nullptr; }

// Another file manager that has these keys already keeps them.
inline bool takeFolders() {
    for (auto* k : kFolderKeys) {
        auto c = value(std::wstring(k) + L"\\open\\command"), verb = value(k);
        if ((!c.empty() && !ours(c)) || (!verb.empty() && _wcsicmp(verb.c_str(), L"open") && _wcsicmp(verb.c_str(), L"none"))) return false;
    }
    std::wstring win = std::wstring(kExplorerWindow) + L"\\shell\\opennewwindow\\command", had = value(win), exe = L"\"" + here() + L"VitrineFiles.exe\"";
    if (GetFileAttributesW((here() + L"VitrineFiles.exe").c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    for (auto* k : kFolderKeys) { put(std::wstring(k) + L"\\open\\command", nullptr, exe + L" \"%1\""); put(k, nullptr, L"open"); }
    if (had.empty() || ours(had)) { put(win, nullptr, exe); put(win, L"DelegateExecute", L""); }
    return true;
}
inline void restoreFolders() {
    auto tidy = [](std::wstring k, int levels) { while (levels-- > 0) { SHDeleteEmptyKeyW(HKEY_CURRENT_USER, k.c_str()); k = k.substr(0, k.find_last_of(L'\\')); } };
    for (auto* k : kFolderKeys) {
        std::wstring open = std::wstring(k) + L"\\open";
        if (!ours(value(open + L"\\command"))) continue;
        SHDeleteKeyW(HKEY_CURRENT_USER, open.c_str());
        RegDeleteKeyValueW(HKEY_CURRENT_USER, k, nullptr);
        tidy(k, 2);
    }
    std::wstring win = std::wstring(kExplorerWindow) + L"\\shell\\opennewwindow";
    if (!ours(value(win + L"\\command"))) return;
    SHDeleteKeyW(HKEY_CURRENT_USER, win.c_str());
    tidy(std::wstring(kExplorerWindow) + L"\\shell", 2);
}

// ---- Files -------------------------------------------------------------------------------
// Only the user can change what opens a type of file everywhere in Windows. Inside Files, a type that
// still belongs to the replaced Windows app opens in ours, and a choice of any other app is respected.

inline std::wstring handler(const std::wstring& extension) { // an app id, or the path of a program
    wchar_t b[1024];
    for (auto what : { ASSOCSTR_APPID, ASSOCSTR_EXECUTABLE }) { DWORD n = 1024; if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, what, extension.c_str(), L"open", b, &n)) && *b) return b; }
    return {};
}
inline bool textFile(const std::wstring& e) { for (auto* x : { L".txt", L".log", L".md", L".ini", L".cfg", L".conf", L".json", L".xml", L".yml", L".yaml", L".toml", L".csv", L".nfo" }) if (!_wcsicmp(x, e.c_str())) return true; return false; }
inline bool imageFile(const std::wstring& e) { for (auto* x : { L".jpg", L".jpeg", L".jfif", L".png", L".bmp", L".webp", L".tif", L".tiff", L".heic", L".heif", L".ico" }) if (!_wcsicmp(x, e.c_str())) return true; return false; }
inline std::wstring appFor(const std::wstring& extension) { // the program to use, or nothing
    const App* a = textFile(extension) ? byKey("text") : imageFile(extension) ? byKey("photos") : nullptr;
    if (!a || !replaces(*a)) return {};
    auto now = handler(extension);
    auto exe = leaf(now);
    bool old = now.empty() || standIn(now) == a || byExe(now) == a || !_wcsicmp(exe.c_str(), L"OpenWith.exe") || (a == byKey("photos") && (!_wcsicmp(exe.c_str(), L"rundll32.exe") || !_wcsicmp(exe.c_str(), L"PhotoViewer.dll")));
    return old ? path(*a) : L"";
}

} // namespace vt::defaults
