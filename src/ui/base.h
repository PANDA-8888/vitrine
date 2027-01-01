// Strings, paths, settings and the UI-thread queue shared by every Vitrine process.
#pragma once
#include "pch.h"
#include "../core/json.h"

namespace vt {

std::wstring widen(std::string_view s);
std::string narrow(std::wstring_view s);
std::wstring lower(std::wstring s);
std::wstring format(const wchar_t* fmt, ...);
std::wstring errorText(HRESULT hr);

std::wstring dataFolder();              // %LOCALAPPDATA%\Vitrine, created on demand
std::wstring moduleFolder();
std::optional<std::string> readFile(const std::wstring& path, size_t limit = 64u << 20);
bool writeFile(const std::wstring& path, std::string_view data); // atomic replace
void log(const wchar_t* fmt, ...);      // %LOCALAPPDATA%\Vitrine\vitrine.log, size capped

// Runs `fn` on the UI thread. Safe from any thread.
void initUiThread();
void post(std::function<void()> fn);
bool onUiThread();
// Runs `fn` on a worker with COM initialised.
void background(std::function<void()> fn, bool sta = false); // sta: for shell extensions that need a single-threaded apartment

// One timer helper so that quiet timers can share wakeups.
class Timer {
public:
    ~Timer() { stop(); }
    void start(UINT ms, std::function<void()> fn, bool repeat = true, UINT tolerance = 0);
    void stop();
    bool running() const { return id_ != 0; }
private:
    UINT_PTR id_ = 0;
};

// The user's preferences. Saves are coalesced and written atomically.
class Settings {
public:
    static Settings& get();
    void load();
    Json& root() { return root_; }
    const Json& operator[](std::string_view key) const { return root_[key]; }
    void set(const std::string& key, Json value);
    bool flag(std::string_view key, bool fallback) const { return root_[key].boolean(fallback); }
    void saveSoon();
    void saveNow();
private:
    Json root_ = Json::object();
    Timer timer_;
};

struct HandleCloser { void operator()(HANDLE h) const { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
using Handle = std::unique_ptr<void, HandleCloser>;

} // namespace vt
