// Text Editor: tabs, undo, find and replace, any size of file, and nothing is lost on closing.
#include "../core/text.h"
#include "../ui/appwindow.h"
#include <imm.h>

namespace vt {

using namespace text;
using winrt::com_ptr;

namespace {

Str u16(std::wstring_view s) { return { reinterpret_cast<const char16_t*>(s.data()), s.size() }; }
std::wstring wide(View s) { return { reinterpret_cast<const wchar_t*>(s.data()), s.size() }; }

UINT ansiPage() { // this process runs in UTF-8, so the PC's own code page is asked for
    DWORD cp = 1252;
    GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&cp), sizeof cp / sizeof(wchar_t));
    return cp && cp != CP_UTF8 ? cp : 1252;
}
bool toAnsi(View s, std::string& out) { // false when a character has no place in that code page
    auto w = wide(s);
    BOOL lost = FALSE;
    int n = w.empty() ? 0 : WideCharToMultiByte(ansiPage(), WC_NO_BEST_FIT_CHARS, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, &lost);
    out.assign(static_cast<size_t>(n), 0);
    if (n) WideCharToMultiByte(ansiPage(), WC_NO_BEST_FIT_CHARS, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, &lost);
    return !lost && (n || w.empty());
}
Str fromAnsi(const std::string& b) {
    int n = b.empty() ? 0 : MultiByteToWideChar(ansiPage(), 0, b.data(), static_cast<int>(b.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), 0);
    if (n) MultiByteToWideChar(ansiPage(), 0, b.data(), static_cast<int>(b.size()), w.data(), n);
    return u16(w);
}

std::wstring leafOf(const std::wstring& p) { return p.substr(p.find_last_of(L'\\') + 1); }
uint64_t stampOf(const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA d{}; return GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) ? static_cast<uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime : 0; }

// Writes next to the file and swaps the two, which keeps the file's permissions and never leaves half a
// file. Where that is not possible, such as for a link, the file itself is written.
DWORD writeBytes(const std::wstring& path, const std::string& data) {
    auto put = [&](const std::wstring& p, DWORD how) -> DWORD {
        Handle h(CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, how, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (h.get() == INVALID_HANDLE_VALUE) { h.release(); return GetLastError(); }
        for (size_t at = 0; at < data.size();) { DWORD n = 0; if (!WriteFile(h.get(), data.data() + at, static_cast<DWORD>(std::min<size_t>(data.size() - at, 64u << 20)), &n, nullptr) || !n) return GetLastError() ? GetLastError() : ERROR_WRITE_FAULT; at += n; }
        return SetEndOfFile(h.get()) && FlushFileBuffers(h.get()) ? 0 : GetLastError();
    };
    DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return put(path, CREATE_NEW);
    if (!(a & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_ENCRYPTED | FILE_ATTRIBUTE_COMPRESSED))) {
        auto temp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        if (!put(temp, CREATE_NEW) && ReplaceFileW(path.c_str(), temp.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr)) return 0;
        DeleteFileW(temp.c_str());
    }
    return put(path, OPEN_EXISTING); // keeps hidden and other attributes; the end is set after writing
}

struct Tab {
    Document doc;
    std::wstring path, backup, lost; // `backup` holds unsaved text between runs, `lost` says what went wrong
    Encoding encoding = Encoding::Utf8;
    Ending ending = Ending::Crlf;
    uint64_t stamp = 0, kept = 0;    // the file's time when it was read, and the revision in the backup
    size_t caret = 0, anchor = 0;
    size_t top = 0;                  // the first row on screen, and how much of it is above the edge
    float over = 0, side = 0, wanted = -1;
    bool readOnly = false;
    std::wstring title() const {
        if (!path.empty()) return leafOf(path);
        auto first = wide(doc.row(0).substr(0, 40));
        while (!first.empty() && iswspace(first.back())) first.pop_back();
        size_t skip = 0;
        while (skip < first.size() && iswspace(first[skip])) ++skip;
        return first.substr(skip).empty() ? L"Untitled" : first.substr(skip, 28);
    }
    bool blank() const { return path.empty() && !doc.size() && !doc.dirty(); }
};

} // namespace

class TextWindow : public AppWindow {
public:
    static constexpr float kTabs = 46, kStatus = 28, kPad = 14;
    std::vector<std::unique_ptr<Tab>> tabs;
    size_t current = 0;
    bool wrap = true, numbers = false, mono = true, blink = true, selecting = false, byWord = false, finding = false, replacing = false, matchCase = false, wholeWord = false, moved = false;
    float size = 14;
    EditState what, with, line;
    bool goingTo = false;
    std::vector<std::pair<size_t, size_t>> hits;
    uint64_t hitsAt = ~0ull;
    std::wstring message;
    Timer messageTimer, blinkTimer, saveTimer, scrollTimer;
    RectF area;                      // where the text is, without line numbers
    com_ptr<IDWriteTextFormat> font;
    float rowH = 20, tabWidth = 32;
    struct Seen { size_t row; float y, h; com_ptr<IDWriteTextLayout> l; };
    std::vector<Seen> seen;          // what is on screen, from the last paint
    std::map<size_t, com_ptr<IDWriteTextLayout>> layouts;
    std::pair<uint64_t, float> layoutsFor{};
    Tab* layoutsOf = nullptr;
    std::pair<size_t, size_t> grip{}; // the word that a double click chose

    Tab& tab() { return *tabs[current]; }
    Document& doc() { return tab().doc; }

    // ---- Opening and saving ------------------------------------------------------------

    void open() {
        auto& k = prefs();
        wrap = k.flag("textWrap", true); numbers = k.flag("textNumbers", false); mono = k.flag("textMono", false);
        size = static_cast<float>(std::clamp(k["textSize"].number(14), 8.0, 48.0));
        openFrame(L"Text Editor", L"Text", 860, 640, 420, 260);
        titleHeight = kTabs;
        DragAcceptFiles(hwnd, TRUE);
        makeFont();
        restore();
        if (tabs.empty()) newTab();
        selectTab(std::min(current, tabs.size() - 1));
    }
    static Settings& prefs() { Settings::get().load(); return Settings::get(); } // the shell may have saved other settings in between
    template <class T> void keep(const char* key, T v) { prefs().set(key, v); Settings::get().saveNow(); }

    void arguments(const std::wstring& l, bool) override { for (auto& a : splitArguments(l)) if (a[0] != L'-') openFile(a); }

    void newTab() { tabs.push_back(std::make_unique<Tab>()); selectTab(tabs.size() - 1); }
    void selectTab(size_t i) {
        current = i;
        if (!finding || focus != "find") focusText();
        hitsAt = ~0ull;
        SetWindowTextW(hwnd, (tab().title() + L" - Text Editor").c_str());
        wake();
        checkDisk();
    }
    void focusText() { editing = nullptr; focus = "text"; ring = false; goingTo = false; wake(); }
    void say(const std::wstring& s) { message = s; messageTimer.start(7000, [this] { message.clear(); invalidate(); }, false); invalidate(); }

    bool read(Tab& t, const std::wstring& path) {
        Handle h(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (h.get() == INVALID_HANDLE_VALUE) { h.release(); say(L"“" + leafOf(path) + L"” could not be opened. " + errorText(HRESULT_FROM_WIN32(GetLastError()))); return false; }
        LARGE_INTEGER n{};
        GetFileSizeEx(h.get(), &n);
        if (n.QuadPart > (1ll << 30)) { say(L"“" + leafOf(path) + L"” is larger than 1 GB, which is too large to edit here."); return false; }
        std::string b(static_cast<size_t>(n.QuadPart), 0);
        size_t at = 0;
        for (DWORD got = 0; at < b.size() && ReadFile(h.get(), b.data() + at, static_cast<DWORD>(std::min<size_t>(b.size() - at, 64u << 20)), &got, nullptr) && got;) at += got;
        if (at < b.size()) { say(L"“" + leafOf(path) + L"” could not be read completely."); return false; }
        Str s;
        bool plain = decode(b, s, t.encoding);
        if (!plain) {
            t.encoding = Encoding::Ansi;
            s = fromAnsi(b);
            std::string again;
            plain = toAnsi(s, again) && again == b;
        }
        t.readOnly = !plain || (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_READONLY); // saving would change bytes that are not text
        t.ending = unifyEndings(s);
        t.doc.load(std::move(s));
        t.path = path;
        t.stamp = stampOf(path);
        t.caret = std::min(t.caret, t.doc.size());
        t.anchor = t.caret;
        t.lost = plain ? L"" : L"This is not a plain text file, so it opens for reading only.";
        layouts.clear();
        return true;
    }
    void openFile(const std::wstring& path) {
        wchar_t full[2048];
        std::wstring p = GetLongPathNameW(path.c_str(), full, 2048) ? full : path;
        for (size_t i = 0; i < tabs.size(); ++i) if (!_wcsicmp(tabs[i]->path.c_str(), p.c_str())) { selectTab(i); return; }
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) { // as Notepad does for a name that is new
            if (!ask(hwnd, L"“" + leafOf(p) + L"” does not exist", L"Do you want to create it? It is written when you save.", L"Create", false)) return;
            if (!tab().blank()) newTab();
            tab().path = p;
            tab().doc.markDirty();
            selectTab(current);
            return;
        }
        auto t = std::make_unique<Tab>();
        if (!read(*t, p)) return;
        if (!t->lost.empty()) say(t->lost);
        if (tab().blank()) tabs[current] = std::move(t); else { tabs.push_back(std::move(t)); current = tabs.size() - 1; }
        layoutsOf = nullptr;
        selectTab(current);
    }
    void openDialog() {
        wchar_t dir[1024] = {};
        if (!tab().path.empty()) wcscpy_s(dir, tab().path.substr(0, tab().path.find_last_of(L'\\')).c_str());
        auto p = pickFile(hwnd, false, { { L"All files", L"*.*" }, { L"Text", L"*.txt;*.md;*.log;*.ini;*.json;*.xml;*.csv" } }, {}, dir);
        if (!p.empty()) openFile(p);
    }
    bool save(bool as = false) {
        auto& t = tab();
        auto path = t.path;
        if (as || path.empty() || t.readOnly) {
            auto name = path.empty() ? t.title() : leafOf(path);
            for (auto& c : name) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L' ';
            if (path.empty() && name.find(L'.') == std::wstring::npos) name += L".txt";
            path = pickFile(hwnd, true, { { L"Text", L"*.txt" }, { L"All files", L"*.*" } }, name, path.empty() ? L"" : path.substr(0, path.find_last_of(L'\\')), path.empty() ? L"txt" : nullptr);
            if (path.empty()) return false;
        } else if (t.stamp && stampOf(path) != t.stamp && stampOf(path) && !ask(hwnd, L"“" + leafOf(path) + L"” has changed on disk", L"Another program saved it after you opened it. Saving now replaces that version.", L"Replace")) return false;
        auto text = applyEndings(t.doc.text(), t.ending);
        std::string bytes;
        if (t.encoding != Encoding::Ansi) bytes = encode(text, t.encoding);
        else if (!toAnsi(text, bytes)) {
            if (!ask(hwnd, L"Save as UTF-8?", L"The text now has characters that this file’s old encoding cannot hold. UTF-8 holds all of them.", L"Save as UTF-8", false)) return false;
            t.encoding = Encoding::Utf8;
            bytes = encode(text, t.encoding);
        }
        if (DWORD e = writeBytes(path, bytes)) { say(L"“" + leafOf(path) + L"” was not saved. " + errorText(HRESULT_FROM_WIN32(e))); return false; }
        t.path = path;
        t.stamp = stampOf(path);
        t.readOnly = false;
        t.doc.markSaved();
        dropBackup(t);
        SetWindowTextW(hwnd, (t.title() + L" - Text Editor").c_str());
        keepSoon();
        invalidate();
        return true;
    }
    void closeTab(size_t i) {
        selectTab(i);
        auto& t = tab();
        if (t.doc.dirty() && (t.doc.size() || !t.path.empty())) {
            TASKDIALOGCONFIG c{ sizeof c };
            TASKDIALOG_BUTTON b[] = { { 100, L"Save" }, { 101, L"Don’t Save" } };
            auto q = L"Save the changes to “" + t.title() + L"”?";
            c.hwndParent = hwnd; c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW; c.pszWindowTitle = L" "; c.pszMainInstruction = q.c_str();
            c.cButtons = 2; c.pButtons = b; c.dwCommonButtons = TDCBF_CANCEL_BUTTON; c.nDefaultButton = 100;
            int hit = IDCANCEL;
            TaskDialogIndirect(&c, &hit, nullptr, nullptr);
            if (hit == 100 ? !save() : hit != 101) return;
        }
        dropBackup(*tabs[i]);
        tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(i));
        layoutsOf = nullptr;
        if (tabs.empty()) { newTab(); keepNow(); PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
        selectTab(std::min(i, tabs.size() - 1));
        keepSoon();
    }
    // Another program may have saved the file in the meantime.
    void checkDisk() {
        auto& t = tab();
        if (t.path.empty() || !t.stamp) return;
        auto now = stampOf(t.path);
        if (!now || now == t.stamp) return;
        if (t.doc.dirty()) { say(L"Another program has changed this file. Your version is kept until you save."); return; }
        size_t top = t.top;
        if (read(t, t.path)) { t.top = std::min(top, t.doc.rows() - 1); hitsAt = ~0ull; say(L"The file was changed by another program and has been read again."); }
    }

    // ---- Unsaved text survives closing, crashes and restarts ---------------------------

    static std::wstring folder() { auto f = dataFolder() + L"\\text"; CreateDirectoryW(f.c_str(), nullptr); return f; }
    void dropBackup(Tab& t) { if (!t.backup.empty()) DeleteFileW((folder() + L"\\" + t.backup).c_str()); t.backup.clear(); }
    void keepSoon() { saveTimer.start(1500, [this] { keepNow(); }, false); }
    void keepNow() {
        saveTimer.stop();
        Json all = Json::array();
        for (auto& t : tabs) {
            if (t->blank()) continue;
            bool dirty = t->doc.dirty();
            if (dirty && (t->backup.empty() || t->kept != t->doc.revision())) {
                if (t->backup.empty()) { GUID g; wchar_t n[40]; CoCreateGuid(&g); StringFromGUID2(g, n, 40); t->backup = std::wstring(n + 1, 36) + L".txt"; }
                if (!writeFile(folder() + L"\\" + t->backup, encodeUtf8(t->doc.text()))) say(L"Unsaved text could not be kept: " + errorText(HRESULT_FROM_WIN32(GetLastError())));
                t->kept = t->doc.revision();
            }
            Json j = Json::object();
            j.set("path", narrow(t->path));
            if (dirty) j.set("backup", narrow(t->backup));
            j.set("encoding", static_cast<double>(static_cast<int>(t->encoding)));
            j.set("ending", static_cast<double>(static_cast<int>(t->ending)));
            j.set("stamp", std::to_string(t->stamp));
            j.set("caret", static_cast<double>(t->caret));
            j.set("top", static_cast<double>(t->top));
            all.push(std::move(j));
        }
        Json root = Json::object();
        root.set("tabs", std::move(all));
        root.set("current", static_cast<double>(current));
        writeFile(folder() + L"\\open.json", root.dump());
    }
    void restore() {
        auto s = readFile(folder() + L"\\open.json");
        if (!s) return;
        Json root;
        try { root = Json::parse(*s); } catch (const std::exception& e) { log(L"open.json was unreadable: %S", e.what()); return; }
        for (auto& j : root["tabs"].items()) {
            auto t = std::make_unique<Tab>();
            auto path = widen(j["path"].string()), backup = widen(j["backup"].string());
            t->caret = static_cast<size_t>(std::max(0.0, j["caret"].number()));
            if (!backup.empty() && backup.find_first_of(L"\\/:") == std::wstring::npos) {
                auto b = readFile(folder() + L"\\" + backup, 1u << 30);
                Str text;
                if (!b || !decodeUtf8(*b, text)) continue;
                t->doc.load(std::move(text));
                t->doc.markDirty();
                t->path = path;
                t->backup = backup;
                t->kept = t->doc.revision();
                t->encoding = static_cast<Encoding>(std::clamp(static_cast<int>(j["encoding"].number()), 0, 4));
                t->ending = static_cast<Ending>(std::clamp(static_cast<int>(j["ending"].number()), 0, 3));
                t->stamp = _wcstoui64(widen(j["stamp"].string()).c_str(), nullptr, 10);
            } else if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES || !read(*t, path)) continue;
            t->caret = t->anchor = std::min(t->caret, t->doc.size());
            t->top = std::min(static_cast<size_t>(std::max(0.0, j["top"].number())), t->doc.rows() - 1);
            tabs.push_back(std::move(t));
        }
        current = static_cast<size_t>(std::max(0.0, root["current"].number()));
    }
    bool mayClose() override { keepNow(); return true; }

    // ---- Layout ------------------------------------------------------------------------

    void makeFont() {
        font = nullptr;
        auto& g = Gfx::get();
        const wchar_t* name = mono ? L"Cascadia Mono" : L"Segoe UI";
        com_ptr<IDWriteFontCollection> all;
        UINT32 at = 0;
        BOOL has = FALSE;
        static_cast<IDWriteFactory*>(g.dwrite.get())->GetSystemFontCollection(all.put(), FALSE);
        if (mono && all) { all->FindFamilyName(name, &at, &has); if (!has) name = L"Consolas"; }
        bool inter = !mono && g.fonts;
        winrt::check_hresult(g.dwrite->CreateTextFormat(inter ? L"Inter" : name, inter ? g.fonts.get() : nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", font.put()));
        font->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        rowH = std::round(size * (mono ? 1.4f : 1.5f));
        font->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, rowH, rowH * .76f);
        com_ptr<IDWriteTextLayout> l;
        g.dwrite->CreateTextLayout(L"0000", 4, font.get(), 1000, 100, l.put());
        DWRITE_TEXT_METRICS m{};
        l->GetMetrics(&m);
        tabWidth = std::max(8.f, m.widthIncludingTrailingWhitespace);
        font->SetIncrementalTabStop(tabWidth);
        layouts.clear();
        invalidate();
    }
    com_ptr<IDWriteTextLayout> layout(size_t r) {
        std::pair<uint64_t, float> key{ doc().revision(), wrap ? area.w() : 0 };
        if (layoutsOf != &tab() || layoutsFor != key || layouts.size() > 600) { layouts.clear(); layoutsOf = &tab(); layoutsFor = key; }
        auto& l = layouts[r];
        if (!l) { auto s = doc().row(r); winrt::check_hresult(Gfx::get().dwrite->CreateTextLayout(reinterpret_cast<const wchar_t*>(s.data()), static_cast<UINT32>(s.size()), font.get(), wrap ? std::max(20.f, area.w()) : 100000.f, 100000.f, l.put())); }
        return l;
    }
    float heightOf(size_t r) {
        if (!wrap) return rowH;
        DWRITE_TEXT_METRICS m{};
        layout(r)->GetMetrics(&m);
        return std::max<UINT32>(1, m.lineCount) * rowH;
    }
    void scrollBy(float dips) { // through rows of any height, without measuring the whole file
        auto& t = tab();
        size_t n = t.doc.rows();
        t.top = std::min(t.top, n - 1);
        t.over += dips;
        while (t.over < 0 && t.top > 0) t.over += heightOf(--t.top);
        while (t.top + 1 < n && t.over >= heightOf(t.top)) t.over -= heightOf(t.top++);
        if (t.top + 1 >= n) t.over = std::min(t.over, heightOf(n - 1) - rowH);
        t.over = std::max(0.f, t.over);
    }
    D2D1_POINT_2F spot(size_t pos, bool trailing = false) { // inside its row
        size_t r = doc().rowOf(pos);
        float x = 0, y = 0;
        DWRITE_HIT_TEST_METRICS m;
        layout(r)->HitTestTextPosition(static_cast<UINT32>(pos - doc().rowStart(r)), trailing, &x, &y, &m);
        return { x, std::floor(y / rowH + .01f) * rowH };
    }
    void reveal() { // brings the caret into view
        auto& t = tab();
        if (area.h() < rowH) { moved = true; return; }
        size_t r = t.doc.rowOf(t.caret);
        auto p = spot(t.caret);
        if (r < t.top || (r == t.top && p.y < t.over)) { t.top = r; t.over = p.y; }
        else {
            float y = -t.over;
            size_t i = t.top;
            for (; i < r && y < area.h(); ++i) y += heightOf(i);
            if (i < r) { t.top = r; t.over = p.y; scrollBy(-(area.h() * .6f)); }
            else if (float low = y + p.y + rowH - area.h() + 4; low > 0) scrollBy(low);
        }
        if (!wrap) { if (p.x < t.side + 10) t.side = std::max(0.f, p.x - 60); else if (p.x > t.side + area.w() - 20) t.side = p.x - area.w() + 60; }
        else t.side = 0;
    }
    size_t hit(float x, float y) {
        auto& t = tab();
        if (seen.empty()) return t.caret;
        const Seen* s = &seen.back();
        for (auto& k : seen) if (y < k.y + k.h) { s = &k; break; }
        BOOL trail = FALSE, in = FALSE;
        DWRITE_HIT_TEST_METRICS m;
        s->l->HitTestPoint(x - area.l + t.side, std::clamp(y - s->y, 0.f, s->h - 1), &trail, &in, &m);
        size_t p = t.doc.rowStart(s->row) + m.textPosition + (trail ? m.length : 0);
        return std::min(p, t.doc.rowEnd(s->row));
    }

    // ---- Editing -----------------------------------------------------------------------

    void wake() { // the caret shows at once and blinks for a while
        blink = true;
        auto n = std::make_shared<int>(0);
        UINT every = GetCaretBlinkTime();
        if (every != INFINITE && GetForegroundWindow() == hwnd) blinkTimer.start(every, [this, n] { blink = !blink; if (++*n > 20) { blink = true; post([this] { blinkTimer.stop(); }); } invalidate(); });
        else blinkTimer.stop();
        invalidate();
    }
    size_t from() { return std::min(tab().caret, tab().anchor); }
    size_t to() { return std::max(tab().caret, tab().anchor); }
    void move(size_t p, bool extend, bool keepColumn = false) { auto& t = tab(); t.caret = p; if (!extend) t.anchor = p; if (!keepColumn) t.wanted = -1; t.doc.breakTyping(); reveal(); wake(); }
    void changed() {
        auto& t = tab();
        t.wanted = -1;
        if (t.path.empty()) SetWindowTextW(hwnd, (t.title() + L" - Text Editor").c_str());
        reveal();
        keepSoon();
        wake();
    }
    void insert(View s, bool typing = false) {
        auto& t = tab();
        size_t a = from(), b = to();
        t.doc.replace(a, b, s, typing);
        t.caret = t.anchor = a + s.size();
        changed();
    }
    void vertical(int rows, bool extend) {
        auto& t = tab();
        auto p = spot(t.caret);
        if (t.wanted < 0) t.wanted = p.x;
        size_t r = t.doc.rowOf(t.caret);
        float y = p.y + rows * rowH;
        while (y < 0 && r > 0) y += heightOf(--r);
        while (r + 1 < t.doc.rows() && y >= heightOf(r)) y -= heightOf(r++);
        if (y < 0) { move(0, extend, true); return; }
        if (y >= heightOf(r)) { move(t.doc.size(), extend, true); return; }
        BOOL trail, in;
        DWRITE_HIT_TEST_METRICS m;
        layout(r)->HitTestPoint(t.wanted, y + rowH / 2, &trail, &in, &m);
        move(std::min(t.doc.rowStart(r) + m.textPosition + (trail ? m.length : 0), t.doc.rowEnd(r)), extend, true);
    }
    void edge(bool end, bool extend) { // of the line on screen
        auto& t = tab();
        size_t r = t.doc.rowOf(t.caret), start = t.doc.rowStart(r);
        auto p = spot(t.caret);
        BOOL trail, in;
        DWRITE_HIT_TEST_METRICS m;
        layout(r)->HitTestPoint(end ? 1e6f : 0.f, p.y + rowH / 2, &trail, &in, &m);
        size_t at = std::min(start + m.textPosition + (trail && !(wrap && end && start + m.textPosition + m.length < t.doc.rowEnd(r)) ? m.length : 0), t.doc.rowEnd(r));
        if (!end) { size_t first = at; while (first < t.doc.rowEnd(r) && (t.doc.text()[first] == ' ' || t.doc.text()[first] == '\t')) ++first; if (t.caret != first && p.y == 0) at = first; } // first to the text, then to the margin
        move(at, extend);
    }
    void newLine() { // keeps the indentation
        auto& d = doc();
        size_t a = from(), r = d.rowOf(a);
        while (r && !d.rowIsLine(r)) --r;
        size_t s = d.rowStart(r), e = s;
        while (e < a && (d.text()[e] == ' ' || d.text()[e] == '\t')) ++e;
        insert(u"\n" + d.text().substr(s, e - s));
    }
    void indent(bool back) {
        auto& t = tab();
        size_t a = t.doc.rowOf(from()), b = t.doc.rowOf(to());
        if (!back && a == b) { insert(u"\t", true); return; }
        if (b > a && t.doc.rowStart(b) == to()) --b;
        size_t start = t.doc.rowStart(a), end = t.doc.rowEnd(b);
        Str out;
        for (size_t r = a; r <= b; ++r) {
            auto s = t.doc.row(r);
            if (r > a) out += u'\n';
            if (!back) { if (!s.empty()) out += u'\t'; }
            else { size_t k = 0; if (!s.empty() && s[0] == '\t') k = 1; else while (k < 4 && k < s.size() && s[k] == ' ') ++k; s.remove_prefix(k); }
            out += s;
        }
        for (size_t r = a + 1; r <= b; ++r) if (!t.doc.rowIsLine(r)) return; // pieces of one very long line
        t.doc.replace(start, end, out);
        t.anchor = start; t.caret = start + out.size();
        changed();
    }
    void copy(bool cut) {
        size_t a = from(), b = to();
        if (a == b || !OpenClipboard(hwnd)) return;
        EmptyClipboard();
        auto s = wide(applyEndings(View(doc().text()).substr(a, b - a), tab().ending == Ending::Mixed ? Ending::Mixed : Ending::Crlf));
        if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t))) { memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g); }
        CloseClipboard();
        if (cut) insert({});
    }
    void paste() {
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(hwnd)) return;
        Str s;
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) if (auto* p = static_cast<const wchar_t*>(GlobalLock(h))) { s = u16(std::wstring_view(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)))); GlobalUnlock(h); }
        CloseClipboard();
        Str o;
        for (size_t i = 0; i < s.size(); ++i) { if (s[i] != '\r') o += s[i]; else if (i + 1 >= s.size() || s[i + 1] != '\n') o += u'\n'; }
        if (!o.empty()) insert(o);
    }
    void history(bool back) { auto& t = tab(); size_t a, b; if (back ? t.doc.undo(a, b) : t.doc.redo(a, b)) { t.anchor = a; t.caret = b; changed(); } }

    // ---- Find --------------------------------------------------------------------------

    void look() {
        if (hitsAt == doc().revision()) return;
        hits = finding ? findAll(doc().text(), { u16(what.text), matchCase, wholeWord }) : decltype(hits){};
        hitsAt = doc().revision();
    }
    void find(bool replace) {
        bool was = finding;
        finding = true;
        replacing = replace || (was && replacing && focus != "text");
        goingTo = false;
        size_t a = from(), b = to();
        if (b > a && b - a < 200 && doc().text().substr(a, b - a).find(u'\n') == Str::npos) what.set(wide(View(doc().text()).substr(a, b - a)));
        what.selectAll();
        hitsAt = ~0ull;
        Window::setFocus("find", false);
    }
    void closeFind() { finding = false; hits.clear(); hitsAt = ~0ull; focusText(); }
    void next(bool back, bool fromStart = false) {
        look();
        if (hits.empty()) return;
        size_t a = fromStart ? from() : back ? from() : to();
        auto it = std::lower_bound(hits.begin(), hits.end(), a, [](auto& h, size_t p) { return h.first < p; });
        if (back) it = it == hits.begin() ? hits.end() - 1 : it - 1; else if (it == hits.end()) it = hits.begin();
        tab().anchor = it->first;
        tab().caret = it->second;
        reveal();
        invalidate();
    }
    size_t hitNumber() { for (size_t i = 0; i < hits.size(); ++i) if (hits[i].first == from() && hits[i].second == to()) return i + 1; return 0; }
    void replaceOne() {
        look();
        if (tab().readOnly) return;
        if (hitNumber()) { insert(u16(with.text)); }
        next(false);
    }
    void replaceEvery() {
        look();
        if (hits.empty() || tab().readOnly) return;
        size_t n = hits.size();
        doc().replaceAll(hits, u16(with.text));
        tab().caret = tab().anchor = std::min(tab().caret, doc().size());
        changed();
        say(format(L"%zu replaced", n));
    }

    // ---- Painting ----------------------------------------------------------------------

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF all = client();
        RectF top = all.takeTop(kTabs);
        page(ui, all);
        ui.fill(RectF::xywh(0, all.t, all.w(), 1), t.stroke);
        paintTabs(ui, top);
        if (finding) paintFind(ui, all.takeTop(replacing ? 82.f : 46.f));
        else if (goingTo) {
            RectF r = all.takeTop(46).inset(12, 8);
            ui.edit("line", r.takeLeft(200, 8), L"Line number", line, L"Line number", {});
            ui.button("golineok", r.takeLeft(50), "", L"Go", [this] { goLine(); }, { .filled = true, .text = 12.5f });
        }
        paintStatus(ui, all.takeBottom(kStatus));
        paintText(ui, all);
    }
    void paintTabs(Ui& ui, RectF r) {
        auto& t = theme();
        ui.windowButtons(r.l + 18, r.t + 17, true, true);
        r.l += 84;
        auto& menu = ui.button("menu", r.takeRight(34, 8).inset(0, 8), "more", L"", [this] { RECT b = toScreen(Window::find("menu")->r); mainMenu({ b.left, b.bottom + px(2) }); }, { .iconSize = 17 });
        menu.name = L"Menu"; menu.tip = L"Menu";
        auto& f = ui.button("findbutton", r.takeRight(34, 0).inset(0, 8), "search", L"", [this] { if (finding) closeFind(); else find(false); }, { .iconSize = 16 });
        f.name = L"Find"; f.tip = L"Find (Ctrl+F)";
        float w = std::clamp((r.w() - 40) / tabs.size(), 60.f, 200.f);
        for (size_t i = 0; i < tabs.size(); ++i) {
            RectF b = r.takeLeft(w, 4);
            if (b.r > r.r) break;
            b = b.inset(0, 8);
            std::string id = "tab" + std::to_string(i);
            bool on = i == current;
            if (on) ui.fillRound(b, 8, t.dark ? rgb(0xFFFFFF, .14f) : rgb(0xFFFFFF, .9f)); else if (ui.hot(id)) ui.fillRound(b, 8, t.fill);
            RectF in = b.inset(11, 0), x = in.takeRight(18, 4);
            bool dirty = tabs[i]->doc.dirty(), over = ui.hot(id) || ui.hot("close" + id);
            ui.text(tabs[i]->title(), in, on ? t.text : t.dim, { 12.5f, on ? 550 : 450 });
            if (ui.focused(id)) ui.focusRing(b, 8);
            Control c;
            c.id = id; c.r = b; c.role = Role::Tab; c.name = tabs[i]->title(); c.selected = on; c.value = dirty ? L"Not saved" : L""; c.tip = tabs[i]->path;
            c.click = [this, i] { selectTab(i); };
            c.drag = [this, i, w](float mx, float, int phase) { // tabs can be put in another order
                if (phase == 0) { dragTab = i; return; }
                if (phase != 1) return;
                size_t to = static_cast<size_t>(std::clamp((mx - 84) / (w + 4), 0.f, tabs.size() - 1.f));
                if (to != dragTab) { auto held = std::move(tabs[dragTab]); tabs.erase(tabs.begin() + static_cast<std::ptrdiff_t>(dragTab)); tabs.insert(tabs.begin() + static_cast<std::ptrdiff_t>(to), std::move(held)); current = dragTab = to; invalidate(); }
            };
            ui.add(std::move(c));
            if (dirty && !over) ui.circle(x.cx() + 2, x.cy(), 3.5f, t.dim);
            else if (on || over) { auto& k = ui.button("close" + id, RectF::xywh(x.l, x.cy() - 9, 18, 18), "close", L"", [this, i] { closeTab(i); }, { .radius = 9, .iconSize = 10 }); k.name = L"Close " + tabs[i]->title(); }
        }
        auto& n = ui.button("newtab", r.takeLeft(30).inset(0, 9), "plus", L"", [this] { newTab(); }, { .iconSize = 15 });
        n.name = L"New tab"; n.tip = L"New tab (Ctrl+N)";
    }
    size_t dragTab = 0;
    void paintFind(Ui& ui, RectF r) {
        auto& t = theme();
        ui.fill(RectF::xywh(r.l, r.b - 1, r.w(), 1), t.stroke);
        r = r.inset(12, 8);
        RectF a = r.takeTop(30, 6);
        look();
        auto search = [this] { hitsAt = ~0ull; next(false, true); invalidate(); };
        float w = std::clamp(a.w() * .4f, 130.f, 320.f);
        ui.edit("find", a.takeLeft(w, 8), L"Find", what, L"Find", search, "search");
        auto round = [&](const std::string& id, const char* icon, const wchar_t* name, std::function<void()> f) { auto& c = ui.button(id, a.takeLeft(28, 2).inset(0, 1), icon, L"", std::move(f), { .iconSize = 15 }); c.name = c.tip = name; };
        round("previous", "up", L"Previous", [this] { next(true); });
        round("next", "down", L"Next", [this] { next(false); });
        auto chip = [&](const std::string& id, const wchar_t* label, const wchar_t* name, bool& v) { auto& c = ui.button(id, a.takeLeft(34, 4).inset(0, 2), "", label, [&v, search] { v = !v; search(); }, { .filled = !v, .primary = v, .text = 12 }); c.name = c.tip = name; c.value = v ? L"On" : L"Off"; };
        a.l += 6;
        chip("case", L"Aa", L"Match case", matchCase);
        chip("word", L"ab|", L"Whole words", wholeWord);
        auto& x = ui.button("closefind", a.takeRight(28, 6).inset(0, 1), "close", L"", [this] { closeFind(); }, { .iconSize = 13 });
        x.name = L"Close find";
        if (!replacing && a.w() > 150) ui.button("showreplace", a.takeRight(76, 8).inset(0, 2), "", L"Replace", [this] { replacing = true; invalidate(); }, { .filled = true, .text = 12 });
        size_t n = hitNumber();
        if (!what.text.empty() && a.w() > 60) ui.label(hits.empty() ? L"Not found" : n ? format(L"%zu of %zu", n, hits.size()) : format(L"%zu found", hits.size()), a, { .size = 12, .numeric = true }, hits.empty() ? t.bad : t.dim);
        if (!replacing) return;
        ui.edit("with", r.takeLeft(w, 8), L"Replace with", with, L"Replace with", {});
        ui.button("replaceone", r.takeLeft(76, 6).inset(0, 2), "", L"Replace", [this] { replaceOne(); }, { .filled = true, .text = 12 });
        ui.button("replaceall", r.takeLeft(90).inset(0, 2), "", L"Replace All", [this] { replaceEvery(); }, { .filled = true, .text = 12 });
    }
    void paintStatus(Ui& ui, RectF r) {
        auto& t = theme();
        ui.fill(RectF::xywh(r.l, r.t, r.w(), 1), t.stroke);
        r = r.inset(14, 0);
        if (!message.empty()) { ui.label(message, r, { 12, 500 }); return; }
        auto& b = tab();
        static const wchar_t* ends[] = { L"Windows (CRLF)", L"Unix (LF)", L"Mac (CR)", L"Mixed line ends" };
        static const wchar_t* codes[] = { L"UTF-8", L"UTF-8 with BOM", L"UTF-16 LE", L"UTF-16 BE", L"ANSI" };
        auto part = [&](const std::string& id, const std::wstring& s, std::function<void(POINT)> menu) {
            float w = Gfx::get().measure(s, { 12 }) + 16;
            if (r.w() < w + 130) return;
            RectF c = r.takeRight(w, 2);
            ui.button(id, c.inset(0, 4), "", L"", [this, id, menu] { RECT k = toScreen(Window::find(id)->r); menu({ k.left, k.top - px(4) }); }, { .radius = 5 }).name = s;
            ui.text(s, c, t.dim, { .size = 12, .align = Align::Center });
        };
        part("encoding", codes[static_cast<int>(b.encoding)], [this](POINT p) {
            std::vector<MenuItem> m;
            for (int i = 0; i < 4; ++i) m.push_back({ codes[i], "", [this, i] { tab().encoding = static_cast<Encoding>(i); doc().markDirty(); keepSoon(); invalidate(); }, !tab().readOnly, static_cast<int>(tab().encoding) == i });
            showMenu(std::move(m), p, true, hwnd, ring);
        });
        part("endings", ends[static_cast<int>(b.ending)], [this](POINT p) {
            std::vector<MenuItem> m;
            for (int i = 0; i < 3; ++i) m.push_back({ ends[i], "", [this, i] { setEnding(static_cast<Ending>(i)); }, !tab().readOnly, static_cast<int>(tab().ending) == i });
            showMenu(std::move(m), p, true, hwnd, ring);
        });
        part("zoom", format(L"%.0f pt", size), [this](POINT p) { std::vector<MenuItem> m; for (int s : { 10, 12, 14, 16, 20, 24, 32 }) m.push_back({ std::to_wstring(s) + L" pt", "", [this, s] { zoom(static_cast<float>(s)); }, true, static_cast<int>(size) == s }); showMenu(std::move(m), p, true, hwnd, ring); });
        size_t row = b.doc.rowOf(b.caret), first = row;
        while (first && !b.doc.rowIsLine(first)) --first;
        std::wstring s = format(L"Line %zu, column %zu", b.doc.lineNumber(row), b.caret - b.doc.rowStart(first) + 1);
        if (from() != to()) s += format(L"   ·   %zu selected", to() - from());
        else if (r.w() > 330) s += format(L"   ·   %zu characters", b.doc.size());
        if (b.readOnly) s += L"   ·   Read only";
        ui.label(s, r, { .size = 12, .numeric = true }, t.dim);
    }
    void setEnding(Ending e) {
        auto& t = tab();
        if (t.ending == Ending::Mixed) { Str s; auto& x = t.doc.text(); for (size_t i = 0; i < x.size(); ++i) { if (x[i] != '\r') s += x[i]; else if (i + 1 >= x.size() || x[i + 1] != '\n') s += u'\n'; } t.doc.replace(0, t.doc.size(), s); t.caret = t.anchor = std::min(t.caret, t.doc.size()); }
        t.ending = e;
        t.doc.markDirty();
        changed();
    }
    void paintText(Ui& ui, RectF r) {
        auto& t = theme();
        auto& b = tab();
        if (focus == "text") editing = nullptr; // typing goes to the page, not to the field that had it before
        float gutter = 0;
        if (numbers) gutter = Gfx::get().measure(std::to_wstring(b.doc.lines()), { .size = 12, .numeric = true }) + 22;
        RectF was = area;
        area = { r.l + kPad + gutter, r.t + 8, r.r - kPad - 4, r.b };
        if (moved || (wrap && was.w() != area.w() && was.w() > 0)) { moved = false; if (focus == "text") reveal(); }
        b.top = std::min(b.top, b.doc.rows() - 1);
        scrollBy(0);
        bool active = focus == "text" && GetForegroundWindow() == hwnd;
        size_t a = from(), z = to();
        look();
        seen.clear();
        ui.clip({ r.l, r.t, r.r, r.b });
        float y = area.t - b.over;
        size_t lineNo = numbers ? b.doc.lineNumber(b.top) : 0;
        auto marks = [&](IDWriteTextLayout* l, size_t start, size_t end, size_t f, size_t e, Color c, bool newline) {
            size_t p = std::max(f, start), q = std::min(e, end);
            if (p > q || (p == q && !newline)) return;
            std::vector<DWRITE_HIT_TEST_METRICS> m(32);
            UINT32 n = 0;
            if (p < q) {
                HRESULT hr = l->HitTestTextRange(static_cast<UINT32>(p - start), static_cast<UINT32>(q - p), area.l - b.side, y, m.data(), static_cast<UINT32>(m.size()), &n);
                if (hr == E_NOT_SUFFICIENT_BUFFER) { m.resize(n); hr = l->HitTestTextRange(static_cast<UINT32>(p - start), static_cast<UINT32>(q - p), area.l - b.side, y, m.data(), n, &n); }
                if (FAILED(hr)) return;
                for (UINT32 i = 0; i < n; ++i) ui.fillRound(RectF::xywh(m[i].left, m[i].top, std::max(2.f, m[i].width), rowH), 2.5f, c);
            }
            if (newline) { float x = 0, v = 0; DWRITE_HIT_TEST_METRICS k; l->HitTestTextPosition(static_cast<UINT32>(end - start), FALSE, &x, &v, &k); ui.fillRound(RectF::xywh(area.l - b.side + x, y + std::floor(v / rowH + .01f) * rowH, 5, rowH), 2, c); }
        };
        for (size_t i = b.top; i < b.doc.rows() && y < r.b; ++i) {
            auto l = layout(i);
            float h = heightOf(i);
            size_t start = b.doc.rowStart(i), end = b.doc.rowEnd(i);
            if (!hits.empty()) for (auto it = std::lower_bound(hits.begin(), hits.end(), start, [](auto& k, size_t p) { return k.second <= p; }); it != hits.end() && it->first < end; ++it) marks(l.get(), start, end, it->first, it->second, t.dark ? rgb(0xFFD60A, .30f) : rgb(0xFFD60A, .55f), false);
            if (a != z) marks(l.get(), start, end, a, z, alpha(t.accent, focus == "text" || finding ? .35f : .2f), a <= end && z > end);
            ui.dc->DrawTextLayout({ area.l - b.side, y }, l.get(), ui.brush(t.text), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
            if (numbers && b.doc.rowIsLine(i)) { if (i > b.top) ++lineNo; ui.fill({ r.l + 1, y, area.l - 6, y + h }, b.side > 0 ? t.surface : Color{}); ui.text(std::to_wstring(lineNo), { r.l + 6, y, area.l - 14, y + rowH }, t.dim, { .size = 12, .align = Align::End, .numeric = true }); }
            if (active && blink && b.caret >= start && b.caret <= end && (b.caret < end || i + 1 >= b.doc.rows() || b.doc.rowIsLine(i + 1))) {
                auto p = spot(b.caret);
                ui.fill(RectF::xywh(area.l - b.side + p.x - .5f, y + p.y + 1, 2, rowH - 2), t.accent);
            }
            seen.push_back({ i, y, h, l });
            y += h;
        }
        if (!b.doc.size() && b.path.empty()) ui.text(L"Start typing, or drop a file here", RectF::xywh(area.l, area.t, area.w(), rowH), t.dim, { .size = size });
        ui.unclip();
        Control c;
        c.id = "text"; c.r = r; c.role = Role::Edit; c.name = b.title(); c.value = wide(View(b.doc.text()).substr(0, 60000));
        ui.add(std::move(c));
        size_t rows = b.doc.rows(), screen = std::max<size_t>(1, seen.size());
        if (rows > screen || b.top || b.over > 0) { // by rows, as the exact height of a wrapped file is not known
            RectF k = { r.r - 12, r.t + 2, r.r, r.b - 2 };
            float span = static_cast<float>(rows + 1), h = std::max(32.f, k.h() * screen / span), at = k.t + (k.h() - h) * std::min(1.f, b.top / std::max(1.f, static_cast<float>(rows - 1)));
            bool on = ui.hot("scroll") || ui.pressed("scroll");
            ui.fillRound(RectF::xywh(k.r - (on ? 9.f : 7.f), at, on ? 7.f : 4.f, h), 3.5f, on ? t.dim : t.fillPress);
            Control s;
            s.id = "scroll"; s.r = k; s.focusable = false; s.name = L"Scroll";
            s.drag = [this, k, h](float, float y2, int phase) { if (phase == 1) { auto& q = tab(); q.top = static_cast<size_t>(std::clamp((y2 - k.t - h / 2) / std::max(1.f, k.h() - h), 0.f, 1.f) * (q.doc.rows() - 1)); q.over = 0; invalidate(); } };
            ui.add(std::move(s));
        }
    }

    // ---- Menus -------------------------------------------------------------------------

    void zoom(float s) { size = std::clamp(s, 8.f, 48.f); makeFont(); keep("textSize", static_cast<double>(size)); reveal(); }
    void mainMenu(POINT p) {
        showMenu({ { L"New Tab", "plus", [this] { newTab(); }, true, false, L"Ctrl+N" }, { L"Open…", "folder", [this] { openDialog(); }, true, false, L"Ctrl+O" }, { L"Save", "download", [this] { save(); }, true, false, L"Ctrl+S" },
                   { L"Save As…", "", [this] { save(true); }, true, false, L"Ctrl+Shift+S" }, { L"Show in Files", "", [this] { openUri(moduleFolder() + L"\\VitrineFiles.exe", L"\"" + tab().path + L"\""); }, !tab().path.empty() }, MenuItem::separator(),
                   { L"Find…", "search", [this] { find(false); }, true, false, L"Ctrl+F" }, { L"Replace…", "", [this] { find(true); }, true, false, L"Ctrl+H" }, { L"Go to Line…", "", [this] { askLine(); }, true, false, L"Ctrl+G" }, { L"Insert Date and Time", "", [this] { stampTime(); }, !tab().readOnly, false, L"F5" }, MenuItem::separator(),
                   { L"Wrap Lines", "", [this] { wrap = !wrap; keep("textWrap", wrap); makeFont(); reveal(); }, true, wrap }, { L"Line Numbers", "", [this] { numbers = !numbers; keep("textNumbers", numbers); invalidate(); }, true, numbers },
                   { L"Fixed-width Font", "", [this] { mono = !mono; keep("textMono", mono); makeFont(); }, true, mono }, { L"Larger", "", [this] { zoom(size + 2); }, true, false, L"Ctrl++" }, { L"Smaller", "", [this] { zoom(size - 2); }, true, false, L"Ctrl+-" } }, p, false, hwnd, ring);
    }
    void textMenu(POINT p) {
        bool some = from() != to(), can = !tab().readOnly;
        showMenu({ { L"Undo", "", [this] { history(true); }, can && doc().canUndo(), false, L"Ctrl+Z" }, { L"Redo", "", [this] { history(false); }, can && doc().canRedo(), false, L"Ctrl+Y" }, MenuItem::separator(),
                   { L"Cut", "cut", [this] { copy(true); }, some && can, false, L"Ctrl+X" }, { L"Copy", "copy", [this] { copy(false); }, some, false, L"Ctrl+C" }, { L"Paste", "paste", [this] { paste(); }, can && IsClipboardFormatAvailable(CF_UNICODETEXT) != 0, false, L"Ctrl+V" },
                   { L"Select All", "", [this] { tab().anchor = 0; tab().caret = doc().size(); invalidate(); }, doc().size() > 0, false, L"Ctrl+A" } }, p, false, hwnd, false);
    }
    void askLine() { finding = false; goingTo = true; line.set(std::to_wstring(doc().lineNumber(doc().rowOf(tab().caret)))); line.selectAll(); Window::setFocus("line", false); }
    void goLine() { auto n = static_cast<size_t>(std::max(1, _wtoi(line.text.c_str()))); focusText(); move(doc().rowStart(doc().rowOfLine(n)), false); }
    void stampTime() {
        wchar_t d[80], c[40];
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, c, 40);
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, d, 80, nullptr);
        insert(u16(std::wstring(c) + L" " + d));
    }

    // ---- Input -------------------------------------------------------------------------

    void onWheel(float n, float, float) override {
        if (GetKeyState(VK_CONTROL) < 0) { zoom(size + (n > 0 ? 1.f : -1.f)); return; }
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (GetKeyState(VK_SHIFT) < 0 && !wrap) { tab().side = std::max(0.f, tab().side - n * 60); invalidate(); return; }
        rest += -n * (lines == WHEEL_PAGESCROLL ? area.h() : lines * rowH);
        glideOn();
    }
    float rest = 0; // what the wheel still has to move
    void glideOn() {
        if (!motion()) { scrollBy(std::exchange(rest, 0.f)); invalidate(); return; }
        if (gliding) return;
        gliding = true;
        glideStep();
    }
    bool gliding = false;
    void glideStep() {
        float d = std::fabs(rest) < 1 ? rest : rest * .22f;
        rest -= d;
        scrollBy(d);
        if (!rest) { gliding = false; invalidate(); return; }
        invalidate();
        scrollTimer.start(10, [this] { glideStep(); }, false);
    }
    void onDrop(const std::vector<std::wstring>& files) override { for (auto& f : files) openFile(f); front(); }

    bool onKey(int vk, bool ctrl, bool shift, bool alt) override {
        auto& t = tab();
        if (ctrl && !alt) switch (vk) {
        case 'N': case 'T': newTab(); return true;
        case 'O': openDialog(); return true;
        case 'S': save(shift); return true;
        case 'W': closeTab(current); return true;
        case 'F': find(false); return true;
        case 'H': find(true); return true;
        case 'G': askLine(); return true;
        case VK_TAB: selectTab((current + (shift ? tabs.size() - 1 : 1)) % tabs.size()); return true;
        case VK_OEM_PLUS: case VK_ADD: zoom(size + 2); return true;
        case VK_OEM_MINUS: case VK_SUBTRACT: zoom(size - 2); return true;
        case '0': zoom(14); return true;
        }
        if (vk == VK_F3) { next(shift); return true; }
        if (focus == "line") { if (vk == VK_RETURN) { goLine(); return true; } if (vk == VK_ESCAPE) { focusText(); return true; } return false; }
        if (finding && vk == VK_ESCAPE) { closeFind(); return true; }
        if (focus == "find") { if (vk == VK_RETURN) { next(shift); return true; } return false; }
        if (focus == "with") { if (vk == VK_RETURN) { replaceOne(); return true; } return false; }
        if (focus != "text" || alt) return false;
        bool can = !t.readOnly;
        switch (vk) {
        case VK_LEFT: move(ctrl ? t.doc.word(t.caret, -1) : !shift && from() != to() ? from() : t.doc.step(t.caret, -1), shift); return true;
        case VK_RIGHT: move(ctrl ? t.doc.word(t.caret, 1) : !shift && from() != to() ? to() : t.doc.step(t.caret, 1), shift); return true;
        case VK_UP: case VK_DOWN: if (ctrl) { scrollBy(vk == VK_UP ? -rowH : rowH); invalidate(); } else vertical(vk == VK_UP ? -1 : 1, shift); return true;
        case VK_PRIOR: case VK_NEXT: { int n = std::max(1, static_cast<int>(area.h() / rowH) - 1); vertical(vk == VK_PRIOR ? -n : n, shift); return true; }
        case VK_HOME: if (ctrl) move(0, shift); else edge(false, shift); return true;
        case VK_END: if (ctrl) move(t.doc.size(), shift); else edge(true, shift); return true;
        case VK_BACK: case VK_DELETE:
            if (!can) return true;
            if (shift && vk == VK_DELETE) { copy(true); return true; }
            if (from() == to()) t.anchor = vk == VK_BACK ? (ctrl ? t.doc.word(t.caret, -1) : t.doc.step(t.caret, -1)) : (ctrl ? t.doc.word(t.caret, 1) : t.doc.step(t.caret, 1));
            if (from() != to()) insert({});
            return true;
        case VK_RETURN: if (can) newLine(); return true;
        case VK_TAB: if (can && !ctrl) indent(shift); return true;
        case VK_SPACE: return true; // arrives as a character
        case VK_F5: if (can) stampTime(); return true;
        case VK_INSERT: if (ctrl) copy(false); else if (shift && can) paste(); return true;
        case VK_ESCAPE: t.anchor = t.caret; invalidate(); return true;
        case VK_APPS: { auto p = caretPoint(); textMenu(toScreen(p.x, p.y + rowH)); return true; }
        }
        if (ctrl) switch (vk) {
        case 'A': t.anchor = 0; t.caret = t.doc.size(); invalidate(); return true;
        case 'C': copy(false); return true;
        case 'X': if (can) copy(true); return true;
        case 'V': if (can) paste(); return true;
        case 'Z': if (can) history(!shift); return true;
        case 'Y': if (can) history(false); return true;
        }
        return false;
    }
    D2D1_POINT_2F caretPoint() {
        auto p = spot(tab().caret);
        size_t r = doc().rowOf(tab().caret);
        for (auto& s : seen) if (s.row == r) return { area.l - tab().side + p.x, s.y + p.y };
        return { area.l, area.t };
    }

    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        const float x = GET_X_LPARAM(l) / scale, y = GET_Y_LPARAM(l) / scale;
        auto inText = [&] { auto* c = at(x, y); return c && c->id == "text"; };
        switch (m) {
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            if (!inText()) break;
            hideTooltip();
            bool third = m == WM_LBUTTONDOWN && GetTickCount64() - doubleAt < GetDoubleClickTime() && std::hypot(x - doubleX, y - doubleY) < 4;
            focusText();
            SetCapture(hwnd);
            selecting = true;
            byWord = m == WM_LBUTTONDBLCLK;
            size_t p = hit(x, y);
            auto& t = tab();
            if (third) { size_t r = t.doc.rowOf(p), e = r; while (r && !t.doc.rowIsLine(r)) --r; ++e; while (e < t.doc.rows() && !t.doc.rowIsLine(e)) ++e; t.anchor = t.doc.rowStart(r); t.caret = e < t.doc.rows() ? t.doc.rowStart(e) : t.doc.size(); selecting = false; invalidate(); }
            else if (byWord) { grip = t.doc.wordAt(p); t.anchor = grip.first; t.caret = grip.second; doubleAt = GetTickCount64(); doubleX = x; doubleY = y; invalidate(); }
            else move(p, (w & MK_SHIFT) != 0);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (!selecting) break;
            dragTo(x, y);
            return 0;
        case WM_LBUTTONUP: if (!selecting) break; selecting = false; autoScroll.stop(); ReleaseCapture(); return 0;
        case WM_CAPTURECHANGED: selecting = false; autoScroll.stop(); break;
        case WM_RBUTTONUP: {
            if (!inText()) break;
            size_t p = hit(x, y);
            focusText();
            if (p < from() || p > to()) move(p, false);
            textMenu(toScreen(x, y));
            return 0;
        }
        case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && hover == "text") { SetCursor(LoadCursorW(nullptr, IDC_IBEAM)); return TRUE; } break;
        case WM_MBUTTONUP: { auto* c = at(x, y); if (c && c->id.rfind("tab", 0) == 0) closeTab(std::stoul(c->id.substr(3))); return 0; }
        case WM_CHAR:
            if (focus != "text" || editing) break;
            if (w < 32 || w == 127) return 0;
            if (tab().readOnly) { MessageBeep(MB_OK); return 0; }
            { char16_t c = static_cast<char16_t>(w); insert(View(&c, 1), true); }
            return 0;
        case WM_IME_STARTCOMPOSITION:
            if (focus != "text") break;
            if (HIMC imc = ImmGetContext(hwnd)) {
                auto p = caretPoint();
                COMPOSITIONFORM f{ CFS_POINT, { px(p.x), px(p.y) }, {} };
                ImmSetCompositionWindow(imc, &f);
                ImmReleaseContext(hwnd, imc);
            }
            break;
        case WM_ACTIVATE:
            if (LOWORD(w) != WA_INACTIVE) post([this] { if (!tabs.empty()) { checkDisk(); wake(); } }); else { blinkTimer.stop(); if (!tabs.empty()) keepSoon(); }
            break;
        case WM_ENDSESSION: if (w) keepNow(); return 0;
        }
        return frame(m, w, l);
    }
    ULONGLONG doubleAt = 0;
    float doubleX = 0, doubleY = 0, lastX = 0, lastY = 0;
    Timer autoScroll;
    void dragTo(float x, float y) {
        lastX = x; lastY = y;
        auto& t = tab();
        size_t p = hit(x, y);
        if (byWord) { auto k = t.doc.wordAt(p); t.anchor = p < grip.first ? grip.second : grip.first; t.caret = p < grip.first ? k.first : std::max(k.second, grip.second); }
        else t.caret = p;
        t.wanted = -1;
        float out = y < area.t ? y - area.t : y > area.b ? y - area.b : 0;
        if (out && !autoScroll.running()) autoScroll.start(30, [this] { float o = lastY < area.t ? lastY - area.t : lastY > area.b ? lastY - area.b : 0; if (!o || !selecting) { post([this] { autoScroll.stop(); }); return; } scrollBy(o * .5f); paintNow(); dragTo(lastX, lastY); });
        invalidate();
    }
};

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    return runApp(L"Vitrine.Text", L"Text Editor", line, [] { auto w = std::make_unique<TextWindow>(); w->open(); return w; });
}
