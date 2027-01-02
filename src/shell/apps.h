// Installed apps and open windows.
#pragma once
#include "../ui/window.h"

namespace vt {

struct AppInfo {
    std::wstring id;     // AppsFolder name: an AUMID, or a path for classic shortcuts
    std::wstring name;
    std::wstring target; // lower-case executable path, when known
    bool hidden = false; // replaced by another app, so Start leaves it out. Its windows still show in the dock.
    std::wstring words{}; // more words that Start finds it by
};

struct OpenWindow {
    HWND hwnd = nullptr;
    std::wstring app;    // key that groups windows
    std::wstring title;
    bool minimized = false, elevated = false;
};

class Apps {
public:
    static Apps& get();
    void start();
    void stop();
    void loadCatalog(std::function<void()> done = {});
    void replacementsChanged();                      // which Windows apps are replaced
    const std::vector<AppInfo>& catalog() const { return catalog_; }
    const AppInfo* find(const std::wstring& id) const;
    std::vector<OpenWindow> windows; // oldest first
    HWND active = nullptr;
    winrt::event<winrt::delegate<>> changed;         // windows or focus
    winrt::event<winrt::delegate<>> catalogChanged;
    winrt::event<winrt::delegate<>> geometryChanged; // windows may cover different areas now

    std::wstring displayName(const std::wstring& key) const;
    void icon(const std::wstring& key, HWND fallback, int size, std::function<void(Pixels)> done);
    static bool launch(const std::wstring& key, HWND owner = nullptr);
    static void activate(HWND h);
    static void minimize(HWND h);
    static void close(HWND h);
    void rescan();
    void rescanSoon(UINT ms = 40) { if (!scan_.running()) scan_.start(ms, [this] { rescan(); geometryChanged(); }, false); }
    bool ready() const { return loaded_; }

private:
    std::wstring keyFor(HWND h);
    void markReplaced();
    std::vector<AppInfo> catalog_;
    std::map<std::wstring, std::wstring> byTarget_;
    std::map<HWND, std::pair<DWORD, std::wstring>> keys_;
    std::vector<HWINEVENTHOOK> hooks_;
    Timer scan_;
    bool loaded_ = false, loading_ = false;
    static void CALLBACK onEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
};

bool isAppWindow(HWND h);
RECT frameBounds(HWND h); // visible bounds, without the invisible resize border
bool isElevatedWindow(HWND h);

} // namespace vt
