// Search: the Windows index first, and a cancellable scan for places it does not cover.
#include "files.h"
#include "../ui/interop.h"
#include <oledb.h>
#include <oledberr.h>
#include <searchapi.h>

#ifdef __MINGW32__
VT_UUID(ISearchManager, 0xAB310581, 0xAC80, 0x11D1, 0x8D, 0xF3, 0x00, 0xC0, 0x4F, 0xB6, 0xEF, 0x69)
VT_UUID(ISearchCrawlScopeManager, 0xAB310581, 0xAC80, 0x11D1, 0x8D, 0xF3, 0x00, 0xC0, 0x4F, 0xB6, 0xEF, 0x55)
#endif

namespace vt::files {

using winrt::com_ptr;

static const std::vector<std::wstring>& extensions(Kind k) {
    static const std::vector<std::wstring> none, docs = { L".pdf", L".doc", L".docx", L".odt", L".rtf", L".txt", L".md", L".xls", L".xlsx", L".csv", L".ods", L".ppt", L".pptx", L".odp", L".epub" },
        pics = { L".png", L".jpg", L".jpeg", L".gif", L".bmp", L".webp", L".heic", L".tif", L".tiff", L".svg", L".ico", L".raw", L".psd" },
        music = { L".mp3", L".flac", L".wav", L".m4a", L".aac", L".ogg", L".opus", L".wma" }, video = { L".mp4", L".mkv", L".mov", L".avi", L".webm", L".wmv", L".m4v" },
        archives = { L".zip", L".7z", L".rar", L".tar", L".gz", L".xz", L".iso", L".cab" },
        code = { L".c", L".cpp", L".h", L".hpp", L".cs", L".java", L".kt", L".js", L".ts", L".py", L".rs", L".go", L".rb", L".php", L".html", L".css", L".json", L".xml", L".yml", L".yaml", L".sh", L".ps1", L".sql" };
    switch (k) {
    case Kind::Documents: return docs;
    case Kind::Pictures: return pics;
    case Kind::Music: return music;
    case Kind::Videos: return video;
    case Kind::Archives: return archives;
    case Kind::Code: return code;
    default: return none;
    }
}

bool kindMatches(Kind k, const Entry& e) {
    if (k == Kind::Any) return true;
    if (k == Kind::Folders) return e.folder();
    auto& x = extensions(k);
    return !e.folder() && std::find(x.begin(), x.end(), e.extension()) != x.end();
}

static uint64_t since(When w) { // FILETIME ticks; today starts at local midnight
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    uint64_t t = static_cast<uint64_t>(now.dwHighDateTime) << 32 | now.dwLowDateTime, day = 864000000000ull;
    if (w == When::Today) {
        SYSTEMTIME l;
        GetLocalTime(&l);
        return t - ((l.wHour * 3600ull + l.wMinute * 60ull + l.wSecond) * 10000000ull);
    }
    return w == When::Week ? t - 7 * day : w == When::Month ? t - 31 * day : w == When::Year ? t - 366 * day : 0;
}
bool whenMatches(When w, const FILETIME& t) { return w == When::Any || (static_cast<uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime) >= since(w); }

static std::vector<std::wstring> words(const std::wstring& text) {
    std::vector<std::wstring> out;
    std::wstring w;
    for (wchar_t c : lower(text) + L" ") { if (c == L' ') { if (!w.empty()) out.push_back(std::exchange(w, {})); } else w += c; }
    return out;
}

static std::wstring buildSql(const Query& q) {
    auto quoted = [](std::wstring s) { for (size_t i = 0; (i = s.find(L'\'', i)) != std::wstring::npos; i += 2) s.insert(i, 1, L'\''); return s; };
    std::wstring sql = L"SELECT TOP 1000 System.ItemPathDisplay FROM SystemIndex WHERE SCOPE='file:";
    if (!q.everywhere) sql += quoted(q.folder);
    sql += L"'";
    for (auto& w : words(q.text)) {
        std::wstring like, full;
        for (wchar_t c : w) { if (c == L'%' || c == L'_' || c == L'[') like += std::wstring(L"[") + c + L"]"; else like += c; }
        for (wchar_t c : w) if (c != L'"' && c != L'*') full += c;
        sql += L" AND (System.FileName LIKE '%" + quoted(like) + L"%'";
        if (full.size() > 1) sql += L" OR CONTAINS(*, '\"" + quoted(full) + L"*\"')";
        sql += L")";
    }
    if (q.kind == Kind::Folders) sql += L" AND System.ItemType = 'Directory'";
    else if (q.kind != Kind::Any) {
        sql += L" AND (";
        bool first = true;
        for (auto& e : extensions(q.kind)) { sql += (first ? L"" : L" OR ") + std::wstring(L"System.FileExtension = '") + e + L"'"; first = false; }
        sql += L")";
    }
    if (q.when != When::Any) {
        uint64_t t = since(q.when);
        FILETIME f{ static_cast<DWORD>(t), static_cast<DWORD>(t >> 32) };
        SYSTEMTIME s;
        FileTimeToSystemTime(&f, &s);
        sql += format(L" AND System.DateModified >= '%04d-%02d-%02d %02d:%02d:%02d'", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond);
    }
    return sql + L" ORDER BY System.Search.Rank DESC, System.DateModified DESC";
}

static bool isIndexed(const std::wstring& folder) {
    static const CLSID searchManager = { 0x7D096C5F, 0xAC08, 0x4F1F, { 0xBE, 0xB7, 0x5C, 0x22, 0xC5, 0x17, 0xCE, 0x39 } };
    com_ptr<ISearchManager> m;
    com_ptr<ISearchCatalogManager> c;
    com_ptr<ISearchCrawlScopeManager> s;
    BOOL in = FALSE;
    return SUCCEEDED(CoCreateInstance(searchManager, nullptr, CLSCTX_LOCAL_SERVER, __uuidof(ISearchManager), m.put_void())) && SUCCEEDED(m->GetCatalog(L"SystemIndex", c.put())) &&
           SUCCEEDED(c->GetCrawlScopeManager(s.put())) && SUCCEEDED(s->IncludedInCrawlScope((L"file:///" + join(folder, L"")).c_str(), &in)) && in;
}

// Returns the number of results, or -1 when the index cannot answer.
static int queryIndex(const Query& q, const Cancel& cancel, const std::function<void(Entries)>& emit) {
    static const CLSID collator = { 0x9E175B8B, 0xF52A, 0x11D8, { 0xB9, 0xA5, 0x50, 0x50, 0x54, 0x50, 0x30, 0x30 } };
    static const IID iidInitialize = { 0x0c733a8b, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } }, iidSession = { 0x0c733a5d, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } },
                     iidCreate = { 0x0c733a1d, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } }, iidText = { 0x0c733a27, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } },
                     iidRowset = { 0x0c733a7c, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } }, iidAccessor = { 0x0c733a8c, 0x2a1c, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } };
    static const GUID dialect = { 0xc8b521fb, 0x5cf3, 0x11ce, { 0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d } };
    com_ptr<IDBInitialize> db;
    com_ptr<IDBCreateSession> session;
    com_ptr<IDBCreateCommand> creator;
    com_ptr<ICommandText> command;
    com_ptr<IRowset> rows;
    com_ptr<IAccessor> access;
    HRESULT hr = CoCreateInstance(collator, nullptr, CLSCTX_INPROC_SERVER, iidInitialize, db.put_void());
    if (SUCCEEDED(hr)) hr = db->Initialize();
    if (SUCCEEDED(hr)) hr = db->QueryInterface(iidSession, session.put_void());
    if (SUCCEEDED(hr)) hr = session->CreateSession(nullptr, iidCreate, reinterpret_cast<IUnknown**>(creator.put_void()));
    if (SUCCEEDED(hr)) hr = creator->CreateCommand(nullptr, iidText, reinterpret_cast<IUnknown**>(command.put_void()));
    if (SUCCEEDED(hr)) hr = command->SetCommandText(dialect, buildSql(q).c_str());
    if (SUCCEEDED(hr)) hr = command->Execute(nullptr, iidRowset, nullptr, nullptr, reinterpret_cast<IUnknown**>(rows.put_void()));
    if (SUCCEEDED(hr)) hr = rows->QueryInterface(iidAccessor, access.put_void());
    if (FAILED(hr)) { log(L"the Windows index could not be queried: %08X", static_cast<unsigned>(hr)); return -1; }
    struct Row { DBSTATUS status; VARIANT path; } row;
    DBBINDING b{};
    b.iOrdinal = 1;
    b.obStatus = offsetof(Row, status);
    b.obValue = offsetof(Row, path);
    b.dwPart = DBPART_VALUE | DBPART_STATUS;
    b.dwMemOwner = DBMEMOWNER_CLIENTOWNED;
    b.cbMaxLen = sizeof(VARIANT);
    b.wType = DBTYPE_VARIANT;
    HACCESSOR acc;
    if (FAILED(hr = access->CreateAccessor(DBACCESSOR_ROWDATA, 1, &b, sizeof(Row), &acc, nullptr))) { log(L"index accessor: %08X", static_cast<unsigned>(hr)); return -1; }
    int total = 0;
    while (!*cancel) {
        HROW handles[32], *p = handles;
        DBCOUNTITEM got = 0;
        hr = rows->GetNextRows(DB_NULL_HCHAPTER, 0, 32, &got, &p);
        if (FAILED(hr) || !got) break;
        Entries batch;
        for (DBCOUNTITEM i = 0; i < got; ++i) {
            VariantInit(&row.path);
            if (SUCCEEDED(rows->GetData(handles[i], acc, &row)) && row.status == DBSTATUS_S_OK && row.path.vt == VT_BSTR) {
                Entry e; // read from disk, so results that no longer exist are dropped
                if (statEntry(row.path.bstrVal, e)) batch.push_back(std::move(e));
            }
            VariantClear(&row.path);
        }
        rows->ReleaseRows(got, handles, nullptr, nullptr, nullptr);
        total += static_cast<int>(batch.size());
        if (!batch.empty()) emit(std::move(batch));
        if (hr == DB_S_ENDOFROWSET) break;
    }
    access->ReleaseAccessor(acc, nullptr);
    return total;
}

static void scan(const Query& q, const Cancel& cancel, const std::function<void(SearchUpdate)>& send) {
    auto terms = words(q.text);
    std::vector<std::wstring> stack{ q.folder };
    SearchUpdate u;
    u.source = L"Scanning";
    ULONGLONG last = GetTickCount64();
    size_t found = 0;
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // keeps browsing and other apps responsive
    while (!stack.empty() && !*cancel && found < 20000) {
        std::wstring dir = std::move(stack.back());
        stack.pop_back();
        u.at = dir;
        WIN32_FIND_DATAW d;
        HANDLE h = FindFirstFileExW(longPath(join(dir, L"*")).c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (*cancel) break;
            if (!wcscmp(d.cFileName, L".") || !wcscmp(d.cFileName, L"..")) continue;
            ++u.visited;
            Entry e{ d.cFileName, join(dir, d.cFileName), static_cast<uint64_t>(d.nFileSizeHigh) << 32 | d.nFileSizeLow, d.ftLastWriteTime, d.dwFileAttributes };
            std::wstring n = lower(e.name);
            if (std::all_of(terms.begin(), terms.end(), [&](auto& t) { return n.find(t) != std::wstring::npos; }) && kindMatches(q.kind, e) && whenMatches(q.when, e.modified)) { u.found.push_back(e); ++found; }
            // Links are not followed, which also prevents endless loops.
            if (e.folder() && !(e.attributes & FILE_ATTRIBUTE_REPARSE_POINT)) stack.push_back(e.path);
            if (ULONGLONG now = GetTickCount64(); now - last > 120) { last = now; send(u); u.found.clear(); }
        } while (FindNextFileW(h, &d));
        FindClose(h);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    u.finished = true;
    u.at.clear();
    send(u);
}

void search(const Query& q, Cancel cancel, std::function<void(SearchUpdate)> update) {
    background([=] {
        auto send = [&](SearchUpdate u) { if (!*cancel) post([update, cancel, u = std::move(u)] { if (!*cancel) update(u); }); };
        bool indexed = q.everywhere || isIndexed(q.folder);
        if (indexed) {
            int n = queryIndex(q, cancel, [&](Entries e) { SearchUpdate u; u.found = std::move(e); u.source = L"Windows index"; send(std::move(u)); });
            if (*cancel) return;
            // An empty answer for one folder may only mean that it has not been indexed yet.
            if (n > 0 || q.everywhere) { SearchUpdate u; u.finished = true; u.source = n < 0 ? L"The Windows index is not available" : L"Windows index"; send(std::move(u)); return; }
        }
        scan(q, cancel, send);
    });
}

} // namespace vt::files
