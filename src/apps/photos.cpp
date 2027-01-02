// Photos: a grid of the pictures in a folder, and a viewer that has the next picture ready.
#include "../ui/appwindow.h"
#include "../ui/defaults.h"
#include <atomic>

namespace vt {

using winrt::com_ptr;

namespace {

struct Picture { std::wstring path; uint64_t stamp = 0, size = 0; bool online = true; };

std::wstring leafOf(const std::wstring& p) { return p.substr(p.find_last_of(L'\\') + 1); }
std::wstring parentOf(const std::wstring& p) { auto at = p.find_last_of(L'\\'); return at == 2 ? p.substr(0, 3) : p.substr(0, at); }
bool shows(const std::wstring& name) {
    auto dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    auto e = lower(name.substr(dot));
    return defaults::imageFile(e) || e == L".gif" || e == L".dng" || e == L".jxr" || e == L".avif" || e == L".cr2" || e == L".nef" || e == L".arw";
}
Picture entry(const std::wstring& folder, const WIN32_FIND_DATAW& f) {
    Picture p;
    p.path = folder + (folder.back() == L'\\' ? L"" : L"\\") + f.cFileName;
    p.stamp = static_cast<uint64_t>(f.ftLastWriteTime.dwHighDateTime) << 32 | f.ftLastWriteTime.dwLowDateTime;
    p.size = static_cast<uint64_t>(f.nFileSizeHigh) << 32 | f.nFileSizeLow;
    p.online = !(f.dwFileAttributes & (FILE_ATTRIBUTE_OFFLINE | 0x00400000 /* recall on data access */));
    return p;
}

// Decodes a whole picture the right way up. Runs on a worker.
struct Decoded { Pixels px; int w = 0, h = 0; std::wstring error; };
Decoded decodeFile(const std::wstring& path) {
    Decoded out;
    auto* f = Gfx::get().wic();
    com_ptr<IWICBitmapDecoder> d;
    com_ptr<IWICBitmapFrameDecode> frame;
    HRESULT hr = f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, d.put());
    if (SUCCEEDED(hr)) hr = d->GetFrame(0, frame.put());
    if (FAILED(hr)) { out.error = hr == WINCODEC_ERR_COMPONENTNOTFOUND ? L"Windows has no codec for this kind of picture. Some are free in the Microsoft Store." : L"This picture could not be opened. " + errorText(hr); return out; }
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (!w || !h) { out.error = L"This picture is empty."; return out; }
    int turn = 1;
    com_ptr<IWICMetadataQueryReader> q;
    GUID kind{};
    d->GetContainerFormat(&kind);
    if (kind != GUID_ContainerFormatHeif && SUCCEEDED(frame->GetMetadataQueryReader(q.put()))) { // the HEIF codec turns pictures itself
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(q->GetMetadataByName(L"System.Photo.Orientation", &v)) && v.vt == VT_UI2) turn = v.uiVal;
        PropVariantClear(&v);
    }
    com_ptr<IWICBitmapSource> src = frame;
    double most = 60e6, s = std::min({ 1.0, std::sqrt(most / (static_cast<double>(w) * h)), 16000.0 / std::max(w, h) }); // keeps one picture under 240 MB
    com_ptr<IWICBitmapScaler> sc;
    if (s < 1 && SUCCEEDED(f->CreateBitmapScaler(sc.put())) && SUCCEEDED(sc->Initialize(frame.get(), std::max(1u, static_cast<UINT>(w * s)), std::max(1u, static_cast<UINT>(h * s)), WICBitmapInterpolationModeFant))) src = sc;
    com_ptr<IWICFormatConverter> conv;
    if (FAILED(hr = f->CreateFormatConverter(conv.put())) || FAILED(hr = conv->Initialize(src.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) { out.error = L"This picture could not be read. " + errorText(hr); return out; }
    UINT pw = 0, ph = 0;
    conv->GetSize(&pw, &ph);
    auto im = std::make_shared<lens::Image>();
    im->w = static_cast<int>(pw); im->h = static_cast<int>(ph);
    im->px.resize(static_cast<size_t>(pw) * ph);
    const UINT strip = 256; // in strips, because one call is limited to 4 GB and slow codecs then need less memory
    for (UINT y = 0; y < ph; y += strip) {
        WICRect r{ 0, static_cast<INT>(y), static_cast<INT>(pw), static_cast<INT>(std::min(strip, ph - y)) };
        if (FAILED(hr = conv->CopyPixels(&r, pw * 4, static_cast<UINT>(pw * 4 * r.Height), reinterpret_cast<BYTE*>(im->px.data() + static_cast<size_t>(y) * pw)))) { if (!y) { out.error = L"This picture could not be read. " + errorText(hr); return out; } break; } // a damaged file still shows its first part
    }
    if (turn > 1 && turn <= 8) {
        auto t = std::make_shared<lens::Image>();
        bool side = turn >= 5;
        t->w = side ? im->h : im->w; t->h = side ? im->w : im->h;
        t->px.resize(im->px.size());
        for (int y = 0; y < t->h; ++y) for (int x = 0; x < t->w; ++x) {
            int a = x, b = y;
            switch (turn) {
            case 2: a = im->w - 1 - x; break;
            case 3: a = im->w - 1 - x; b = im->h - 1 - y; break;
            case 4: b = im->h - 1 - y; break;
            case 5: a = y; b = x; break;
            case 6: a = y; b = im->h - 1 - x; break;
            case 7: a = im->w - 1 - y; b = im->h - 1 - x; break;
            case 8: a = im->w - 1 - y; b = x; break;
            }
            t->px[static_cast<size_t>(y) * t->w + x] = im->px[static_cast<size_t>(b) * im->w + a];
        }
        im = t;
        if (side) std::swap(w, h);
    }
    out.px = im; out.w = static_cast<int>(w); out.h = static_cast<int>(h);
    return out;
}

// The average of the pixels that each new one covers.
Pixels shrink(const Pixels& p, int most) {
    if (!p || std::max(p->w, p->h) <= most) return p;
    double k = static_cast<double>(std::max(p->w, p->h)) / most;
    auto out = std::make_shared<lens::Image>();
    out->w = std::max(1, static_cast<int>(p->w / k)); out->h = std::max(1, static_cast<int>(p->h / k));
    out->px.resize(static_cast<size_t>(out->w) * out->h);
    for (int y = 0; y < out->h; ++y) for (int x = 0; x < out->w; ++x) {
        int x0 = static_cast<int>(x * k), y0 = static_cast<int>(y * k), x1 = std::clamp(static_cast<int>((x + 1) * k), x0 + 1, p->w), y1 = std::clamp(static_cast<int>((y + 1) * k), y0 + 1, p->h);
        uint64_t s[4]{}, n = static_cast<uint64_t>(x1 - x0) * static_cast<uint64_t>(y1 - y0);
        for (int b = y0; b < y1; ++b) for (int a = x0; a < x1; ++a) { uint32_t v = p->px[static_cast<size_t>(b) * p->w + a]; for (int c = 0; c < 4; ++c) s[c] += v >> (8 * c) & 255; }
        uint32_t v = 0;
        for (int c = 0; c < 4; ++c) v |= static_cast<uint32_t>(s[c] / n) << (8 * c);
        out->px[static_cast<size_t>(y) * out->w + x] = v;
    }
    return out;
}

} // namespace

class PhotosWindow;
static PhotosWindow* g_photos;

class PhotosWindow : public AppWindow {
public:
    static constexpr float kTop = 48, kCell = 168;
    std::wstring root;               // the folder of the grid
    std::vector<Picture> all, around;  // in the grid, and next to the open picture
    bool loading = false, viewing = false, full = false;
    size_t current = 0;
    std::shared_ptr<std::atomic<bool>> stopScan;
    Scroller scroll;
    std::map<std::wstring, Pixels> thumbs;
    std::set<std::wstring> asked;
    std::map<std::wstring, std::shared_ptr<Decoded>> ready; // the open picture and its neighbours
    std::set<std::wstring> decoding;
    com_ptr<ID2D1Bitmap1> bitmap;    // of `bitmapOf`
    const lens::Image* bitmapOf = nullptr;
    float zoom = 0, zoomTo = 0;      // 0 fits the window, otherwise screen pixels for each picture pixel
    float cx = .5f, cy = .5f;        // the point of the picture in the middle of the view
    float pinX = 0, pinY = 0;
    Glide glide;
    int quarter = 0;                 // turned by hand, in quarters
    RectF view;
    WINDOWPLACEMENT before{ sizeof before };
    std::wstring notice;
    Timer noticeTimer;

    void open() {
        openFrame(L"Photos", L"Photos", 1020, 700, 420, 320);
        titleHeight = kTop;
        DragAcceptFiles(hwnd, TRUE);
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, KF_FLAG_DONT_VERIFY, nullptr, &p))) root = p;
        CoTaskMemFree(p);
        redraw_ = Gfx::get().redraw.add([this] { bitmap = nullptr; bitmapOf = nullptr; });
    }
    winrt::event_token redraw_{};
    void arguments(const std::wstring& line, bool running) override {
        for (auto& a : splitArguments(line)) {
            DWORD at = GetFileAttributesW(a.c_str());
            if (at == INVALID_FILE_ATTRIBUTES) { say(L"“" + leafOf(a) + L"” could not be found."); continue; }
            if (at & FILE_ATTRIBUTE_DIRECTORY) { root = a; viewing = false; scan(); return; }
            openFile(a);
            return;
        }
        if (!running) scan();
    }
    void say(const std::wstring& s) { notice = s; noticeTimer.start(6000, [this] { notice.clear(); invalidate(); }, false); invalidate(); }

    // ---- Grid --------------------------------------------------------------------------

    void scan() {
        if (stopScan) *stopScan = true;
        stopScan = std::make_shared<std::atomic<bool>>(false);
        all.clear(); thumbs.clear(); asked.clear();
        scroll.set(0);
        loading = true;
        SetWindowTextW(hwnd, (leafOf(root) + L" - Photos").c_str());
        background([root = root, stop = stopScan] {
            std::vector<std::wstring> todo = { root };
            std::vector<Picture> found;
            ULONGLONG last = GetTickCount64();
            auto give = [&](bool end) { post([stop, found, end] { if (!*stop && g_photos) g_photos->scanned(found, end); }); found.clear(); last = GetTickCount64(); };
            size_t total = 0;
            while (!todo.empty() && !*stop && total < 50000) {
                auto folder = todo.back();
                todo.pop_back();
                WIN32_FIND_DATAW f;
                HANDLE h = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
                if (h == INVALID_HANDLE_VALUE) continue;
                do {
                    if (f.cFileName[0] == L'.' || (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
                    if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (!(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || (f.dwReserved0 & 0xFFFF0FFF) == IO_REPARSE_TAG_CLOUD) todo.push_back(folder + L"\\" + f.cFileName); }
                    else if (shows(f.cFileName)) { found.push_back(entry(folder, f)); ++total; }
                } while (!*stop && FindNextFileW(h, &f));
                FindClose(h);
                if (!found.empty() && GetTickCount64() - last > 250) give(false);
            }
            give(true);
        });
        invalidate();
    }
    void scanned(const std::vector<Picture>& more, bool end) {
        all.insert(all.end(), more.begin(), more.end());
        std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.stamp > b.stamp; });
        loading = !end;
        invalidate();
    }
    Pixels thumb(const Picture& p, int size) {
        auto it = thumbs.find(p.path);
        if (it != thumbs.end()) return it->second;
        if (thumbs.size() > 500) { thumbs.clear(); asked.clear(); } // keeps memory bounded
        if (!asked.insert(p.path).second) return nullptr;
        background([path = p.path, online = p.online, size] {
            com_ptr<IShellItem> i;
            Pixels px;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItem), i.put_void()))) px = shellImage(i.get(), size, static_cast<SIIGBF>(SIIGBF_THUMBNAILONLY | (online ? 0 : SIIGBF_INCACHEONLY)));
            if (!px && online) px = shrink(decodeFile(path).px, size); // Windows can be set to show icons only
            post([path, px] { if (g_photos && px) { g_photos->thumbs[path] = px; g_photos->invalidate(); } });
        }, true);
        return nullptr;
    }
    void pickRoot() {
        com_ptr<IFileDialog> d;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileDialog), d.put_void()))) return;
        FILEOPENDIALOGOPTIONS o;
        d->GetOptions(&o);
        d->SetOptions(o | FOS_PICKFOLDERS);
        com_ptr<IShellItem> item;
        PWSTR p = nullptr;
        if (SUCCEEDED(d->Show(hwnd)) && SUCCEEDED(d->GetResult(item.put())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) { root = p; viewing = false; scan(); }
        CoTaskMemFree(p);
    }

    // ---- Viewer ------------------------------------------------------------------------

    const Picture* picture() const { return viewing && current < around.size() ? &around[current] : nullptr; }
    void openFile(const std::wstring& path) { // with the pictures of its folder before and after it
        wchar_t longer[2048];
        std::wstring p = GetLongPathNameW(path.c_str(), longer, 2048) ? longer : path, folder = parentOf(p);
        around.clear();
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h != INVALID_HANDLE_VALUE) {
            do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (shows(f.cFileName) || !_wcsicmp(f.cFileName, leafOf(p).c_str()))) around.push_back(entry(folder, f)); while (FindNextFileW(h, &f));
            FindClose(h);
        }
        std::sort(around.begin(), around.end(), [](auto& a, auto& b) { return StrCmpLogicalW(a.path.c_str(), b.path.c_str()) < 0; });
        size_t at = 0;
        for (size_t i = 0; i < around.size(); ++i) if (!_wcsicmp(around[i].path.c_str(), p.c_str())) at = i;
        if (around.empty()) return;
        go(at);
    }
    void go(size_t i) {
        viewing = true;
        current = i;
        zoom = zoomTo = 0; cx = cy = .5f; glide = {}; quarter = 0;
        SetWindowTextW(hwnd, (leafOf(around[i].path) + L" - Photos").c_str());
        std::set<std::wstring> keep;
        for (int d : { 0, 1, -1 }) { auto k = static_cast<long long>(i) + d; if (k >= 0 && k < static_cast<long long>(around.size())) keep.insert(around[static_cast<size_t>(k)].path); }
        for (auto it = ready.begin(); it != ready.end();) it = keep.count(it->first) ? std::next(it) : ready.erase(it);
        want(around[i].path);
        invalidate();
    }
    void want(const std::wstring& path) {
        if (ready.count(path) || !decoding.insert(path).second) return;
        background([path] {
            auto d = std::make_shared<Decoded>(decodeFile(path));
            post([path, d] { if (g_photos) g_photos->decoded(path, d); });
        });
    }
    void decoded(const std::wstring& path, std::shared_ptr<Decoded> d) {
        decoding.erase(path);
        auto* p = picture();
        bool mine = p && p->path == path, beside = false;
        for (size_t i = current ? current - 1 : 0; viewing && i < around.size() && i <= current + 1; ++i) beside |= around[i].path == path;
        if (!beside) return;
        ready[path] = d;
        if (mine) invalidate();
        if (p && ready.count(p->path)) { // now the ones next to it, if they are on this PC
            if (current + 1 < around.size() && around[current + 1].online) want(around[current + 1].path);
            if (current && around[current - 1].online) want(around[current - 1].path);
        }
    }
    void step(int d) { if (!viewing || around.empty()) return; auto n = static_cast<long long>(around.size()); go(static_cast<size_t>((static_cast<long long>(current) + d + n) % n)); }
    void back() { if (full) fullscreen(); if (!viewing) return; viewing = false; ready.clear(); bitmap = nullptr; bitmapOf = nullptr; if (all.empty() && !loading) scan(); SetWindowTextW(hwnd, (leafOf(root) + L" - Photos").c_str()); invalidate(); }
    std::shared_ptr<Decoded> shown() const { auto* p = picture(); if (!p) return nullptr; auto it = ready.find(p->path); return it == ready.end() ? nullptr : it->second; }
    float fit(const Decoded& d) const { float w = static_cast<float>(quarter % 2 ? d.h : d.w), h = static_cast<float>(quarter % 2 ? d.w : d.h); return std::min({ view.w() * scale / w, view.h() * scale / h, 1.f * std::max(1.f, scale) }); }
    void zoomBy(float factor, float x, float y) { // keeps what is under the pointer where it is
        auto d = shown();
        if (!d || !d->px) return;
        float f = fit(*d), now = zoomTo ? zoomTo : f, next = std::clamp(now * factor, f, std::max(f, 32.f));
        if (!zoom) zoom = f;
        zoomTo = next;
        pinX = x - view.cx(); pinY = y - view.cy();
        invalidate();
    }
    void zoomSet(float z) { auto d = shown(); if (!d) return; float f = fit(*d), now = zoomTo ? zoomTo : f; zoomBy((z ? z : f) / now, view.cx(), view.cy()); }
    void setZoom(const Decoded& d, float z) {
        float f = fit(d), old = zoom ? zoom : f, w = static_cast<float>(quarter % 2 ? d.h : d.w), h = static_cast<float>(quarter % 2 ? d.w : d.h);
        cx += pinX * scale / w * (1 / old - 1 / z); cy += pinY * scale / h * (1 / old - 1 / z);
        zoom = z;
    }
    void settle(const Decoded& d) { // the picture does not leave the view
        float z = zoom ? zoom : fit(d), w = static_cast<float>(quarter % 2 ? d.h : d.w) * z, h = static_cast<float>(quarter % 2 ? d.w : d.h) * z, vw = view.w() * scale, vh = view.h() * scale;
        cx = w <= vw ? .5f : std::clamp(cx, vw / 2 / w, 1 - vw / 2 / w);
        cy = h <= vh ? .5f : std::clamp(cy, vh / 2 / h, 1 - vh / 2 / h);
    }

    void recycle() {
        auto* p = picture();
        if (!p) return;
        std::wstring from = p->path + L'\0';
        SHFILEOPSTRUCTW op{ hwnd, FO_DELETE, from.c_str(), nullptr, FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING };
        int r = SHFileOperationW(&op);
        if (GetFileAttributesW(p->path.c_str()) != INVALID_FILE_ATTRIBUTES) { if (r && !op.fAnyOperationsAborted) say(L"The picture could not be moved to the Recycle Bin."); return; }
        auto gone = p->path;
        ready.erase(gone);
        all.erase(std::remove_if(all.begin(), all.end(), [&](auto& x) { return !_wcsicmp(x.path.c_str(), gone.c_str()); }), all.end());
        around.erase(around.begin() + static_cast<std::ptrdiff_t>(current));
        if (around.empty()) back(); else go(std::min(current, around.size() - 1));
        say(L"Moved to the Recycle Bin.");
    }
    void copy() { // the file for programs that take files, and the picture for the others
        auto* p = picture();
        auto d = shown();
        if (!p || !OpenClipboard(hwnd)) return;
        EmptyClipboard();
        size_t n = sizeof(DROPFILES) + (p->path.size() + 2) * sizeof(wchar_t);
        if (HGLOBAL g = GlobalAlloc(GHND, n)) { auto* f = static_cast<DROPFILES*>(GlobalLock(g)); f->pFiles = sizeof(DROPFILES); f->fWide = TRUE; memcpy(f + 1, p->path.c_str(), p->path.size() * sizeof(wchar_t)); GlobalUnlock(g); if (!SetClipboardData(CF_HDROP, g)) GlobalFree(g); }
        if (d && d->px) if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + d->px->px.size() * 4)) {
            auto* b = static_cast<BITMAPINFOHEADER*>(GlobalLock(g));
            *b = { sizeof *b, d->px->w, d->px->h, 1, 32, BI_RGB };
            auto* out = reinterpret_cast<uint32_t*>(b + 1);
            for (int y = 0; y < d->px->h; ++y) memcpy(out + static_cast<size_t>(d->px->h - 1 - y) * d->px->w, d->px->px.data() + static_cast<size_t>(y) * d->px->w, static_cast<size_t>(d->px->w) * 4);
            GlobalUnlock(g);
            if (!SetClipboardData(CF_DIB, g)) GlobalFree(g);
        }
        CloseClipboard();
        say(L"Copied.");
    }
    void wallpaper() {
        auto* p = picture();
        com_ptr<IDesktopWallpaper> w;
        HRESULT hr = CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), w.put_void());
        if (p && SUCCEEDED(hr)) hr = w->SetWallpaper(nullptr, p->path.c_str());
        say(SUCCEEDED(hr) ? L"This is your wallpaper now." : L"Windows did not accept this picture as wallpaper.");
    }
    void openWith() { if (auto* p = picture()) { OPENASINFO i{ p->path.c_str(), nullptr, OAIF_EXEC | OAIF_HIDE_REGISTRATION }; SHOpenWithDialog(hwnd, &i); } }
    void fullscreen() {
        full = !full;
        DWORD s = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE));
        if (full) {
            before.length = sizeof before;
            GetWindowPlacement(hwnd, &before);
            RECT m = monitorRect(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), false);
            SetWindowLongW(hwnd, GWL_STYLE, static_cast<LONG>((s & ~WS_OVERLAPPEDWINDOW) | WS_POPUP));
            SetWindowPos(hwnd, HWND_TOP, m.left, m.top, m.right - m.left, m.bottom - m.top, SWP_FRAMECHANGED);
        } else {
            SetWindowLongW(hwnd, GWL_STYLE, static_cast<LONG>((s & ~WS_POPUP) | WS_OVERLAPPEDWINDOW));
            SetWindowPlacement(hwnd, &before);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        }
        zoom = zoomTo = 0;
        invalidate();
    }
    bool mayClose() override { if (full) fullscreen(); return true; }

    // ---- Painting ----------------------------------------------------------------------

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = client();
        if (full) { ui.fill(r, rgb(0x000000)); view = r; paintPicture(ui); return; }
        page(ui, r);
        RectF top = r.takeTop(kTop);
        ui.fill(RectF::xywh(0, top.b - 1, top.w(), 1), t.stroke);
        ui.windowButtons(top.l + 18, top.t + 18, true, true);
        top.l += 88; top.r -= 12;
        auto tool = [&](const std::string& id, const char* icon, const wchar_t* name, std::function<void()> f) { auto& c = ui.button(id, top.takeRight(32, 2).inset(0, 8), icon, L"", std::move(f), { .iconSize = 17 }); c.name = c.tip = name; };
        if (viewing) { paintViewer(ui, top, r, tool); return; }
        tool("refresh", "restart", L"Look again", [this] { scan(); });
        tool("folder", "folder", L"Choose a folder", [this] { pickRoot(); });
        ui.label(leafOf(root), top.takeTop(28).offset(0, 3), { 14, 650 });
        ui.label(!notice.empty() ? notice : loading ? L"Looking for pictures…" : format(all.size() == 1 ? L"%zu picture" : L"%zu pictures", all.size()), top.offset(0, -4), { 11.5f }, t.dim);
        paintGrid(ui, r);
    }
    void paintGrid(Ui& ui, RectF r) {
        auto& t = theme();
        if (all.empty()) { if (!loading) { ui.label(L"There are no pictures in this folder", { r.l, r.t, r.r, r.b - 40 }, { .size = 15, .weight = 550, .align = Align::Center }); ui.button("choose", RectF::xywh(r.cx() - 75, r.cy() + 6, 150, 30), "", L"Choose a Folder…", [this] { pickRoot(); }, { .filled = true }); } return; }
        r = r.inset(10, 0);
        int cols = std::max(1, static_cast<int>(std::ceil(r.w() / (kCell * 1.15f))));
        float cell = r.w() / cols;
        scroll.view = r.h(); scroll.extent = std::ceil(static_cast<float>(all.size()) / cols) * cell + 16;
        scroll.step(*this);
        ui.clip(r);
        size_t first = controls().size();
        for (size_t i = static_cast<size_t>(std::max(0.f, (scroll.pos - 8) / cell)) * cols; i < all.size(); ++i) {
            RectF b = RectF::xywh(r.l + (i % cols) * cell, r.t + 8 + static_cast<float>(i / cols) * cell - scroll.pos, cell, cell).inset(4);
            if (b.t > r.b) break;
            std::string id = "picture" + std::to_string(i);
            ui.fillRound(b, 8, t.fill);
            if (auto p = thumb(all[i], px(kCell) * 5 / 4)) ui.image(p, b, 1, 8, true); else ui.icon("picture", b.inset(cell * .36f), t.dim, 1.2f);
            if (ui.hot(id)) ui.strokeRound(b.inset(1), 8, t.accent, 2);
            if (ui.focused(id)) ui.focusRing(b.inset(2), 7);
            Control c;
            c.id = id; c.r = b; c.role = Role::ListItem; c.name = leafOf(all[i].path);
            c.click = [this, path = all[i].path] { around = all; for (size_t k = 0; k < around.size(); ++k) if (around[k].path == path) { go(k); break; } focus.clear(); };
            ui.add(std::move(c));
        }
        ui.unclip();
        clipControls(first, r);
        scroll.bar(ui, { r.l, r.t + 2, r.r + 10, r.b - 2 }, "gridbar");
    }
    void paintViewer(Ui& ui, RectF top, RectF r, const std::function<void(const std::string&, const char*, const wchar_t*, std::function<void()>)>& tool) {
        auto& t = theme();
        auto* p = picture();
        auto& b = ui.button("library", top.takeLeft(32, 8).inset(0, 8), "grid", L"", [this] { back(); }, { .iconSize = 17 });
        b.name = b.tip = L"All pictures";
        tool("more", "more", L"More", [this] { RECT k = toScreen(Window::find("more")->r); moreMenu({ k.left, k.bottom + px(3) }); });
        tool("delete", "trash", L"Move to the Recycle Bin (Del)", [this] { recycle(); });
        tool("turn", "restart", L"Turn (Ctrl+R)", [this] { turn(); });
        tool("zoomin", "plus", L"Zoom in", [this] { zoomBy(1.5f, view.cx(), view.cy()); });
        tool("zoomout", "minus", L"Zoom out", [this] { zoomBy(1 / 1.5f, view.cx(), view.cy()); });
        auto d = shown();
        std::wstring info = !notice.empty() ? notice : format(L"%zu of %zu", current + 1, around.size());
        if (notice.empty() && d && d->px) info += format(L"   ·   %d × %d   ·   %.0f%%", d->w, d->h, (zoom ? zoom : fit(*d)) * 100);
        ui.label(leafOf(p->path), top.takeTop(28).offset(0, 3), { 13.5f, 600 });
        ui.label(info, top.offset(0, -4), { .size = 11.5f, .numeric = true }, t.dim);
        view = r;
        paintPicture(ui);
    }
    void paintPicture(Ui& ui) {
        auto& t = theme();
        auto d = shown();
        if (d && !d->px) ui.label(d->error, view.inset(40), { .size = 14, .align = Align::Center, .wrap = true }, full ? rgb(0xFFFFFF) : t.dim);
        else if (d) {
            if (zoomTo && zoom != zoomTo) { // the zoom moves evenly when it is a power
                glide.value = std::log(zoom);
                bool more = glide.step(std::log(zoomTo), 220);
                setZoom(*d, more ? std::exp(glide.value) : zoomTo);
                if (more) nextFrame();
            }
            if (zoomTo && zoomTo <= fit(*d) * 1.0001f && zoom == zoomTo) zoom = zoomTo = 0;
            settle(*d);
            if (bitmapOf != d->px.get()) {
                bitmap = nullptr;
                auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                if (SUCCEEDED(ui.dc->CreateBitmap(D2D1::SizeU(d->px->w, d->px->h), d->px->px.data(), d->px->w * 4, &props, bitmap.put()))) bitmapOf = d->px.get();
            }
            if (bitmap) {
                float z = (zoom ? zoom : fit(*d)) / scale, w = (quarter % 2 ? d->h : d->w) * z, h = (quarter % 2 ? d->w : d->h) * z;
                RectF a = RectF::xywh(view.cx() - cx * w, view.cy() - cy * h, w, h);
                ui.clip(view);
                D2D1_MATRIX_3X2_F old;
                ui.dc->GetTransform(&old);
                D2D1_RECT_F in = quarter % 2 ? D2D1::RectF(a.cx() - h / 2, a.cy() - w / 2, a.cx() + h / 2, a.cy() + w / 2) : a.d2d();
                ui.dc->SetTransform(D2D1::Matrix3x2F::Rotation(quarter * 90.f, { a.cx(), a.cy() }) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
                float shownAt = z * scale * d->w / d->px->w;
                ui.dc->DrawBitmap(bitmap.get(), &in, 1, shownAt > 3 ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR : shownAt < 1 ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC : D2D1_INTERPOLATION_MODE_LINEAR);
                ui.dc->SetTransform(old);
                ui.unclip();
            }
        } else if (auto it = thumbs.find(around[current].path); it != thumbs.end()) ui.image(it->second, view); // the small picture until the large one is there
        Control c;
        c.id = "image"; c.r = view; c.name = leafOf(around[current].path); c.focusable = false; c.value = d && d->px ? format(L"%d by %d", d->w, d->h) : L"";
        c.doubleClick = [this] { if (auto k = shown(); !k || !k->px) return; zoomSet(zoom ? 0 : 1.f * std::max(1.f, fit(*shown()) * 2)); };
        c.drag = [this](float x, float y, int phase) {
            auto k = shown();
            if (!k || !k->px) return;
            if (phase == 0) { grabX = x; grabY = y; return; }
            if (phase != 1 || !zoom) return;
            zoomTo = zoom;
            cx -= (x - grabX) * scale / ((quarter % 2 ? k->h : k->w) * zoom); cy -= (y - grabY) * scale / ((quarter % 2 ? k->w : k->h) * zoom);
            grabX = x; grabY = y;
            invalidate();
        };
        c.context = [this](POINT p) { moreMenu(p); };
        ui.add(std::move(c));
        if (around.size() < 2) return;
        for (bool next : { false, true }) {
            std::string id = next ? "nextpicture" : "previouspicture";
            RectF b = RectF::xywh(next ? view.r - 58 : view.l + 18, view.cy() - 20, 40, 40);
            float on = ui.ease("arrow:" + id, pointer && (pointerX - b.cx()) * (pointerX - b.cx()) < 150.f * 150.f ? 1.f : ui.focused(id) ? 1.f : 0.f, 200);
            if (on > .01f) { ui.circle(b.cx(), b.cy(), 20, rgb(0x000000, (ui.hot(id) ? .62f : .42f) * on)); ui.icon(next ? "forward" : "back", b.inset(10), rgb(0xFFFFFF, on), 2.2f); }
            if (ui.focused(id)) ui.focusRing(b, 20);
            Control k;
            k.id = id; k.r = b; k.name = next ? L"Next picture" : L"Previous picture"; k.click = [this, next] { step(next ? 1 : -1); };
            ui.add(std::move(k));
        }
    }
    float grabX = 0, grabY = 0, pointerX = 0;
    bool pointer = false;
    void turn() { quarter = (quarter + 1) % 4; zoom = zoomTo = 0; invalidate(); }
    void moreMenu(POINT p) {
        showMenu({ { L"Copy", "copy", [this] { copy(); }, true, false, L"Ctrl+C" }, { L"Show in Files", "folder", [this] { if (auto* k = picture()) openUri(moduleFolder() + L"\\VitrineFiles.exe", L"\"" + k->path + L"\""); } }, { L"Open With…", "", [this] { openWith(); } }, { L"Set as Wallpaper", "desktop", [this] { wallpaper(); } }, MenuItem::separator(),
                   { L"Actual Size", "", [this] { zoomSet(1); }, true, false, L"Ctrl+1" }, { L"Fit to Window", "", [this] { zoomSet(0); }, true, false, L"Ctrl+0" }, { L"Full Screen", "maximize", [this] { fullscreen(); }, true, full, L"F11" } }, p, false, hwnd, ring);
    }

    // ---- Input -------------------------------------------------------------------------

    void onPointer(float x, float) override { pointerX = x; pointer = true; if (viewing) invalidate(); }
    void onLeave() override { pointer = false; if (viewing) invalidate(); }
    void onSize() override { AppWindow::onSize(); if (viewing && zoom && !full) invalidate(); }
    void onDrop(const std::vector<std::wstring>& files) override { if (!files.empty()) arguments(L"\"" + files[0] + L"\"", true); front(); }
    void onWheel(float n, float x, float y) override { if (viewing) zoomBy(std::pow(1.25f, n), x, y); else scroll.wheel(*this, n * 160); }
    bool onKey(int vk, bool ctrl, bool, bool alt) override {
        if (vk == VK_F5 && !viewing) { scan(); return true; }
        if (!viewing || alt) return false;
        if (ctrl) switch (vk) {
        case 'C': copy(); return true;
        case 'R': turn(); return true;
        case '0': zoomSet(0); return true;
        case '1': zoomSet(1); return true;
        case VK_OEM_PLUS: case VK_ADD: zoomBy(1.25f, view.cx(), view.cy()); return true;
        case VK_OEM_MINUS: case VK_SUBTRACT: zoomBy(.8f, view.cx(), view.cy()); return true;
        default: return false;
        }
        switch (vk) {
        case VK_LEFT: case VK_PRIOR: step(-1); return true;
        case VK_RIGHT: case VK_NEXT: step(1); return true;
        case VK_HOME: go(0); return true;
        case VK_END: go(around.size() - 1); return true;
        case VK_ESCAPE: if (full) fullscreen(); else back(); return true;
        case VK_BACK: back(); return true;
        case VK_DELETE: recycle(); return true;
        case VK_F11: fullscreen(); return true;
        case VK_SPACE: if (!ring || focus.empty()) { step(1); return true; } return false;
        }
        return false;
    }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        if (full && (m == WM_NCCALCSIZE || m == WM_NCHITTEST)) return m == WM_NCHITTEST ? HTCLIENT : 0;
        if (m == WM_XBUTTONUP) { step(GET_XBUTTON_WPARAM(w) == XBUTTON1 ? -1 : 1); return TRUE; }
        return frame(m, w, l);
    }
};

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    return runApp(L"Vitrine.Photos", L"Photos", line, [] { auto w = std::make_unique<PhotosWindow>(); g_photos = w.get(); w->open(); return w; });
}
