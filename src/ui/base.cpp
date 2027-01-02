#include "base.h"
#include <cstdarg>
#include <deque>

namespace vt {

std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string a(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), a.data(), n, nullptr, nullptr);
    return a;
}

std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    return s;
}

static std::wstring vformat(const wchar_t* fmt, va_list args) {
    wchar_t b[1024];
    int n = _vsnwprintf_s(b, _countof(b), _TRUNCATE, fmt, args);
    return n < 0 ? std::wstring(b) : std::wstring(b, n);
}

std::wstring format(const wchar_t* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    auto s = vformat(fmt, a);
    va_end(a);
    return s;
}

std::wstring errorText(HRESULT hr) {
    wchar_t* p = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, hr, 0,
                             reinterpret_cast<wchar_t*>(&p), 0, nullptr);
    std::wstring s(p ? p : L"", n);
    if (p) LocalFree(p);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ')) s.pop_back();
    return s.empty() ? format(L"Error 0x%08X", static_cast<unsigned>(hr)) : s;
}

std::wstring dataFolder() {
    static const std::wstring folder = [] {
        std::wstring s;
        // Tests and portable runs can point every process at another folder.
        wchar_t env[MAX_PATH];
        if (DWORD n = GetEnvironmentVariableW(L"VITRINE_DATA", env, MAX_PATH); n && n < MAX_PATH) s = env;
        else {
            PWSTR p = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) s = std::wstring(p) + L"\\Vitrine";
            CoTaskMemFree(p);
        }
        CreateDirectoryW(s.c_str(), nullptr);
        return s;
    }();
    return folder;
}

std::wstring moduleFolder() {
    wchar_t p[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, p, _countof(p));
    std::wstring s(p, n);
    return s.substr(0, s.find_last_of(L'\\'));
}

std::optional<std::string> readFile(const std::wstring& path, size_t limit) {
    Handle h(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    LARGE_INTEGER size;
    if (h.get() == INVALID_HANDLE_VALUE || !GetFileSizeEx(h.get(), &size) || static_cast<size_t>(size.QuadPart) > limit) return {};
    std::string s(static_cast<size_t>(size.QuadPart), 0);
    DWORD got = 0;
    if (!s.empty() && (!ReadFile(h.get(), s.data(), static_cast<DWORD>(s.size()), &got, nullptr) || got != s.size())) return {};
    return s;
}

bool writeFile(const std::wstring& path, std::string_view data) {
    std::wstring tmp = path + L".tmp";
    {
        Handle h(CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
        DWORD put = 0;
        if (h.get() == INVALID_HANDLE_VALUE) return false;
        if (!WriteFile(h.get(), data.data(), static_cast<DWORD>(data.size()), &put, nullptr) || put != data.size()) return false;
        FlushFileBuffers(h.get());
    }
    for (int i = 0;; ++i) { // a virus scanner or a backup can hold the old file for a moment
        if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        DWORD e = GetLastError();
        if (i == 5 || (e != ERROR_SHARING_VIOLATION && e != ERROR_ACCESS_DENIED)) return false;
        Sleep(15);
    }
}

void log(const wchar_t* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    auto line = vformat(fmt, a);
    va_end(a);
    static std::mutex m;
    std::lock_guard lock(m);
    std::wstring path = dataFolder() + L"\\vitrine.log";
    Handle h(CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr));
    if (h.get() == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(h.get(), &size) && size.QuadPart > 512 * 1024) {
        h.reset();
        MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
        h.reset(CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr));
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    auto s = narrow(format(L"%04d-%02d-%02d %02d:%02d:%02d.%03d [%lu] ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                           GetCurrentProcessId()) + line + L"\r\n");
    DWORD put;
    WriteFile(h.get(), s.data(), static_cast<DWORD>(s.size()), &put, nullptr);
}

// ---- UI-thread queue -------------------------------------------------------------------

namespace {
HWND g_sink;
DWORD g_uiThread;
std::mutex g_queueLock;
std::deque<std::function<void()>> g_queue;
std::map<UINT_PTR, std::pair<std::function<void()>, bool>> g_timers;
UINT_PTR g_nextTimer = 1;

LRESULT CALLBACK sinkProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_APP) {
        std::deque<std::function<void()>> work;
        { std::lock_guard lock(g_queueLock); work.swap(g_queue); }
        for (auto& f : work) {
            try { f(); }
            catch (const winrt::hresult_error& e) { log(L"task failed: %08X %s", static_cast<unsigned>(e.code()), e.message().c_str()); }
            catch (const std::exception& e) { log(L"task failed: %S", e.what()); }
        }
        return 0;
    }
    if (m == WM_TIMER) {
        auto it = g_timers.find(w);
        if (it == g_timers.end()) { KillTimer(h, w); return 0; }
        auto fn = it->second.first; // copied because the callback may stop or restart the timer
        if (!it->second.second) { KillTimer(h, w); g_timers.erase(it); }
        fn();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
} // namespace

void initUiThread() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = sinkProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VitrineSink";
    RegisterClassW(&wc);
    g_sink = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    g_uiThread = GetCurrentThreadId();
}

bool onUiThread() { return GetCurrentThreadId() == g_uiThread; }

void post(std::function<void()> fn) {
    bool wake;
    { std::lock_guard lock(g_queueLock); wake = g_queue.empty(); g_queue.push_back(std::move(fn)); }
    if (wake) PostMessageW(g_sink, WM_APP, 0, 0);
}

void background(std::function<void()> fn, bool sta) {
    struct Job { std::function<void()> fn; bool sta; };
    auto* boxed = new Job{ std::move(fn), sta };
    auto run = [](PTP_CALLBACK_INSTANCE inst, void* p) {
        CallbackMayRunLong(inst);
        std::unique_ptr<Job> f(static_cast<Job*>(p));
        HRESULT hr = CoInitializeEx(nullptr, (f->sta ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED) | COINIT_DISABLE_OLE1DDE);
        try { f->fn(); }
        catch (const winrt::hresult_error& e) { log(L"background task failed: %08X %s", static_cast<unsigned>(e.code()), e.message().c_str()); }
        catch (const std::exception& e) { log(L"background task failed: %S", e.what()); }
        f.reset();
        if (SUCCEEDED(hr)) CoUninitialize();
    };
    if (!TrySubmitThreadpoolCallback(run, boxed, nullptr)) delete boxed;
}

void Timer::start(UINT ms, std::function<void()> fn, bool repeat, UINT tolerance) {
    stop();
    id_ = g_nextTimer++;
    UINT_PTR id = id_;
    if (repeat) g_timers[id] = { std::move(fn), true };
    else g_timers[id] = { [this, fn = std::move(fn)] { auto f = fn; id_ = 0; f(); }, false };
    SetCoalescableTimer(g_sink, id, ms, nullptr, tolerance ? tolerance : TIMERV_DEFAULT_COALESCING);
}

void Timer::stop() {
    if (!id_) return;
    KillTimer(g_sink, id_);
    g_timers.erase(id_);
    id_ = 0;
}

// ---- Settings --------------------------------------------------------------------------

Settings& Settings::get() { static Settings s; return s; }

void Settings::load() {
    auto path = dataFolder() + L"\\settings.json";
    if (auto s = readFile(path, 4u << 20)) {
        try {
            root_ = Json::parse(*s);
            if (!root_.isObject()) throw std::runtime_error("settings are not an object");
        } catch (const std::exception& e) {
            log(L"settings.json was unreadable and has been set aside: %S", e.what());
            MoveFileExW(path.c_str(), (path + L".bad").c_str(), MOVEFILE_REPLACE_EXISTING);
            root_ = Json::object();
        }
    }
}

void Settings::set(const std::string& key, Json value) { root_.set(key, std::move(value)); saveSoon(); }
void Settings::saveSoon() { timer_.start(400, [this] { saveNow(); }, false); }
void Settings::saveNow() {
    timer_.stop();
    if (writeFile(dataFolder() + L"\\settings.json", root_.dump())) return;
    log(L"could not save settings: %lu", GetLastError());
    timer_.start(2000, [this] { saveNow(); }, false);
}

} // namespace vt
