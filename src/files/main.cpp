#include "files.h"
#include "../version.h"
#include <shlwapi.h>

namespace vt {

using namespace files;
using winrt::com_ptr;

namespace {

const wchar_t kThisPc[] = L"\\This PC";
enum class Sort { Name, Modified, Type, Size };

struct Tab {
    std::wstring path = kThisPc;
    std::vector<std::wstring> back, forward;
    Entries entries;
    std::wstring error;
    std::set<std::wstring> selected;
    int cursor = -1, anchor = -1;
    float scroll = 0;
    Sort sort = Sort::Name;
    bool descending = false, loading = false;
    bool searching = false;
    EditState query;
    Query filter;
    SearchUpdate status;
    Cancel cancel = std::make_shared<std::atomic<bool>>(false);
    ~Tab() { *cancel = true; }
};

struct Place { std::wstring name, path; std::string icon; bool custom = false; };

std::wstring known(REFKNOWNFOLDERID id) { PWSTR p = nullptr; std::wstring s; if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &p))) s = p; CoTaskMemFree(p); return s; }
bool same(const std::wstring& a, const std::wstring& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; }

} // namespace

class FilesWindow;
static std::unique_ptr<FilesWindow> g_window;

// Notifies on the UI thread when the open folder changes on disk.
class FolderWatch {
public:
    ~FolderWatch() { stop(); }
    void start(const std::wstring& path, std::function<void()> changed) {
        stop();
        handle_ = FindFirstChangeNotificationW(longPath(path).c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
        if (handle_ == INVALID_HANDLE_VALUE) return;
        changed_ = std::move(changed);
        arm();
    }
    void stop() {
        if (wait_) UnregisterWaitEx(wait_, INVALID_HANDLE_VALUE);
        if (handle_ != INVALID_HANDLE_VALUE) FindCloseChangeNotification(handle_);
        wait_ = nullptr;
        handle_ = INVALID_HANDLE_VALUE;
        ++epoch_;
        timer_.stop();
    }
private:
    void arm() {
        auto* ctx = new std::pair<FolderWatch*, int>(this, epoch_);
        ctx_.reset(ctx);
        RegisterWaitForSingleObject(&wait_, handle_, [](void* p, BOOLEAN) { auto c = *static_cast<std::pair<FolderWatch*, int>*>(p); post([c] { c.first->fired(c.second); }); }, ctx, INFINITE, WT_EXECUTEONLYONCE);
    }
    void fired(int epoch) {
        if (epoch != epoch_) return;
        timer_.start(200, [this] { // many changes in a row refresh once
            auto f = changed_;
            if (wait_) UnregisterWaitEx(wait_, nullptr);
            wait_ = nullptr;
            if (handle_ != INVALID_HANDLE_VALUE && FindNextChangeNotification(handle_)) arm();
            f();
        }, false);
    }
    HANDLE handle_ = INVALID_HANDLE_VALUE, wait_ = nullptr;
    std::unique_ptr<std::pair<FolderWatch*, int>> ctx_;
    std::function<void()> changed_;
    Timer timer_;
    int epoch_ = 0;
};

class FilesWindow : public Window {
public:
    static constexpr float kSide = 208, kTabs = 44, kTool = 50, kStatus = 30, kPreview = 280, kRow = 32, kHead = 30;
    static constexpr float kCellW = 128, kCellH = 136;

    std::vector<std::unique_ptr<Tab>> tabs;
    size_t current = 0;
    std::vector<Place> places, drives;
    bool grid = false, preview = false, hidden = false, peek = false;
    std::wstring renaming;
    EditState rename, address;
    bool editingPath = false;
    std::vector<std::pair<int, Progress>> jobs;
    std::map<int, Cancel> jobCancel;
    int nextJob = 1;
    std::wstring message;
    Timer messageTimer;
    FolderWatch watch;
    std::map<std::wstring, Pixels> icons;
    std::set<std::wstring> asked;
    std::wstring previewPath, previewText;
    Pixels previewImage;
    com_ptr<IDropTarget> drop;
    std::wstring dropTarget;
    RectF listRect;
    std::map<std::wstring, uint64_t> freeSpace, totalSpace;

    Tab& tab() { return *tabs[current]; }

    void open(const std::wstring& path, const std::wstring* query) {
        auto& s = Settings::get();
        grid = s["filesView"].string() == "grid";
        preview = s.flag("filesPreview", true);
        hidden = s.flag("filesHidden", false);
        loadPlaces();
        POINT p;
        GetCursorPos(&p);
        HMONITOR m = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
        RECT w = monitorRect(m, true);
        float k = monitorScale(m);
        int W = std::min<int>(static_cast<int>(1120 * k), w.right - w.left - 20), H = std::min<int>(static_cast<int>(700 * k), w.bottom - w.top - 20);
        int x = (w.left + w.right - W) / 2, y = (w.top + w.bottom - H) / 2;
        create({ .title = L"Vitrine Files", .style = WS_OVERLAPPEDWINDOW, .exStyle = 0 }, { x, y, x + W, y + H });
        BOOL dark = theme().dark;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
        DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof round);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        addGlass(Glass::Kind::Frosted, 0, { -40, -40, 1, 1 });
        onSize();
        initDrop();
        newTab(path);
        if (query) { beginSearch(); tab().query.set(*query); runSearch(); }
        show(true);
    }

    void onSize() override {
        if (!glass) return;
        RectF c = client(); // the glass rim and shadow lie outside the window; DWM draws the frame
        glass->setRect({ -3 * scale, -3 * scale, (c.r + 3) * scale, (c.b + 3) * scale }, false);
    }
    void onDpi() override { icons.clear(); asked.clear(); }
    void onThemeChanged() override { BOOL dark = theme().dark; DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark); }

    // ---- Places ------------------------------------------------------------------------

    void loadPlaces() {
        places.clear();
        auto add = [&](const wchar_t* name, REFKNOWNFOLDERID id, const char* icon) { auto p = known(id); if (!p.empty()) places.push_back({ name, p, icon }); };
        add(L"Home", FOLDERID_Profile, "home"); add(L"Desktop", FOLDERID_Desktop, "desktop"); add(L"Documents", FOLDERID_Documents, "document"); add(L"Downloads", FOLDERID_Downloads, "download");
        add(L"Pictures", FOLDERID_Pictures, "picture"); add(L"Music", FOLDERID_Music, "music"); add(L"Videos", FOLDERID_Videos, "video");
        for (auto& f : Settings::get()["favorites"].items()) { auto p = widen(f.string()); places.push_back({ leafOf(p), p, "star", true }); }
        drives.clear();
        DWORD bits = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) if (bits & (1u << i)) { std::wstring p = { static_cast<wchar_t>(L'A' + i), L':', L'\\' }; drives.push_back({ p.substr(0, 2), p, "drive" }); }
        background([ds = drives] { // a disconnected network drive can take a while to answer
            for (auto& d : ds) {
                SHFILEINFOW i{};
                SHGetFileInfoW(d.path.c_str(), 0, &i, sizeof i, SHGFI_DISPLAYNAME);
                ULARGE_INTEGER avail{}, total{};
                GetDiskFreeSpaceExW(d.path.c_str(), &avail, &total, nullptr);
                post([path = d.path, name = std::wstring(i.szDisplayName), a = avail.QuadPart, t = total.QuadPart] { if (g_window) g_window->driveInfo(path, name, a, t); });
            }
        });
    }
    void driveInfo(const std::wstring& path, const std::wstring& name, uint64_t a, uint64_t t) {
        for (auto& d : drives) if (d.path == path) { if (!name.empty()) d.name = name; freeSpace[path] = a; totalSpace[path] = t; }
        invalidate();
    }
    std::wstring titleOf(const std::wstring& path) const {
        if (path == kThisPc) return L"This PC";
        for (auto& p : places) if (same(p.path, path)) return p.name;
        for (auto& d : drives) if (same(d.path, path)) return d.name;
        return leafOf(path);
    }

    // ---- Navigation --------------------------------------------------------------------

    void newTab(const std::wstring& path) {
        auto t = std::make_unique<Tab>();
        if (!tabs.empty()) { t->sort = tab().sort; t->descending = tab().descending; }
        tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(tabs.empty() ? 0 : current + 1), std::move(t));
        current = tabs.size() == 1 ? 0 : current + 1;
        navigate(path, false);
    }
    void closeTab(size_t i) {
        if (tabs.size() == 1) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
        tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(i));
        if (current >= tabs.size() || (current > i)) --current;
        selectTab(current);
    }
    void selectTab(size_t i) { current = i; renaming.clear(); editingPath = false; watchCurrent(); refresh(); invalidate(); }
    void watchCurrent() { if (tab().path == kThisPc || tab().searching) watch.stop(); else watch.start(tab().path, [this] { refresh(); }); }

    void navigate(std::wstring path, bool record = true) {
        auto& t = tab();
        if (path.empty()) path = kThisPc;
        if (path.size() == 2 && path[1] == L':') path += L'\\';
        if (record && !same(t.path, path)) { t.back.push_back(t.path); t.forward.clear(); }
        t.path = path;
        t.searching = false;
        t.entries.clear();
        t.selected.clear();
        t.error.clear();
        t.cursor = t.anchor = -1;
        t.scroll = 0;
        renaming.clear();
        editingPath = false;
        editing = nullptr;
        focus.clear();
        SetWindowTextW(hwnd, (titleOf(path) + L" - Vitrine Files").c_str());
        watchCurrent();
        refresh();
        updatePreview();
        invalidate();
    }
    void goBack() { auto& t = tab(); if (t.searching) { endSearch(); return; } if (t.back.empty()) return; auto p = t.back.back(); t.back.pop_back(); t.forward.push_back(t.path); navigate(p, false); }
    void goForward() { auto& t = tab(); if (t.forward.empty()) return; auto p = t.forward.back(); t.forward.pop_back(); t.back.push_back(t.path); navigate(p, false); }
    void goUp() { auto& t = tab(); if (t.path == kThisPc) return; auto from = t.path, p = parentOf(t.path); navigate(p); tab().selected = { from }; }

    void refresh(const std::vector<std::wstring>& select = {}) {
        auto& t = tab();
        if (t.searching) return;
        if (t.path == kThisPc) { t.entries.clear(); loadPlaces(); for (auto& d : drives) { Entry e; e.name = d.name; e.path = d.path; e.attributes = FILE_ATTRIBUTE_DIRECTORY; t.entries.push_back(e); } return; }
        *t.cancel = true;
        t.cancel = std::make_shared<std::atomic<bool>>(false);
        t.loading = true;
        listFolder(t.path, hidden, t.cancel, [this, c = t.cancel, select](Entries e, std::wstring error) {
            for (auto& x : tabs) if (x->cancel == c) {
                x->loading = false;
                x->entries = std::move(e);
                x->error = error;
                sortTab(*x);
                if (!select.empty()) { x->selected = { select.begin(), select.end() }; }
                std::set<std::wstring> keep;
                for (auto& en : x->entries) if (x->selected.count(en.path)) keep.insert(en.path);
                x->selected = keep;
                x->cursor = -1;
                for (size_t i = 0; i < x->entries.size(); ++i) if (x->selected.count(x->entries[i].path)) { x->cursor = static_cast<int>(i); break; }
                if (!select.empty() && x.get() == &tab()) reveal(x->cursor);
            }
            updatePreview();
            invalidate();
        });
    }

    void sortTab(Tab& t) {
        auto stamp = [](const Entry& e) { return static_cast<uint64_t>(e.modified.dwHighDateTime) << 32 | e.modified.dwLowDateTime; };
        std::stable_sort(t.entries.begin(), t.entries.end(), [&](const Entry& a, const Entry& b) {
            if (a.folder() != b.folder()) return a.folder();
            int c = 0;
            if (t.sort == Sort::Modified) c = stamp(a) < stamp(b) ? -1 : stamp(a) > stamp(b);
            else if (t.sort == Sort::Size) c = a.size < b.size ? -1 : a.size > b.size;
            else if (t.sort == Sort::Type) c = a.extension().compare(b.extension());
            if (!c) return (StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0) != (t.descending && t.sort == Sort::Name);
            return (c < 0) != t.descending;
        });
    }
    void sortBy(Sort s) { auto& t = tab(); if (t.sort == s) t.descending = !t.descending; else { t.sort = s; t.descending = s == Sort::Modified || s == Sort::Size; } sortTab(t); invalidate(); }

    // ---- Search ------------------------------------------------------------------------

    void beginSearch() {
        auto& t = tab();
        if (!t.searching) {
            t.searching = true;
            t.filter = {};
            t.filter.folder = t.path;
            t.filter.everywhere = t.path == kThisPc;
            t.query.set(L"");
            t.entries.clear();
            t.selected.clear();
            t.cursor = -1;
            t.status = { {}, true, L"", L"", 0 };
            watch.stop();
        }
        Window::setFocus("search", false);
    }
    void endSearch() { auto& t = tab(); *t.cancel = true; t.searching = false; t.query.set(L""); navigate(t.path, false); }
    void runSearch() {
        auto& t = tab();
        if (!t.searching) return;
        *t.cancel = true;
        t.cancel = std::make_shared<std::atomic<bool>>(false);
        t.entries.clear();
        t.selected.clear();
        t.cursor = -1;
        t.scroll = 0;
        t.filter.text = t.query.text;
        bool blank = t.filter.text.find_first_not_of(L' ') == std::wstring::npos;
        if (blank && t.filter.kind == Kind::Any && t.filter.when == When::Any) { t.status = { {}, true, L"", L"", 0 }; invalidate(); return; }
        t.status = { {}, false, L"Searching", L"", 0 };
        search(t.filter, t.cancel, [this, c = t.cancel](SearchUpdate u) {
            for (auto& x : tabs) if (x->cancel == c) {
                for (auto& e : u.found) x->entries.push_back(e);
                u.found.clear();
                x->status = u;
            }
            invalidate();
        });
        invalidate();
    }
    Timer typing;
    void queryChanged() { typing.start(160, [this] { runSearch(); }, false); }

    // ---- Operations --------------------------------------------------------------------

    void say(const std::wstring& s) { message = s; messageTimer.start(6000, [this] { message.clear(); invalidate(); }, false); invalidate(); }
    std::vector<std::wstring> selection() { auto& t = tab(); std::vector<std::wstring> v; for (auto& e : t.entries) if (t.selected.count(e.path)) v.push_back(e.path); return v; }
    std::wstring folder() { return tab().path == kThisPc || tab().searching ? L"" : tab().path; }

    void run(Operation op) {
        if (op.sources.empty()) return;
        int id = nextJob++;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        jobCancel[id] = cancel;
        jobs.push_back({ id, {} });
        auto type = op.type;
        perform(op, hwnd, cancel, [this, id, type, sources = op.sources](Progress p) {
            auto it = std::find_if(jobs.begin(), jobs.end(), [&](auto& j) { return j.first == id; });
            if (it == jobs.end()) return;
            it->second = p;
            if (p.finished) {
                jobs.erase(it);
                jobCancel.erase(id);
                if (!p.error.empty()) say(p.error);
                else if (p.cancelled) say(L"Cancelled. Items finished before that stay where they are.");
                auto& t = tab();
                if (t.searching && type != Operation::Type::Copy) t.entries.erase(std::remove_if(t.entries.begin(), t.entries.end(), [](auto& e) { return GetFileAttributesW(longPath(e.path).c_str()) == INVALID_FILE_ATTRIBUTES; }), t.entries.end());
                refresh(type == Operation::Type::Recycle || type == Operation::Type::Delete ? std::vector<std::wstring>{} : p.created);
                if (type == Operation::Type::NewFolder && p.created.size() == 1) beginRename(p.created[0]);
            }
            invalidate();
        });
        invalidate();
    }
    void paste() {
        Operation op;
        bool move = false;
        if (folder().empty() || !pasteFromClipboard(hwnd, op.sources, move)) return;
        op.type = move ? Operation::Type::Move : Operation::Type::Copy;
        op.target = folder();
        if (move && OpenClipboard(hwnd)) { EmptyClipboard(); CloseClipboard(); } // a cut can only be pasted once
        run(op);
    }
    void remove(bool forever) {
        auto s = selection();
        if (s.empty() || tab().path == kThisPc) return;
        if (forever) {
            std::wstring q = s.size() == 1 ? L"Permanently delete “" + leafOf(s[0]) + L"”?" : format(L"Permanently delete these %zu items?", s.size());
            if (MessageBoxW(hwnd, (q + L"\n\nThis can’t be undone.").c_str(), L"Delete", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) return;
        }
        run({ forever ? Operation::Type::Delete : Operation::Type::Recycle, s, {} });
    }
    void beginRename(const std::wstring& path) {
        renaming = path;
        rename.set(leafOf(path));
        size_t dot = rename.text.find_last_of(L'.');
        bool dir = (GetFileAttributesW(longPath(path).c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        rename.anchor = 0;
        rename.caret = static_cast<int>(dir || dot == std::wstring::npos || dot == 0 ? rename.text.size() : dot);
        Window::setFocus("rename", false);
    }
    void commitRename() {
        auto path = std::exchange(renaming, {});
        editing = nullptr;
        focus.clear();
        if (path.empty() || rename.text.empty() || rename.text == leafOf(path)) { invalidate(); return; }
        if (rename.text.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) { say(L"A name can’t contain \\ / : * ? \" < > |"); return; }
        run({ Operation::Type::Rename, { path }, rename.text });
    }
    void openEntry(const Entry& e) {
        if (e.folder()) { navigate(e.path); return; }
        SHELLEXECUTEINFOW x{ sizeof x };
        x.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_ASYNCOK;
        x.hwnd = hwnd;
        x.lpFile = e.path.c_str();
        auto dir = parentOf(e.path);
        x.lpDirectory = dir.c_str();
        x.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&x) && GetLastError() != ERROR_CANCELLED) say(errorText(HRESULT_FROM_WIN32(GetLastError())));
    }
    void openSelected() { auto& t = tab(); auto s = t.selected; for (auto& e : Entries(t.entries)) if (s.count(e.path)) { openEntry(e); if (e.folder()) return; } }

    void shellMenu(POINT p, const std::vector<std::wstring>& paths) {
        com_ptr<IShellItemArray> items;
        com_ptr<IContextMenu> menu;
        std::vector<PIDLIST_ABSOLUTE> ids;
        for (auto& s : paths) { PIDLIST_ABSOLUTE id = nullptr; if (SUCCEEDED(SHParseDisplayName(s.c_str(), nullptr, &id, 0, nullptr))) ids.push_back(id); }
        if (!ids.empty() && SUCCEEDED(SHCreateShellItemArrayFromIDLists(static_cast<UINT>(ids.size()), const_cast<PCIDLIST_ABSOLUTE*>(ids.data()), items.put())) &&
            SUCCEEDED(items->BindToHandler(nullptr, BHID_SFUIObject, __uuidof(IContextMenu), menu.put_void()))) {
            HMENU m = CreatePopupMenu();
            if (SUCCEEDED(menu->QueryContextMenu(m, 0, 1, 0x7FFF, CMF_NORMAL | CMF_EXTENDEDVERBS))) {
                context_ = menu.try_as<IContextMenu3>();
                int id = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, hwnd, nullptr);
                context_ = nullptr;
                if (id > 0) { CMINVOKECOMMANDINFOEX c{ sizeof c, CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE, hwnd, MAKEINTRESOURCEA(id - 1) }; c.lpVerbW = MAKEINTRESOURCEW(id - 1); c.nShow = SW_SHOWNORMAL; c.ptInvoke = p; menu->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&c)); }
            }
            DestroyMenu(m);
        }
        for (auto id : ids) CoTaskMemFree(id);
    }
    com_ptr<IContextMenu3> context_;

    void itemMenu(POINT p) {
        auto s = selection();
        auto& t = tab();
        bool one = s.size() == 1, pc = t.path == kThisPc;
        Entry e;
        bool dir = one && statEntry(s[0], e) && e.folder();
        std::vector<MenuItem> m;
        m.push_back({ L"Open", dir ? "folder" : "file", [this] { openSelected(); }, true, false, L"Enter" });
        if (dir) m.push_back({ L"Open in new tab", "plus", [this, x = s[0]] { newTab(x); } });
        if (t.searching && one) m.push_back({ L"Show in folder", "folder", [this, x = s[0]] { navigate(parentOf(x)); refresh({ x }); } });
        m.push_back({ L"Quick preview", "preview", [this] { peek = true; updatePreview(); invalidate(); }, one, false, L"Space" });
        m.push_back(MenuItem::separator());
        m.push_back({ L"Cut", "cut", [this, s] { copyToClipboard(hwnd, s, true); }, !pc, false, L"Ctrl+X" });
        m.push_back({ L"Copy", "copy", [this, s] { copyToClipboard(hwnd, s, false); }, true, false, L"Ctrl+C" });
        m.push_back({ L"Rename", "rename", [this, x = s.empty() ? std::wstring() : s[0]] { beginRename(x); }, one && !pc && !t.searching, false, L"F2" });
        m.push_back({ L"Move to Recycle Bin", "trash", [this] { remove(false); }, !pc, false, L"Del" });
        m.push_back(MenuItem::separator());
        if (dir) {
            bool fav = false;
            for (auto& f : Settings::get()["favorites"].items()) fav |= same(widen(f.string()), s[0]);
            m.push_back({ fav ? L"Remove from favorites" : L"Add to favorites", "star", [this, x = s[0], fav] { favorite(x, !fav); } });
        }
        m.push_back({ L"More Windows options", "more", [this, p, s] { shellMenu(p, s); } });
        showMenu(std::move(m), p, false, hwnd, ring);
    }
    void favorite(const std::wstring& path, bool on) {
        Json a = Json::array();
        for (auto& f : Settings::get()["favorites"].items()) if (!same(widen(f.string()), path)) a.push(f);
        if (on) a.push(narrow(path));
        Settings::get().load(); // the shell may have saved other settings since this window opened
        Settings::get().set("favorites", std::move(a));
        loadPlaces();
        invalidate();
    }
    void keep(const char* key, Json v) { Settings::get().load(); Settings::get().set(key, std::move(v)); }
    void folderMenu(POINT p) {
        bool can = !folder().empty();
        auto& t = tab();
        auto sortItem = [&](const wchar_t* n, Sort s) { return MenuItem{ n, "", [this, s] { sortBy(s); }, true, t.sort == s }; };
        showMenu({ { L"New folder", "folder", [this] { run({ Operation::Type::NewFolder, { folder() }, L"New folder" }); }, can, false, L"Ctrl+Shift+N" }, { L"Paste", "paste", [this] { paste(); }, can && canPaste(), false, L"Ctrl+V" },
                   MenuItem::separator(), sortItem(L"Sort by name", Sort::Name), sortItem(L"Sort by date", Sort::Modified), sortItem(L"Sort by type", Sort::Type), sortItem(L"Sort by size", Sort::Size), MenuItem::separator(),
                   { L"Show hidden files", "", [this] { hidden = !hidden; keep("filesHidden", hidden); refresh(); }, true, hidden }, { L"Refresh", "restart", [this] { refresh(); }, true, false, L"F5" },
                   { L"Open in Terminal", "window", [this] { ShellExecuteW(hwnd, L"open", L"wt.exe", (L"-d \"" + folder() + L".\"").c_str(), nullptr, SW_SHOWNORMAL); }, can } }, p, false, hwnd, ring);
    }

    // ---- Selection ---------------------------------------------------------------------

    void select(int i, bool ctrl, bool shift) {
        auto& t = tab();
        if (i < 0 || i >= static_cast<int>(t.entries.size())) return;
        if (shift && t.anchor >= 0) {
            if (!ctrl) t.selected.clear();
            for (int k = std::min(i, t.anchor); k <= std::max(i, t.anchor) && k < static_cast<int>(t.entries.size()); ++k) t.selected.insert(t.entries[k].path);
        } else if (ctrl) { auto& p = t.entries[i].path; if (!t.selected.erase(p)) t.selected.insert(p); t.anchor = i; }
        else { t.selected = { t.entries[i].path }; t.anchor = i; }
        t.cursor = i;
        reveal(i);
        updatePreview();
        invalidate();
    }
    int columns() const { return std::max(1, static_cast<int>(listRect.w() / kCellW)); }
    float extent() { auto& t = tab(); return grid ? std::ceil(t.entries.size() / static_cast<float>(columns())) * kCellH : t.entries.size() * kRow; }
    void reveal(int i) {
        auto& t = tab();
        if (i < 0 || listRect.h() <= 0) return;
        float y = grid ? (i / columns()) * kCellH : i * kRow, h = grid ? kCellH : kRow;
        t.scroll = std::clamp(t.scroll, y + h - listRect.h(), y);
    }

    // ---- Preview and icons -------------------------------------------------------------

    void updatePreview() {
        auto s = selection();
        std::wstring path = (preview || peek) && s.size() == 1 ? s[0] : L"";
        if (path == previewPath) return;
        previewPath = path;
        previewText.clear();
        previewImage = nullptr;
        if (path.empty()) return;
        background([path, size = px(520)] {
            std::wstring text;
            Pixels image;
            Entry e;
            if (!statEntry(path, e)) return;
            static const std::set<std::wstring> plain = { L".txt", L".md", L".log", L".ini", L".json", L".xml", L".yml", L".yaml", L".csv", L".c", L".cpp", L".h", L".hpp", L".cs", L".java", L".js", L".ts", L".py", L".rs", L".go", L".html", L".css", L".ps1", L".bat", L".sh", L".sql", L".toml" };
            bool online = !(e.attributes & (FILE_ATTRIBUTE_OFFLINE | 0x00400000 /* recall on data access */));
            if (online && !e.folder() && plain.count(e.extension())) {
                Handle h(CreateFileW(longPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
                std::string b(6000, 0);
                DWORD n = 0;
                if (h.get() != INVALID_HANDLE_VALUE && ReadFile(h.get(), b.data(), 6000, &n, nullptr)) {
                    b.resize(n);
                    if (b.size() > 1 && static_cast<unsigned char>(b[0]) == 0xFF && static_cast<unsigned char>(b[1]) == 0xFE) text.assign(reinterpret_cast<const wchar_t*>(b.data() + 2), (b.size() - 2) / 2);
                    else text = widen(b.rfind("\xEF\xBB\xBF", 0) == 0 ? std::string_view(b).substr(3) : std::string_view(b));
                    for (auto& c : text) if (c == L'\t') c = L' ';
                }
            }
            if (text.empty()) {
                com_ptr<IShellItem> i;
                if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItem), i.put_void()))) image = shellImage(i.get(), size, static_cast<SIIGBF>(SIIGBF_RESIZETOFIT | (online ? 0 : SIIGBF_ICONONLY)));
            }
            post([path, text, image] { if (g_window && g_window->previewPath == path) { g_window->previewText = text; g_window->previewImage = image; g_window->invalidate(); } });
        }, true);
    }

    Pixels icon(const Entry& e, int size) {
        static const std::set<std::wstring> own = { L".exe", L".lnk", L".ico", L".url", L".cur", L".msc" };
        static const std::set<std::wstring> visual = { L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".webp", L".heic", L".mp4", L".mkv", L".mov", L".avi", L".webm", L".pdf", L".tif", L".tiff", L".svg" };
        auto ext = e.extension();
        bool thumb = size > 40 && visual.count(ext), unique = thumb || own.count(ext) || tab().path == kThisPc;
        std::wstring key = std::to_wstring(size) + (e.folder() && !unique ? L"/" : unique ? L"?" + e.path : ext);
        auto it = icons.find(key);
        if (it != icons.end()) return it->second;
        if (icons.size() > 600) { icons.clear(); asked.clear(); } // keeps memory bounded in huge folders
        if (!asked.insert(key).second) return nullptr;
        bool offline = (e.attributes & (FILE_ATTRIBUTE_OFFLINE | 0x00400000)) != 0;
        background([path = e.path, key, size, thumb, offline] {
            com_ptr<IShellItem> i;
            Pixels p;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItem), i.put_void()))) p = shellImage(i.get(), size, static_cast<SIIGBF>(thumb && !offline ? SIIGBF_RESIZETOFIT : SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK));
            post([key, p] { if (g_window && p) { g_window->icons[key] = p; g_window->invalidate(); } });
        }, true);
        return nullptr;
    }

    // ---- Painting ----------------------------------------------------------------------

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF all = client();
        RectF side = all.takeLeft(kSide);
        ui.fill(all, alpha(t.surface, t.highContrast || t.reducedTransparency ? 1 : .88f));
        ui.fill(RectF::xywh(all.l, all.t, 1, all.h()), t.stroke);
        paintSide(ui, side);
        paintTabs(ui, all.takeTop(kTabs));
        paintTools(ui, all.takeTop(kTool));
        if (tab().searching) paintFilters(ui, all.takeTop(42));
        paintStatus(ui, all.takeBottom(kStatus));
        if (preview && all.w() > 620) { RectF p = all.takeRight(kPreview); paintPreview(ui, p, false); }
        paintList(ui, all.inset(8, 0));
        if (peek) {
            RectF w = client().inset(client().w() * .14f, client().h() * .1f);
            ui.fill(client(), rgb(0x000000, .35f));
            ui.fillRound(w, 16, t.surface);
            ui.strokeRound(w, 16, t.stroke);
            paintPreview(ui, w.inset(12), true);
            ui.button("closepeek", RectF::xywh(w.r - 42, w.t + 10, 32, 32), "close", L"", [this] { peek = false; invalidate(); }, { .iconSize = 16 }).name = L"Close preview";
        }
    }

    void paintSide(Ui& ui, RectF r) {
        auto& t = theme();
        r = r.inset(10, 12);
        ui.icon("logo", RectF::xywh(r.l + 8, r.t + 2, 20, 20), t.accent);
        ui.text(L"Files", RectF::xywh(r.l + 36, r.t, 120, 24), t.text, { 15, 700 });
        r.takeTop(36);
        auto row = [&](const Place& p, float h) {
            RectF b = r.takeTop(h, 2);
            bool on = !tab().searching && same(tab().path, p.path), target = same(dropTarget, p.path);
            std::string id = "place:" + narrow(p.path);
            if (on || target) ui.fillRound(b, 8, target ? alpha(t.accent, .5f) : t.fillPress);
            auto& c = ui.button(id, RectF{ b.l, b.t, b.r, b.t + 30 }, p.icon, p.name, [this, path = p.path] { navigate(path); }, { .radius = 8, .align = Align::Start, .iconSize = 17, .text = 12.5f });
            c.selected = on;
            c.context = [this, p](POINT at) { showMenu({ { L"Open in new tab", "plus", [this, p] { newTab(p.path); } }, { L"Remove from favorites", "minus", [this, p] { favorite(p.path, false); }, p.custom } }, at, false, hwnd); };
            return b;
        };
        auto head = [&](const wchar_t* s) { ui.text(s, r.takeTop(24), t.dim, { 11, 600 }); };
        head(L"Favorites");
        for (auto& p : places) { if (r.h() < 90) break; row(p, 30); }
        r.takeTop(8);
        head(L"Locations");
        row({ L"This PC", kThisPc, "window" }, 30);
        for (auto& d : drives) {
            if (r.h() < 44) break;
            RectF b = row(d, 40);
            uint64_t total = totalSpace.count(d.path) ? totalSpace[d.path] : 0;
            if (total) ui.progress(RectF::xywh(b.l + 36, b.t + 30, b.w() - 48, 4), 1 - static_cast<float>(freeSpace[d.path]) / total, t.accent);
        }
    }

    void paintTabs(Ui& ui, RectF r) {
        auto& t = theme();
        RectF caps = r.takeRight(138);
        auto cap = [&](const char* id, const char* icon, const wchar_t* name, UINT cmd) {
            RectF b = caps.takeLeft(46);
            b.b = b.t + 34;
            bool close = cmd == SC_CLOSE, hotNow = ui.hot(id);
            if (hotNow) ui.fill(b, close ? rgb(0xC42B1C) : t.fillHover);
            ui.icon(icon, RectF::xywh(b.cx() - 7.5f, b.cy() - 7.5f, 15, 15), close && hotNow ? rgb(0xFFFFFF) : t.text, 1.5f);
            Control c;
            c.id = id; c.r = b; c.name = name; c.click = [this, cmd] { PostMessageW(hwnd, WM_SYSCOMMAND, cmd, 0); };
            ui.add(std::move(c));
        };
        cap("minimize", "minimize", L"Minimize", SC_MINIMIZE);
        cap("maximize", IsZoomed(hwnd) ? "restore" : "maximize", IsZoomed(hwnd) ? L"Restore" : L"Maximize", IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE);
        cap("closewindow", "close", L"Close", SC_CLOSE);
        r = { r.l + 10, r.t + 8, r.r - 10, r.b - 2 };
        float w = std::min(190.f, (r.w() - 40) / tabs.size());
        for (size_t i = 0; i < tabs.size(); ++i) {
            RectF b = r.takeLeft(w - 4, 4);
            bool on = i == current;
            if (on) ui.fillRound(b, 9, t.fillPress);
            auto title = tabs[i]->searching ? L"Search: " + (tabs[i]->query.text.empty() ? titleOf(tabs[i]->path) : tabs[i]->query.text) : titleOf(tabs[i]->path);
            auto n = std::to_string(i);
            auto& c = ui.button("tab" + n, b, "", L"", [this, i] { selectTab(i); }, { .radius = 9 });
            c.role = Role::Tab; c.name = title; c.selected = on;
            RectF in = b.inset(11, 0);
            if (w > 70) ui.button("closetab" + n, in.takeRight(20), "close", L"", [this, i] { closeTab(i); }, { .radius = 6, .iconSize = 11 }).name = L"Close tab " + title;
            ui.text(title, in, on ? t.text : t.dim, { 12.5f, on ? 600 : 450 });
        }
        auto& c = ui.button("newtab", r.takeLeft(30), "plus", L"", [this] { newTab(tab().path); }, { .iconSize = 15 });
        c.name = c.tip = L"New tab";
    }

    void paintTools(Ui& ui, RectF r) {
        auto& t = theme();
        auto& tb = tab();
        r = r.inset(10, 7);
        auto tool = [&](const char* id, const char* icon, const wchar_t* name, bool enabled, std::function<void()> f) {
            RectF b = r.takeLeft(34, 2);
            if (!enabled) { ui.icon(icon, RectF::xywh(b.cx() - 9, b.cy() - 9, 18, 18), alpha(t.dim, .45f)); return; }
            auto& c = ui.button(id, b, icon, L"", std::move(f));
            c.name = c.tip = name;
        };
        tool("back", "back", L"Back", !tb.back.empty() || tb.searching, [this] { goBack(); });
        tool("forward", "forward", L"Forward", !tb.forward.empty(), [this] { goForward(); });
        tool("up", "up", L"Up one folder", tb.path != kThisPc && !tb.searching, [this] { goUp(); });
        auto right = [&](const char* id, const char* icon, const wchar_t* name, bool on, std::function<void()> f) {
            RectF b = r.takeRight(34, 2);
            if (on) ui.fillRound(b, 9, t.fillPress);
            auto& c = ui.button(id, b, icon, L"", std::move(f));
            c.name = c.tip = name;
            c.on = on;
        };
        right("more", "more", L"More", false, [this] { RECT b = toScreen(find("more")->r); folderMenu({ b.left, b.bottom + px(4) }); });
        right("previewtoggle", "preview", L"Preview pane", preview, [this] { preview = !preview; keep("filesPreview", preview); updatePreview(); invalidate(); });
        right("view", grid ? "list" : "grid", grid ? L"Show as list" : L"Show as grid", false, [this] { grid = !grid; keep("filesView", grid ? "grid" : "list"); tab().scroll = 0; invalidate(); });
        float w = std::clamp(r.w() * .36f, 150.f, 320.f);
        RectF s = r.takeRight(w, 10);
        bool inSearch = tb.searching;
        if (inSearch || focus == "search") {
            ui.edit("search", s, L"Search", tb.query, tb.filter.everywhere ? L"Search this PC" : L"Search " + titleOf(tb.path), [this] { queryChanged(); }, "search");
        } else {
            auto& b = ui.button("startsearch", s, "search", L"Search", [this] { beginSearch(); }, { .radius = 10, .filled = true, .align = Align::Start, .iconSize = 16 });
            b.tip = L"Ctrl+F";
        }
        // Location: breadcrumbs, or an address field on Ctrl+L
        if (editingPath) { ui.edit("address", r, L"Location", address, L"Folder path", {}); return; }
        ui.fillRound(r, 10, t.fill);
        Control bar;
        bar.id = "crumbbar"; bar.r = r; bar.focusable = false; bar.name = L"Edit location"; bar.click = [this] { editPath(); };
        ui.add(std::move(bar));
        std::vector<std::pair<std::wstring, std::wstring>> crumbs;
        if (tb.path != kThisPc) for (std::wstring p = tb.path; !p.empty(); p = parentOf(p)) {
            std::wstring n = leafOf(p);
            for (auto& d : drives) if (same(d.path, p)) n = d.name;
            crumbs.insert(crumbs.begin(), { n, p });
        }
        crumbs.insert(crumbs.begin(), { L"This PC", kThisPc });
        RectF in = r.inset(6, 4);
        float used = 0;
        size_t first = crumbs.size();
        while (first > 0) { float cw = std::min(Gfx::get().measure(crumbs[first - 1].first, { 12.5f, 500 }) + 18, 190.f) + 14; if (used + cw > in.w() && first < crumbs.size()) break; used += cw; --first; }
        for (size_t i = first; i < crumbs.size(); ++i) {
            bool lastOne = i + 1 == crumbs.size();
            RectF b = in.takeLeft(std::min({ Gfx::get().measure(crumbs[i].first, { 12.5f, 500 }) + 18, 190.f, in.w() }));
            auto id = "crumb" + std::to_string(i);
            auto& c = ui.button(id, b, "", L"", [this, p = crumbs[i].second] { navigate(p); }, { .radius = 7 });
            c.name = crumbs[i].first;
            ui.text(crumbs[i].first, b.inset(8, 0), lastOne ? t.text : t.dim, { 12.5f, lastOne ? 600 : 500 });
            if (!lastOne) ui.icon("forward", RectF::xywh(in.l + 1, in.cy() - 6, 12, 12), t.dim, 2);
            in.l += 14;
        }
    }
    void editPath() { editingPath = true; address.set(tab().path == kThisPc ? L"" : tab().path); address.selectAll(); Window::setFocus("address", false); }

    void paintFilters(Ui& ui, RectF r) {
        auto& q = tab().filter;
        r = r.inset(12, 5);
        auto chip = [&](const std::string& id, const std::wstring& s, bool on, std::function<void()> f) {
            float w = Gfx::get().measure(s, { 12, 500 }) + 24;
            if (r.w() < w) return;
            auto& c = ui.button(id, r.takeLeft(w, 6), "", s, std::move(f), { .radius = 15, .filled = !on, .primary = on, .text = 12 });
            c.value = on ? L"Selected" : L"";
        };
        if (tab().path != kThisPc) {
            auto here = titleOf(tab().path);
            if (here.size() > 24) here = here.substr(0, 23) + L"…";
            chip("scope:here", here, !q.everywhere, [this] { tab().filter.everywhere = false; runSearch(); });
        }
        chip("scope:all", L"Indexed locations", q.everywhere, [this] { tab().filter.everywhere = true; runSearch(); });
        ui.divider(RectF::xywh(r.l + 2, r.t + 6, 1, r.h() - 12));
        r.l += 11;
        static const std::pair<Kind, const wchar_t*> kinds[] = { { Kind::Any, L"Any type" }, { Kind::Folders, L"Folders" }, { Kind::Documents, L"Documents" }, { Kind::Pictures, L"Pictures" }, { Kind::Music, L"Music" }, { Kind::Videos, L"Videos" }, { Kind::Archives, L"Archives" }, { Kind::Code, L"Code" } };
        static const std::pair<When, const wchar_t*> dates[] = { { When::Any, L"Any date" }, { When::Today, L"Today" }, { When::Week, L"Past week" }, { When::Month, L"Past month" }, { When::Year, L"Past year" } };
        std::wstring kn, dn;
        for (auto& [k, n] : kinds) if (k == q.kind) kn = n;
        for (auto& [d, n] : dates) if (d == q.when) dn = n;
        chip("filter:kind", kn, q.kind != Kind::Any, [this] {
            std::vector<MenuItem> m;
            for (auto& [k, n] : kinds) m.push_back({ n, "", [this, k = k] { tab().filter.kind = k; runSearch(); }, true, tab().filter.kind == k });
            RECT b = toScreen(find("filter:kind")->r);
            showMenu(std::move(m), { b.left, b.bottom + px(4) }, false, hwnd, ring);
        });
        chip("filter:date", dn, q.when != When::Any, [this] {
            std::vector<MenuItem> m;
            for (auto& [d, n] : dates) m.push_back({ n, "", [this, d = d] { tab().filter.when = d; runSearch(); }, true, tab().filter.when == d });
            RECT b = toScreen(find("filter:date")->r);
            showMenu(std::move(m), { b.left, b.bottom + px(4) }, false, hwnd, ring);
        });
        if (!tab().status.finished) ui.button("stopsearch", r.takeRight(64), "", L"Stop", [this] { *tab().cancel = true; tab().status.finished = true; tab().status.source = L"Stopped"; invalidate(); }, { .radius = 15, .filled = true, .text = 12 });
    }

    void paintStatus(Ui& ui, RectF r) {
        auto& t = theme();
        auto& tb = tab();
        ui.fill(RectF::xywh(r.l, r.t, r.w(), 1), t.stroke);
        r = r.inset(14, 0);
        if (!jobs.empty()) {
            auto& [id, p] = jobs.front();
            ui.button("canceljob", r.takeRight(64).inset(0, 4), "", L"Cancel", [this, id = id] { if (jobCancel.count(id)) *jobCancel[id] = true; }, { .radius = 7, .filled = true, .text = 11.5f });
            RectF bar = r.takeRight(180, 10);
            r.r -= 10;
            ui.progress(RectF::xywh(bar.l, bar.cy() - 3, 170, 6), p.fraction, t.accent);
            ui.label(p.title + (p.item.empty() ? L"" : L" “" + p.item + L"”") + (jobs.size() > 1 ? format(L" and %zu more", jobs.size() - 1) : L""), r, { 12 });
            return;
        }
        std::wstring s;
        if (!message.empty()) { ui.label(message, r, { 12, 550 }); return; }
        uint64_t bytes = 0;
        size_t files = 0;
        for (auto& e : tb.entries) if (tb.selected.count(e.path) && !e.folder()) { bytes += e.size; ++files; }
        if (!tb.selected.empty()) s = format(L"%zu of %zu selected", tb.selected.size(), tb.entries.size()) + (files ? L", " + sizeText(bytes) : L"");
        else s = format(tb.entries.size() == 1 ? L"%zu item" : L"%zu items", tb.entries.size());
        if (tb.searching) {
            if (!tb.status.source.empty()) s += L"   ·   " + tb.status.source + (tb.status.finished ? L"" : L"…");
            if (tb.status.visited) s += format(L"   ·   %llu checked", tb.status.visited);
            if (!tb.status.at.empty()) s += L"   ·   " + tb.status.at;
        }
        ui.label(s, r, { 12 }, t.dim);
    }

    void paintPreview(Ui& ui, RectF r, bool big) {
        auto& t = theme();
        if (!big) ui.fill(RectF::xywh(r.l, r.t, 1, r.h()), t.stroke);
        r = r.inset(18, 16);
        Entry e;
        bool has = !previewPath.empty();
        if (has) { has = false; for (auto& x : tab().entries) if (x.path == previewPath) { e = x; has = true; } }
        if (!has) { ui.text(tab().selected.size() > 1 ? format(L"%zu items selected", tab().selected.size()) : L"Select an item to preview it", r, t.dim, { 12.5f, 450, Align::Center }); return; }
        RectF info = r.takeBottom(big ? 70.f : 130.f);
        if (!previewText.empty()) {
            ui.fillRound(r, 10, t.fill);
            RectF in = r.inset(12, 10);
            ui.clip(in);
            ui.text(previewText, in, t.text, { .size = big ? 13.f : 11.f, .wrap = true, .vertical = Align::Start });
            ui.unclip();
        } else ui.image(previewImage, r.inset(big ? 10.f : 0.f), 1, 10);
        info.t += 10;
        ui.label(e.name, info.takeTop(big ? 22.f : 38.f, 2), { .size = 14, .weight = 650, .wrap = true });
        std::wstring detail = typeText(e) + (e.folder() ? L"" : L"  ·  " + sizeText(e.size));
        ui.label(detail, info.takeTop(18), { 12 }, t.dim);
        if (e.modified.dwHighDateTime) ui.label(L"Modified " + dateText(e.modified), info.takeTop(18), { 12 }, t.dim);
    }

    void paintList(Ui& ui, RectF r) {
        auto& t = theme();
        auto& tb = tab();
        bool pc = tb.path == kThisPc && !tb.searching;
        struct Col { Sort s; const wchar_t* name; float w; };
        float wide = r.w() - 24;
        float wDate = wide > 420 ? 148.f : 0, wType = wide > 600 && !tb.searching ? 150.f : 0, wSize = wide > 340 ? 84.f : 0, wWhere = tb.searching && wide > 560 ? std::min(260.f, wide * .32f) : 0;
        if (!grid && !pc) {
            RectF h = r.takeTop(kHead).inset(10, 0);
            auto col = [&](RectF b, const wchar_t* name, Sort s, bool sortable, Align a = Align::Start) {
                bool on = tb.sort == s && sortable && !tb.searching;
                ui.text(std::wstring(name) + (on ? tb.descending ? L"  ↓" : L"  ↑" : L""), b, on ? t.text : t.dim, { 11.5f, on ? 600 : 500, a });
                if (!sortable) return;
                Control c;
                c.id = "sort" + std::to_string(static_cast<int>(s)); c.r = b; c.name = std::wstring(L"Sort by ") + name; c.click = [this, s] { sortBy(s); };
                if (ui.focused(c.id)) ui.focusRing(b.inset(0, 4), 5);
                ui.add(std::move(c));
            };
            if (wSize) col(h.takeRight(wSize), L"Size", Sort::Size, true, Align::End);
            if (wType) col(h.takeRight(wType, 12), L"Type", Sort::Type, true);
            if (wDate) col(h.takeRight(wDate, 12), L"Modified", Sort::Modified, true);
            if (wWhere) col(h.takeRight(wWhere, 12), L"Folder", Sort::Name, false);
            col(h, L"Name", Sort::Name, true);
            ui.divider(RectF::xywh(r.l, r.t - 1, r.w(), 1));
        } else r.takeTop(6);
        listRect = r;
        if (same(dropTarget, tb.path) && !dropTarget.empty()) ui.strokeRound(r.inset(2), 10, t.accent, 2);
        if (tb.entries.empty()) {
            std::wstring s = !tb.error.empty() ? tb.error : tb.loading ? L"" : tb.searching ? (tb.status.source.empty() ? L"Type a name or a word inside a document" : tb.status.finished ? L"Nothing was found" : L"Searching…") : L"This folder is empty";
            ui.label(s, r, { 13.5f, 500, Align::Center }, t.dim);
            return;
        }
        float total = extent();
        tb.scroll = std::clamp(tb.scroll, 0.f, std::max(0.f, total - r.h()));
        ui.clip(r);
        int cols = columns();
        float unit = grid ? kCellH : kRow;
        int from = static_cast<int>(tb.scroll / unit) * (grid ? cols : 1), to = std::min(static_cast<int>(tb.entries.size()), (static_cast<int>((tb.scroll + r.h()) / unit) + 1) * (grid ? cols : 1));
        float cw = r.w() / cols;
        for (int i = from; i < to; ++i) {
            auto& e = tb.entries[i];
            RectF b = grid ? RectF::xywh(r.l + (i % cols) * cw, r.t + (i / cols) * kCellH - tb.scroll, cw, kCellH).inset(4) : RectF::xywh(r.l, r.t + i * kRow - tb.scroll, r.w() - 6, kRow).inset(0, 1);
            bool sel = tb.selected.count(e.path) != 0, target = same(dropTarget, e.path);
            std::string id = "item:" + narrow(e.path);
            if (target) ui.fillRound(b, 8, alpha(t.accent, .55f));
            else if (sel) ui.fillRound(b, 8, alpha(t.accent, t.highContrast ? 1 : .30f));
            else if (ui.hot(id)) ui.fillRound(b, 8, t.fill);
            if (ring && tb.cursor == i && focus.rfind("item:", 0) == 0) ui.strokeRound(b, 8, t.focus, 1.5f);
            Color fg = sel && t.highContrast ? t.onAccent : e.attributes & FILE_ATTRIBUTE_HIDDEN ? t.dim : t.text, dim = sel && t.highContrast ? fg : t.dim;
            bool editingName = renaming == e.path;
            if (grid) {
                RectF im = { b.l + 10, b.t + 8, b.r - 10, b.t + 84 };
                if (auto p = icon(e, px(76))) ui.image(p, im, 1, 5); else ui.icon(e.folder() ? "folder" : "file", im.inset(0, 12), t.dim, 1.2f);
                RectF n = { b.l + 4, b.t + 88, b.r - 4, b.b - 4 };
                if (editingName) ui.edit("rename", { n.l, n.t, n.r, n.t + 30 }, L"New name", rename, L"", {});
                else ui.text(e.name, n, fg, { .size = 12, .align = Align::Center, .wrap = true, .vertical = Align::Start });
            } else {
                RectF in = b.inset(10, 0);
                if (!pc) {
                    if (wSize) ui.text(e.folder() ? L"" : sizeText(e.size), in.takeRight(wSize), dim, { .size = 12, .align = Align::End, .numeric = true });
                    if (wType) ui.text(typeText(e), in.takeRight(wType, 12), dim, { 12 });
                    if (wDate) ui.text(dateText(e.modified), in.takeRight(wDate, 12), dim, { .size = 12, .numeric = true });
                    if (wWhere) ui.text(parentOf(e.path), in.takeRight(wWhere, 12), dim, { 12 });
                } else if (totalSpace.count(e.path) && totalSpace[e.path]) ui.text(sizeText(freeSpace[e.path]) + L" free of " + sizeText(totalSpace[e.path]), in.takeRight(240), dim, { .size = 12, .align = Align::End });
                RectF ic = in.takeLeft(20, 10);
                ic = RectF::xywh(ic.l, b.cy() - 10, 20, 20);
                if (auto p = icon(e, px(20))) ui.image(p, ic); else ui.icon(e.folder() ? "folder" : "file", ic, t.dim);
                if (editingName) ui.edit("rename", RectF{ in.l - 8, b.t, std::min(in.r, in.l + 340), b.b }, L"New name", rename, L"", {});
                else ui.text(e.name, in, fg, { 13, 450 });
            }
            if (editingName) continue;
            Control c;
            c.id = id; c.r = { b.l, std::max(b.t, r.t), b.r, std::min(b.b, r.b) }; c.role = Role::ListItem; c.name = e.name; c.selected = sel;
            c.value = typeText(e) + (e.folder() ? L"" : L", " + sizeText(e.size)) + (sel ? L", selected" : L"");
            c.doubleClick = [this, e] { openEntry(e); };
            c.click = [this, i, was = sel] { bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0; if (!renaming.empty()) commitRename(); select(i, ctrl, shift); (void)was; };
            c.context = [this, i, path = e.path](POINT p) { if (!tab().selected.count(path)) select(i, false, false); itemMenu(p); };
            c.drag = [this, i, path = e.path](float, float, int phase) { if (phase == 0) { if (!tab().selected.count(path)) select(i, false, false); post([this] { dragOut(); }); } };
            ui.add(std::move(c));
        }
        ui.unclip();
        if (total > r.h()) {
            float h = std::max(32.f, r.h() * r.h() / total), y = r.t + (r.h() - h) * tb.scroll / (total - r.h());
            bool on = ui.hot("scrollbar") || ui.pressed("scrollbar");
            ui.fillRound(RectF::xywh(r.r - (on ? 8.f : 5.f), y, on ? 7.f : 4.f, h), 3.5f, on ? t.dim : t.fillPress);
            Control c;
            c.id = "scrollbar"; c.r = { r.r - 12, r.t, r.r + 4, r.b }; c.focusable = false; c.name = L"Scroll";
            c.drag = [this, total, h](float, float y2, int phase) { if (phase == 1) { tab().scroll = (y2 - listRect.t - h / 2) / std::max(1.f, listRect.h() - h) * (total - listRect.h()); invalidate(); } };
            ui.add(std::move(c));
        }
    }

    // ---- Input -------------------------------------------------------------------------

    void onWheel(float n, float, float) override { tab().scroll -= n * (grid ? kCellH * .8f : kRow * 3); invalidate(); }
    void onBackground(float x, float y, bool right) override {
        if (!renaming.empty()) commitRename();
        if (editingPath) { editingPath = false; focus.clear(); }
        if (peek) { peek = false; invalidate(); return; }
        if (!listRect.contains(x, y)) { invalidate(); return; }
        tab().selected.clear();
        tab().cursor = -1;
        updatePreview();
        invalidate();
        if (right) folderMenu(toScreen(x, y));
    }

    bool onKey(int vk, bool ctrl, bool shift, bool alt) override {
        auto& t = tab();
        int n = static_cast<int>(t.entries.size());
        if (peek && (vk == VK_ESCAPE || vk == VK_SPACE)) { peek = false; invalidate(); return true; }
        if (focus == "rename" && !renaming.empty()) {
            if (vk == VK_RETURN) { commitRename(); return true; }
            if (vk == VK_ESCAPE) { renaming.clear(); editing = nullptr; focus.clear(); invalidate(); return true; }
            return false;
        }
        if (focus == "address" && editingPath) {
            if (vk == VK_ESCAPE) { editingPath = false; editing = nullptr; focus.clear(); invalidate(); return true; }
            if (vk == VK_RETURN) {
                std::wstring p = address.text;
                p.erase(std::remove(p.begin(), p.end(), L'"'), p.end());
                wchar_t b[2048] = {};
                if (ExpandEnvironmentStringsW(p.c_str(), b, 2048)) p = b;
                while (p.size() > 3 && p.back() == L'\\') p.pop_back();
                if (p.empty()) { navigate(kThisPc); return true; }
                DWORD a = GetFileAttributesW(longPath(p).c_str());
                if (a == INVALID_FILE_ATTRIBUTES) say(L"Vitrine can’t find “" + p + L"”.");
                else if (a & FILE_ATTRIBUTE_DIRECTORY) navigate(p);
                else { navigate(parentOf(p)); refresh({ p }); }
                return true;
            }
            return false;
        }
        if (ctrl && !alt) switch (vk) {
        case 'T': newTab(t.path); return true;
        case 'W': closeTab(current); return true;
        case VK_TAB: selectTab((current + (shift ? tabs.size() - 1 : 1)) % tabs.size()); return true;
        case 'F': case 'E': beginSearch(); return true;
        case 'L': editPath(); return true;
        case 'N': if (shift && !folder().empty()) run({ Operation::Type::NewFolder, { folder() }, L"New folder" }); return true;
        }
        if (alt) switch (vk) {
        case VK_LEFT: goBack(); return true;
        case VK_RIGHT: goForward(); return true;
        case VK_UP: goUp(); return true;
        case 'D': editPath(); return true;
        case VK_RETURN: if (auto s = selection(); s.size() == 1) { SHObjectProperties(hwnd, SHOP_FILEPATH, s[0].c_str(), nullptr); return true; } return false;
        default: return false;
        }
        if (vk == VK_F5) { refresh(); return true; }
        if (focus == "search" && t.searching) {
            if (vk == VK_ESCAPE) { endSearch(); return true; }
            if ((vk == VK_DOWN || vk == VK_RETURN) && n) { focusList(0); return true; }
            return false;
        }
        bool inList = focus.empty() || focus.rfind("item:", 0) == 0 || focus == "scrollbar";
        if (!inList) { if (vk == VK_ESCAPE) { focus.clear(); ring = false; invalidate(); return true; } return false; }
        if (ctrl) switch (vk) {
        case 'A': for (auto& e : t.entries) t.selected.insert(e.path); updatePreview(); invalidate(); return true;
        case 'C': case 'X': if (auto s = selection(); !s.empty()) copyToClipboard(hwnd, s, vk == 'X'); return true;
        case 'V': paste(); return true;
        }
        switch (vk) {
        case VK_BACK: goBack(); return true;
        case VK_ESCAPE: if (t.searching) endSearch(); else { t.selected.clear(); updatePreview(); invalidate(); } return true;
        case VK_F2: if (auto s = selection(); s.size() == 1 && !folder().empty()) beginRename(s[0]); return true;
        case VK_DELETE: remove(shift); return true;
        case VK_RETURN: openSelected(); return true;
        case VK_SPACE: if (t.selected.size() == 1) { peek = true; updatePreview(); invalidate(); } return true;
        case VK_TAB: return false;
        case VK_APPS: if (!t.selected.empty()) { ring = true; auto* c = find(focus); itemMenu(c ? toScreen(c->r.l + 40, c->r.b) : toScreen(listRect.l + 40, listRect.t + 40)); return true; } return false;
        }
        int step = grid ? columns() : 1, page = std::max(1, static_cast<int>(listRect.h() / (grid ? kCellH : kRow))) * step, to = t.cursor;
        switch (vk) {
        case VK_DOWN: to += t.cursor < 0 ? 1 : step; break;
        case VK_UP: to = t.cursor < 0 ? 0 : to - step; break;
        case VK_LEFT: if (!grid) { goUp(); return true; } to -= 1; break;
        case VK_RIGHT: if (!grid) { if (t.cursor >= 0 && t.cursor < n && t.entries[t.cursor].folder()) navigate(t.entries[t.cursor].path); return true; } to += 1; break;
        case VK_HOME: to = 0; break;
        case VK_END: to = n - 1; break;
        case VK_PRIOR: to -= page; break;
        case VK_NEXT: to += page; break;
        default: return false;
        }
        if (n) focusList(std::clamp(to, 0, n - 1), shift);
        return true;
    }
    void focusList(int i, bool shift = false) { editing = nullptr; select(i, false, shift); paintNow(); Window::setFocus("item:" + narrow(tab().entries[i].path)); }

    // Typing jumps to the next item that starts with those letters.
    std::wstring typed;
    ULONGLONG typedAt = 0;
    void typeAhead(wchar_t c) {
        ULONGLONG now = GetTickCount64();
        if (now - typedAt > 900) typed.clear();
        typedAt = now;
        typed += static_cast<wchar_t>(towlower(c));
        auto& e = tab().entries;
        int start = typed.size() == 1 ? tab().cursor + 1 : std::max(0, tab().cursor);
        for (size_t k = 0; k < e.size(); ++k) { size_t i = (static_cast<size_t>(start) + k) % e.size(); if (lower(e[i].name).rfind(typed, 0) == 0) { focusList(static_cast<int>(i)); return; } }
    }

    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        if (context_) { LRESULT r = 0; if ((m == WM_INITMENUPOPUP || m == WM_DRAWITEM || m == WM_MEASUREITEM || m == WM_MENUCHAR) && SUCCEEDED(context_->HandleMenuMsg2(m, w, l, &r))) return r; }
        switch (m) {
        case WM_NCCALCSIZE: {
            if (!w) return {};
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(l);
            UINT dpi = GetDpiForWindow(hwnd);
            int bx = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            p->rgrc[0].left += bx; p->rgrc[0].right -= bx; p->rgrc[0].bottom -= bx;
            if (IsZoomed(hwnd)) p->rgrc[0].top += bx;
            return 0;
        }
        case WM_NCHITTEST: {
            LRESULT base = DefWindowProcW(hwnd, m, w, l);
            if (base != HTCLIENT) return base;
            POINT p{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
            ScreenToClient(hwnd, &p);
            float x = p.x / scale, y = p.y / scale;
            if (!IsZoomed(hwnd) && y < 5) return HTTOP;
            auto* c = at(x, y);
            if (c && c->id == "maximize") return HTMAXBUTTON; // shows the Windows 11 snap layouts
            return y < kTabs && !c && x > kSide ? HTCAPTION : y < 40 && !c ? HTCAPTION : HTCLIENT;
        }
        case WM_NCMOUSEMOVE: if (w == HTMAXBUTTON) { if (hover != "maximize") { hover = "maximize"; invalidate(); } } else if (hover == "maximize") { hover.clear(); invalidate(); } return {};
        case WM_NCMOUSELEAVE: if (hover == "maximize") { hover.clear(); invalidate(); } return {};
        case WM_NCLBUTTONDOWN: if (w == HTMAXBUTTON) return 0; return {};
        case WM_NCLBUTTONUP: if (w == HTMAXBUTTON) { PostMessageW(hwnd, WM_SYSCOMMAND, IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0); return 0; } return {};
        case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { px(620), px(400) }; return 0;
        case WM_CHAR: if (!editing && w > 32 && w != 127 && !peek) { typeAhead(static_cast<wchar_t>(w)); return 0; } return {};
        case WM_XBUTTONUP: if (GET_XBUTTON_WPARAM(w) == XBUTTON1) goBack(); else goForward(); return TRUE;
        case WM_MBUTTONUP: { auto* c = at(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale); if (c && c->id.rfind("tab", 0) == 0) closeTab(std::stoul(c->id.substr(3))); else if (c && c->id.rfind("item:", 0) == 0) { Entry e; if (statEntry(widen(c->id.substr(5)), e) && e.folder()) newTab(e.path); } return 0; }
        case WM_DEVICECHANGE: loadPlaces(); return TRUE;
        case WM_SETTINGCHANGE: if (w == SPI_SETDESKWALLPAPER) Glass::refreshStill(); if (l && !wcscmp(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet")) refreshTheme(); return {};
        case WM_ACTIVATE: return {};
        case WM_COPYDATA: {
            auto* d = reinterpret_cast<COPYDATASTRUCT*>(l);
            if (d->dwData != 2 || d->cbData > 65536 || d->cbData % sizeof(wchar_t)) return FALSE;
            std::wstring a(static_cast<const wchar_t*>(d->lpData), d->cbData / sizeof(wchar_t));
            post([this, a] { arguments(a, true); });
            return TRUE;
        }
        case WM_CLOSE:
            if (!jobs.empty() && MessageBoxW(hwnd, L"Files are still being moved or copied. Stop and close?", L"Vitrine Files", MB_OKCANCEL | MB_ICONWARNING) != IDOK) return 0;
            for (auto& [id, c] : jobCancel) *c = true;
            Settings::get().saveNow();
            PostQuitMessage(0);
            return 0;
        }
        return {};
    }

    void arguments(const std::wstring& line, bool running);

    // ---- Drag and drop -----------------------------------------------------------------

    void dragOut() {
        auto s = selection();
        if (s.empty() || tab().path == kThisPc) return;
        press.clear();
        ReleaseCapture();
        std::vector<PIDLIST_ABSOLUTE> ids;
        for (auto& p : s) { PIDLIST_ABSOLUTE id = nullptr; if (SUCCEEDED(SHParseDisplayName(p.c_str(), nullptr, &id, 0, nullptr))) ids.push_back(id); }
        com_ptr<IShellItemArray> items;
        com_ptr<IDataObject> data;
        if (!ids.empty() && SUCCEEDED(SHCreateShellItemArrayFromIDLists(static_cast<UINT>(ids.size()), const_cast<PCIDLIST_ABSOLUTE*>(ids.data()), items.put())) &&
            SUCCEEDED(items->BindToHandler(nullptr, BHID_DataObject, __uuidof(IDataObject), data.put_void()))) {
            DWORD effect = 0;
            SHDoDragDrop(hwnd, data.get(), nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
        }
        for (auto id : ids) CoTaskMemFree(id);
        refresh();
    }
    std::wstring folderAt(POINTL p) {
        POINT c{ p.x, p.y };
        ScreenToClient(hwnd, &c);
        float x = c.x / scale, y = c.y / scale;
        if (auto* k = at(x, y)) {
            if (k->id.rfind("place:", 0) == 0) { auto path = widen(k->id.substr(6)); return path == kThisPc ? L"" : path; }
            if (k->id.rfind("item:", 0) == 0) { Entry e; auto path = widen(k->id.substr(5)); if (statEntry(path, e) && e.folder() && !tab().selected.count(path)) return path; }
        }
        return listRect.contains(x, y) ? folder() : L"";
    }
    struct DropSink : winrt::implements<DropSink, IDropTarget> {
        std::vector<std::wstring> paths;
        static std::vector<std::wstring> read(IDataObject* d) {
            std::vector<std::wstring> out;
            FORMATETC f{ CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
            STGMEDIUM m{};
            if (FAILED(d->GetData(&f, &m))) return out;
            auto h = static_cast<HDROP>(m.hGlobal);
            for (UINT i = 0, n = DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0); i < n; ++i) { std::wstring s(DragQueryFileW(h, i, nullptr, 0), 0); DragQueryFileW(h, i, s.data(), static_cast<UINT>(s.size() + 1)); out.push_back(s); }
            ReleaseStgMedium(&m);
            return out;
        }
        DWORD effect(DWORD keys, const std::wstring& to, DWORD allowed) const {
            if (to.empty() || paths.empty()) return DROPEFFECT_NONE;
            for (auto& p : paths) if (same(p, to) || same(parentOf(p), to)) return DROPEFFECT_NONE; // already there
            bool sameDrive = CompareStringOrdinal(paths[0].c_str(), 2, to.c_str(), 2, TRUE) == CSTR_EQUAL;
            DWORD want = keys & MK_CONTROL ? DROPEFFECT_COPY : keys & MK_SHIFT ? DROPEFFECT_MOVE : sameDrive ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
            return want & allowed ? want : allowed & DROPEFFECT_COPY;
        }
        HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD k, POINTL p, DWORD* e) noexcept override { paths = read(d); return DragOver(k, p, e); }
        HRESULT STDMETHODCALLTYPE DragOver(DWORD k, POINTL p, DWORD* e) noexcept override {
            if (!g_window) return E_UNEXPECTED;
            auto to = g_window->folderAt(p);
            *e = effect(k, to, *e);
            if (*e == DROPEFFECT_NONE) to.clear();
            if (to != g_window->dropTarget) { g_window->dropTarget = to; g_window->invalidate(); }
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE DragLeave() noexcept override { paths.clear(); if (g_window) { g_window->dropTarget.clear(); g_window->invalidate(); } return S_OK; }
        HRESULT finish(DWORD k, POINTL p, DWORD* e) noexcept {
            if (!g_window) return E_UNEXPECTED;
            auto to = g_window->folderAt(p);
            *e = effect(k, to, *e);
            g_window->dropTarget.clear();
            if (*e != DROPEFFECT_NONE) g_window->run({ *e == DROPEFFECT_MOVE ? Operation::Type::Move : Operation::Type::Copy, paths, to });
            if (*e == DROPEFFECT_MOVE) *e = DROPEFFECT_NONE; // the files are moved here, so the source must not delete them
            g_window->invalidate();
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE Drop(IDataObject*, DWORD k, POINTL p, DWORD* e) noexcept override { return finish(k, p, e); }
    };
    void initDrop() { drop = winrt::make<DropSink>(); RegisterDragDrop(hwnd, drop.get()); }
};

// "[folder or file]" or "--search [words]"
void FilesWindow::arguments(const std::wstring& line, bool running) {
    int n = 0;
    LPWSTR* v = CommandLineToArgvW((L"x " + line).c_str(), &n);
    std::wstring path, query;
    bool find_ = false;
    for (int i = 1; v && i < n; ++i) { std::wstring a = v[i]; if (a == L"--search") find_ = true; else if (find_) query = a; else path = a; }
    if (v) LocalFree(v);
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'"')) path.pop_back();
    std::wstring file;
    DWORD a = path.empty() ? 0 : GetFileAttributesW(longPath(path).c_str());
    if (!path.empty() && a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) { file = path; path = parentOf(path); }
    std::wstring start = !path.empty() ? path : find_ ? std::wstring(kThisPc) : known(FOLDERID_Profile);
    if (!running) open(start, find_ ? &query : nullptr);
    else {
        newTab(start);
        if (find_) { beginSearch(); tab().query.set(query); runSearch(); }
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
    }
    if (!file.empty()) refresh({ file });
}

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    std::wstring args = line;
    Handle mutex(CreateMutexW(nullptr, TRUE, L"Local\\VitrineFiles"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // The window title changes with the folder, so a property marks the window instead.
        HWND other = nullptr;
        for (int i = 0; i < 40 && !other; ++i) {
            EnumWindows([](HWND h, LPARAM p) -> BOOL { if (GetPropW(h, L"VitrineFiles")) { *reinterpret_cast<HWND*>(p) = h; return FALSE; } return TRUE; }, reinterpret_cast<LPARAM>(&other));
            if (!other) Sleep(50);
        }
        DWORD pid = 0;
        DWORD_PTR r = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        COPYDATASTRUCT d{ 2, static_cast<DWORD>(args.size() * sizeof(wchar_t)), args.data() };
        if (other && SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&d), SMTO_ABORTIFHUNG, 5000, &r)) return 0;
    }
    winrt::check_hresult(OleInitialize(nullptr));
    SetCurrentProcessExplicitAppUserModelID(L"Vitrine.Files");
    initUiThread();
    try {
        Settings::get().load();
        theme().refresh();
        Gfx::get().init();
        g_window = std::make_unique<FilesWindow>();
        g_window->arguments(args, false);
        SetPropW(g_window->hwnd, L"VitrineFiles", g_window->hwnd);
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    } catch (const winrt::hresult_error& e) {
        log(L"Files failed: %08X %s", static_cast<unsigned>(e.code()), e.message().c_str());
        MessageBoxW(nullptr, (L"Vitrine Files could not start.\n\n" + std::wstring(e.message())).c_str(), L"Vitrine Files", MB_OK | MB_ICONERROR);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    TerminateProcess(GetCurrentProcess(), 0);
}
