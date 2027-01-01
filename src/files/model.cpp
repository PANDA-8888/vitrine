#include "files.h"
#include <shlwapi.h>
#include <sherrors.h>

namespace vt::files {

using winrt::com_ptr;

std::wstring Entry::extension() const {
    if (folder()) return {};
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos || dot == 0 ? L"" : lower(name.substr(dot));
}

std::wstring longPath(const std::wstring& p) {
    if (p.size() < 240 || p.rfind(L"\\\\?\\", 0) == 0) return p;
    return p.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + p.substr(2) : L"\\\\?\\" + p;
}
std::wstring leafOf(const std::wstring& p) {
    std::wstring s = p;
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    if (s.size() <= 3) return s;
    return s.substr(s.find_last_of(L'\\') + 1);
}
std::wstring parentOf(const std::wstring& p) {
    std::wstring s = p;
    while (s.size() > 3 && s.back() == L'\\') s.pop_back();
    if (s.size() <= 3) return {};
    size_t at = s.find_last_of(L'\\');
    if (at == std::wstring::npos || (s.rfind(L"\\\\", 0) == 0 && s.find(L'\\', s.find(L'\\', 2) + 1) == std::wstring::npos)) return {};
    return at <= 2 ? s.substr(0, 3) : s.substr(0, at);
}
std::wstring join(const std::wstring& f, const std::wstring& n) { return !f.empty() && f.back() == L'\\' ? f + n : f + L"\\" + n; }

bool statEntry(const std::wstring& path, Entry& e) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(longPath(path).c_str(), GetFileExInfoStandard, &d)) return false;
    e.path = path;
    e.name = leafOf(path);
    e.attributes = d.dwFileAttributes;
    e.size = static_cast<uint64_t>(d.nFileSizeHigh) << 32 | d.nFileSizeLow;
    e.modified = d.ftLastWriteTime;
    return true;
}

std::wstring sizeText(uint64_t b) { wchar_t s[64] = {}; StrFormatByteSizeW(static_cast<LONGLONG>(b), s, 64); return s; }

std::wstring dateText(const FILETIME& t) {
    if (!t.dwHighDateTime) return {};
    SYSTEMTIME u, l, n;
    FileTimeToSystemTime(&t, &u);
    SystemTimeToTzSpecificLocalTime(nullptr, &u, &l);
    GetLocalTime(&n);
    wchar_t d[60] = {}, h[40] = {};
    bool today = l.wYear == n.wYear && l.wMonth == n.wMonth && l.wDay == n.wDay;
    if (today) wcscpy_s(d, L"Today"); else GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &l, nullptr, d, 60, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &l, nullptr, h, 40);
    return std::wstring(d) + L", " + h;
}

std::wstring typeText(const Entry& e) {
    static std::map<std::wstring, std::wstring> cache; // UI thread only
    std::wstring key = e.folder() ? L"\\" : e.extension();
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    SHFILEINFOW i{};
    SHGetFileInfoW(e.folder() ? L"folder" : (L"x" + key).c_str(), e.folder() ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &i, sizeof i, SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES);
    return cache[key] = i.szTypeName;
}

void listFolder(const std::wstring& path, bool hidden, Cancel cancel, std::function<void(Entries, std::wstring)> done) {
    background([=] {
        Entries out;
        std::wstring error;
        WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileExW(longPath(join(path, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            if (e != ERROR_FILE_NOT_FOUND) error = e == ERROR_ACCESS_DENIED ? L"You don’t have permission to open this folder." : errorText(HRESULT_FROM_WIN32(e));
        } else {
            do {
                if (*cancel) break;
                if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
                if (!hidden && (d.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) continue;
                out.push_back({ d.cFileName, join(path, d.cFileName), static_cast<uint64_t>(d.nFileSizeHigh) << 32 | d.nFileSizeLow, d.ftLastWriteTime, d.dwFileAttributes });
            } while (FindNextFileW(h, &d));
            FindClose(h);
        }
        if (!*cancel) post([=, out = std::move(out)]() mutable { if (!*cancel) done(std::move(out), error); });
    });
}

// ---- Operations ------------------------------------------------------------------------

struct Sink : winrt::implements<Sink, IFileOperationProgressSink> {
    Cancel cancel;
    std::function<void(Progress)> update;
    Progress state;
    ULONGLONG last = 0;
    HRESULT failure = S_OK;
    void send(bool force = false) {
        ULONGLONG now = GetTickCount64();
        if (!force && now - last < 80) return;
        last = now;
        post([u = update, s = state] { u(s); });
    }
    HRESULT item(IShellItem* i) {
        PWSTR n = nullptr;
        if (i && SUCCEEDED(i->GetDisplayName(SIGDN_NORMALDISPLAY, &n)) && n) state.item = n;
        CoTaskMemFree(n);
        send();
        return *cancel ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK;
    }
    HRESULT after(HRESULT hr, IShellItem* made) {
        if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED) && hr != COPYENGINE_E_USER_CANCELLED) failure = hr;
        PWSTR p = nullptr;
        if (SUCCEEDED(hr) && made && SUCCEEDED(made->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) state.created.push_back(p);
        CoTaskMemFree(p);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE StartOperations() noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem* i, LPCWSTR) noexcept override { return item(i); }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT hr, IShellItem* made) noexcept override { return after(hr, made); }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem* i, IShellItem*, LPCWSTR) noexcept override { return item(i); }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT hr, IShellItem* made) noexcept override { return after(hr, made); }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem* i, IShellItem*, LPCWSTR) noexcept override { return item(i); }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT hr, IShellItem* made) noexcept override { return after(hr, made); }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD, IShellItem* i) noexcept override { return item(i); }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT hr, IShellItem*) noexcept override { return after(hr, nullptr); }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT hr, IShellItem* made) noexcept override { return after(hr, made); }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT total, UINT done) noexcept override {
        state.fraction = total ? static_cast<float>(done) / total : 0;
        send();
        return *cancel ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResetTimer() noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() noexcept override { return S_OK; }
};

void perform(const Operation& op, HWND owner, Cancel cancel, std::function<void(Progress)> update) {
    // The shell's conflict dialogs need a single-threaded apartment of their own.
    std::thread([=] {
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        {
            auto sink = winrt::make_self<Sink>();
            sink->cancel = cancel;
            sink->update = update;
            static const wchar_t* titles[] = { L"Copying", L"Moving", L"Moving to the Recycle Bin", L"Deleting", L"Renaming", L"Creating folder" };
            sink->state.title = titles[static_cast<int>(op.type)];
            sink->send(true);
            auto item = [](const std::wstring& p) { com_ptr<IShellItem> i; winrt::check_hresult(SHCreateItemFromParsingName(p.c_str(), nullptr, __uuidof(IShellItem), i.put_void())); return i; };
            HRESULT hr = S_OK;
            BOOL aborted = FALSE;
            try {
                com_ptr<IFileOperation> f;
                winrt::check_hresult(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, __uuidof(IFileOperation), f.put_void()));
                DWORD flags = FOF_SILENT | FOF_NOCONFIRMMKDIR | FOFX_SHOWELEVATIONPROMPT | FOFX_ADDUNDORECORD;
                using T = Operation::Type;
                if (op.type == T::Recycle) flags |= FOFX_RECYCLEONDELETE | FOF_ALLOWUNDO | FOF_WANTNUKEWARNING | FOF_NOCONFIRMATION;
                if (op.type == T::Delete) flags |= FOF_NOCONFIRMATION; // confirmed by our own dialog first
                if (op.type == T::NewFolder) flags |= FOF_RENAMEONCOLLISION;
                f->SetOperationFlags(flags);
                f->SetOwnerWindow(owner);
                DWORD cookie;
                f->Advise(sink.get(), &cookie);
                if (op.type == T::NewFolder) winrt::check_hresult(f->NewItem(item(op.sources.at(0)).get(), FILE_ATTRIBUTE_DIRECTORY, op.target.c_str(), nullptr, nullptr));
                com_ptr<IShellItem> to;
                if (op.type == T::Copy || op.type == T::Move) to = item(op.target);
                if (op.type != T::NewFolder) for (auto& s : op.sources) {
                    auto i = item(s);
                    if (op.type == T::Copy) {
                        // Copying into the same folder makes a numbered copy, as Explorer does.
                        bool here = CompareStringOrdinal(parentOf(s).c_str(), -1, op.target.c_str(), -1, TRUE) == CSTR_EQUAL;
                        if (here) f->SetOperationFlags(flags | FOF_RENAMEONCOLLISION);
                        hr = f->CopyItem(i.get(), to.get(), nullptr, nullptr);
                    } else if (op.type == T::Move) hr = f->MoveItem(i.get(), to.get(), nullptr, nullptr);
                    else if (op.type == T::Rename) hr = f->RenameItem(i.get(), op.target.c_str(), nullptr);
                    else hr = f->DeleteItem(i.get(), nullptr);
                    winrt::check_hresult(hr);
                }
                hr = f->PerformOperations();
                f->GetAnyOperationsAborted(&aborted);
                f->Unadvise(cookie);
            } catch (const winrt::hresult_error& e) { hr = e.code(); }
            auto& s = sink->state;
            s.finished = true;
            s.cancelled = aborted || *cancel || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED);
            if (!s.cancelled && FAILED(hr)) s.error = errorText(hr);
            else if (!s.cancelled && FAILED(sink->failure)) s.error = errorText(sink->failure);
            sink->send(true);
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }).detach();
}

// ---- Clipboard, compatible with Explorer -----------------------------------------------

static UINT effectFormat() { static UINT f = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT); return f; }

bool copyToClipboard(HWND h, const std::vector<std::wstring>& paths, bool cut) {
    std::wstring all;
    for (auto& p : paths) { all += p; all += L'\0'; }
    all += L'\0';
    size_t bytes = sizeof(DROPFILES) + all.size() * sizeof(wchar_t);
    HGLOBAL g = GlobalAlloc(GHND, bytes), e = GlobalAlloc(GHND, sizeof(DWORD));
    if (!g || !e || !OpenClipboard(h)) { if (g) GlobalFree(g); if (e) GlobalFree(e); return false; }
    auto* d = static_cast<DROPFILES*>(GlobalLock(g));
    d->pFiles = sizeof(DROPFILES);
    d->fWide = TRUE;
    memcpy(d + 1, all.data(), all.size() * sizeof(wchar_t));
    GlobalUnlock(g);
    *static_cast<DWORD*>(GlobalLock(e)) = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY | DROPEFFECT_LINK;
    GlobalUnlock(e);
    EmptyClipboard();
    bool ok = SetClipboardData(CF_HDROP, g) != nullptr;
    if (!ok) GlobalFree(g);
    if (!SetClipboardData(effectFormat(), e)) GlobalFree(e);
    CloseClipboard();
    return ok;
}

bool canPaste() { return IsClipboardFormatAvailable(CF_HDROP) != 0; }

bool pasteFromClipboard(HWND h, std::vector<std::wstring>& paths, bool& move) {
    move = false;
    if (!canPaste() || !OpenClipboard(h)) return false;
    if (auto d = static_cast<HDROP>(GetClipboardData(CF_HDROP))) for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
        std::wstring s(DragQueryFileW(d, i, nullptr, 0), 0);
        DragQueryFileW(d, i, s.data(), static_cast<UINT>(s.size() + 1));
        paths.push_back(std::move(s));
    }
    if (HANDLE e = GetClipboardData(effectFormat())) if (auto* v = static_cast<DWORD*>(GlobalLock(e))) { move = (*v & DROPEFFECT_MOVE) != 0; GlobalUnlock(e); }
    CloseClipboard();
    return !paths.empty();
}

} // namespace vt::files
