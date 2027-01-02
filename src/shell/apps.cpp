#include "shell.h"
#include "../ui/defaults.h"
#include <appmodel.h>

namespace vt {

using namespace winrt;

Apps& Apps::get() { static Apps* a = new Apps; return *a; }

RECT frameBounds(HWND h) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) || IsRectEmpty(&r)) GetWindowRect(h, &r);
    return r;
}

bool isAppWindow(HWND h) {
    if (!IsWindowVisible(h) || GetAncestor(h, GA_ROOT) != h) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    if (!(ex & WS_EX_APPWINDOW) && (GetWindow(h, GW_OWNER) || (ex & WS_EX_NOACTIVATE))) return false;
    int cloaked = 0;
    DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked) return false;
    if (GetWindowTextLengthW(h) == 0) return false;
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    return wcscmp(cls, L"Progman") && wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Shell_TrayWnd");
}

static Handle openProcess(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return Handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
}

bool isElevatedWindow(HWND h) {
    auto level = [](HANDLE p) -> DWORD {
        HANDLE t;
        if (!OpenProcessToken(p, TOKEN_QUERY, &t)) return MAXDWORD;
        Handle token(t);
        BYTE b[64];
        DWORD n;
        if (!GetTokenInformation(t, TokenIntegrityLevel, b, sizeof b, &n)) return MAXDWORD;
        PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(b)->Label.Sid;
        return *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
    };
    auto p = openProcess(h);
    return !p || level(p.get()) > level(GetCurrentProcess());
}

static std::wstring propertyText(IPropertyStore* s, const PROPERTYKEY& k) {
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring out;
    if (s && SUCCEEDED(s->GetValue(k, &v)) && v.vt == VT_LPWSTR && v.pwszVal) out = v.pwszVal;
    PropVariantClear(&v);
    return out;
}

// ---- Catalog ---------------------------------------------------------------------------

void Apps::loadCatalog(std::function<void()> done) {
    if (loading_) return;
    loading_ = true;
    background([this, done] {
        std::vector<AppInfo> out;
        com_ptr<IShellItem> folder;
        com_ptr<IEnumShellItems> items;
        if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, __uuidof(IShellItem), folder.put_void())) &&
            SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, __uuidof(IEnumShellItems), items.put_void()))) {
            com_ptr<IShellItem> item;
            while (items->Next(1, item.put(), nullptr) == S_OK) {
                PWSTR id = nullptr, name = nullptr, target = nullptr;
                item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id);
                item->GetDisplayName(SIGDN_NORMALDISPLAY, &name);
                if (auto i2 = item.try_as<IShellItem2>()) i2->GetString(PKEY_Link_TargetParsingPath, &target);
                if (id && name) out.push_back({ id, name, target ? lower(target) : L"" });
                CoTaskMemFree(id); CoTaskMemFree(name); CoTaskMemFree(target);
                item = nullptr;
            }
        }
        // The apps that come with Vitrine keep one name and one place in the dock, with or without a shortcut in Start.
        out.erase(std::remove_if(out.begin(), out.end(), [](auto& a) { return defaults::byExe(a.target.empty() ? a.id : a.target) != nullptr; }), out.end());
        for (auto& a : defaults::apps()) if (GetFileAttributesW(defaults::path(a).c_str()) != INVALID_FILE_ATTRIBUTES) out.push_back({ .id = a.id, .name = a.name, .target = lower(defaults::path(a)), .words = a.words });
        std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE) == CSTR_LESS_THAN; });
        post([this, done, out = std::move(out)]() mutable {
            catalog_ = std::move(out);
            markReplaced();
            byTarget_.clear();
            for (auto& a : catalog_) if (!a.target.empty()) byTarget_.emplace(a.target, a.id);
            loaded_ = true;
            loading_ = false;
            keys_.clear();
            rescan();
            catalogChanged();
            if (done) done();
        });
    });
}

void Apps::markReplaced() {
    for (auto& a : catalog_) {
        if (auto* own = defaults::byId(a.id)) a.hidden = !defaults::replaces(*own) && strcmp(own->key, "files"); // one Calculator at a time; Files is always there
        else if (auto* other = defaults::standIn(a.id, a.target)) a.hidden = defaults::replaces(*other) && find(other->id);
        else a.hidden = false;
    }
}
void Apps::replacementsChanged() { markReplaced(); catalogChanged(); }

const AppInfo* Apps::find(const std::wstring& id) const {
    for (auto& a : catalog_) if (CompareStringOrdinal(a.id.c_str(), -1, id.c_str(), -1, TRUE) == CSTR_EQUAL) return &a;
    return nullptr;
}

std::wstring Apps::displayName(const std::wstring& key) const {
    if (key == kSettingsApp) return L"Desktop Settings";
    if (auto* a = find(key)) return a->name;
    for (auto& w : windows) if (w.app == key) {
        DWORD handle, n = GetFileVersionInfoSizeW(key.c_str(), &handle);
        if (n) {
            std::vector<BYTE> b(n);
            struct { WORD lang, cp; }* tr;
            UINT len;
            wchar_t* text;
            if (GetFileVersionInfoW(key.c_str(), 0, n, b.data()) && VerQueryValueW(b.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) && len &&
                VerQueryValueW(b.data(), format(L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->lang, tr->cp).c_str(), reinterpret_cast<void**>(&text), &len) && len > 1) return text;
        }
        return w.title;
    }
    auto s = key.substr(key.find_last_of(L"\\!") + 1);
    return s;
}

void Apps::icon(const std::wstring& key, HWND fallback, int size, std::function<void(Pixels)> done) {
    background([=] {
        Pixels p;
        com_ptr<IShellItem> item;
        if (key == kSettingsApp) {
            HICON h = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(2), IMAGE_ICON, 256, 256, 0));
            p = pixelsFromIcon(h, 256);
            if (h) DestroyIcon(h);
            post([done, p] { done(p); });
            return;
        }
        if (auto* own = defaults::byId(key)) SHCreateItemFromParsingName(defaults::path(*own).c_str(), nullptr, __uuidof(IShellItem), item.put_void());
        if (!item && key.find(L":\\") == std::wstring::npos) SHCreateItemFromParsingName((L"shell:AppsFolder\\" + key).c_str(), nullptr, __uuidof(IShellItem), item.put_void());
        if (!item) SHCreateItemFromParsingName(key.c_str(), nullptr, __uuidof(IShellItem), item.put_void());
        p = shellImage(item.get(), size, static_cast<SIIGBF>(SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK));
        if (!p && fallback) {
            DWORD_PTR ic = 0;
            SendMessageTimeoutW(fallback, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 200, &ic);
            if (!ic) ic = GetClassLongPtrW(fallback, GCLP_HICON);
            p = pixelsFromIcon(reinterpret_cast<HICON>(ic), size);
        }
        post([done, p] { done(p); });
    }, true); // internet shortcuts, such as Steam games, give their icon only to such a thread
}

bool Apps::launch(const std::wstring& key, HWND owner) {
    AllowSetForegroundWindow(ASFW_ANY);
    bool path = key.find(L":\\") != std::wstring::npos;
    auto* own = defaults::byId(key);
    std::wstring target = own ? defaults::path(*own) : path ? key : L"shell:AppsFolder\\" + key;
    SHELLEXECUTEINFOW e{ sizeof e };
    e.fMask = SEE_MASK_FLAG_LOG_USAGE | SEE_MASK_ASYNCOK;
    e.hwnd = owner;
    e.lpFile = target.c_str();
    e.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&e)) return true;
    log(L"could not open %s: %lu", target.c_str(), GetLastError());
    return false;
}

// ---- Windows ---------------------------------------------------------------------------

std::wstring Apps::keyFor(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    auto it = keys_.find(h);
    if (it != keys_.end() && it->second.first == pid) return it->second.second;
    if (pid == GetCurrentProcessId()) return kSettingsApp;
    std::wstring key;
    com_ptr<IPropertyStore> ps;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, __uuidof(IPropertyStore), ps.put_void()))) key = propertyText(ps.get(), PKEY_AppUserModel_ID);
    bool settled = true;
    if (key.empty() || (loaded_ && !find(key))) {
        auto p = openProcess(h);
        wchar_t b[1024];
        UINT32 n = 1024;
        if (key.empty() && p && GetApplicationUserModelId(p.get(), &n, b) == ERROR_SUCCESS) key = b;
        DWORD m = 1024;
        if ((key.empty() || !find(key)) && p && QueryFullProcessImageNameW(p.get(), 0, b, &m)) {
            std::wstring exe(b, m);
            auto t = byTarget_.find(lower(exe));
            if (t != byTarget_.end()) key = t->second;
            else if (key.empty()) { key = exe; settled = lower(exe).find(L"applicationframehost") == std::wstring::npos; }
        }
    }
    if (settled) keys_[h] = { pid, key };
    return key;
}

void Apps::rescan() {
    std::vector<OpenWindow> now;
    EnumWindows([](HWND h, LPARAM p) -> BOOL { if (isAppWindow(h)) reinterpret_cast<std::vector<OpenWindow>*>(p)->push_back({ h }); return TRUE; }, reinterpret_cast<LPARAM>(&now));
    std::vector<OpenWindow> next;
    auto take = [&](HWND h) {
        OpenWindow w{ h, keyFor(h), {}, IsIconic(h) != 0 };
        wchar_t t[256] = {};
        InternalGetWindowText(h, t, 256);
        w.title = t;
        next.push_back(std::move(w));
    };
    for (auto& w : windows) if (std::any_of(now.begin(), now.end(), [&](auto& n) { return n.hwnd == w.hwnd; })) take(w.hwnd);
    for (auto it = now.rbegin(); it != now.rend(); ++it) if (std::none_of(next.begin(), next.end(), [&](auto& n) { return n.hwnd == it->hwnd; })) take(it->hwnd);
    for (auto it = keys_.begin(); it != keys_.end();) it = IsWindow(it->first) ? std::next(it) : keys_.erase(it);
    HWND fg = GetForegroundWindow();
    fg = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    DWORD owner = 0;
    if (fg) GetWindowThreadProcessId(fg, &owner);
    auto listed = [&](HWND h) { return std::any_of(next.begin(), next.end(), [&](auto& w) { return w.hwnd == h; }); };
    if (owner == GetCurrentProcessId() && !listed(fg) && listed(active)) fg = active; // using the dock or bar keeps the last app
    bool same = next.size() == windows.size() && fg == active && std::equal(next.begin(), next.end(), windows.begin(), [](auto& a, auto& b) {
        return a.hwnd == b.hwnd && a.app == b.app && a.title == b.title && a.minimized == b.minimized; });
    windows = std::move(next);
    active = fg;
    if (!same) changed();
}

void CALLBACK Apps::onEvent(HWINEVENTHOOK, DWORD ev, HWND h, LONG object, LONG child, DWORD, DWORD) {
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !h) return;
    auto& a = get();
    if (ev != EVENT_SYSTEM_FOREGROUND && GetAncestor(h, GA_ROOT) != h) return;
    if (ev == EVENT_OBJECT_NAMECHANGE && std::none_of(a.windows.begin(), a.windows.end(), [&](auto& w) { return w.hwnd == h; })) return;
    a.rescanSoon(ev == EVENT_OBJECT_NAMECHANGE ? 250 : 40);
}

void Apps::start() {
    auto hook = [&](DWORD lo, DWORD hi) { hooks_.push_back(SetWinEventHook(lo, hi, nullptr, onEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS)); };
    hook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND);
    hook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND);
    hook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE); // destroy, show, hide
    hook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE);
    hook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND);
    // Location changes are deliberately not hooked: Windows also raises them for every pointer move.
    hook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED);
    rescan();
    loadCatalog();
}

void Apps::stop() { for (auto h : hooks_) UnhookWinEvent(h); hooks_.clear(); }

void Apps::activate(HWND h) {
    if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);
    if (!SetForegroundWindow(h)) SwitchToThisWindow(h, TRUE);
}
void Apps::minimize(HWND h) { PostMessageW(h, WM_SYSCOMMAND, SC_MINIMIZE, 0); }
void Apps::close(HWND h) { PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0); }

} // namespace vt
