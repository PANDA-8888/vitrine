#include "appwindow.h"

namespace vt {

using winrt::com_ptr;
static constexpr wchar_t kPlaces[] = L"Software\\Vitrine\\Windows";

// ---- Scrolling -------------------------------------------------------------------------

void Scroller::step(Window& w) {
    to = std::clamp(to, 0.f, limit());
    if (pos == to && !glide.moving) return;
    glide.value = pos;
    if (glide.step(to, 300)) w.nextFrame();
    pos = glide.value;
}

void Scroller::bar(Ui& ui, const RectF& r, const std::string& id) {
    if (extent <= view + 1) return;
    auto& t = theme();
    float h = std::max(32.f, r.h() * view / extent), y = r.t + (r.h() - h) * pos / limit();
    bool on = ui.hot(id) || ui.pressed(id);
    ui.fillRound(RectF::xywh(r.r - (on ? 9.f : 7.f), y, on ? 7.f : 4.f, h), 3.5f, on ? t.dim : t.fillPress);
    Control c;
    c.id = id; c.r = { r.r - 12, r.t, r.r, r.b }; c.focusable = false; c.name = L"Scroll";
    c.drag = [this, r, h, w = &ui.win](float, float y2, int phase) { if (phase == 1) { set((y2 - r.t - h / 2) / std::max(1.f, r.h() - h) * limit()); w->invalidate(); } };
    ui.add(std::move(c));
}

// ---- Rows ------------------------------------------------------------------------------

void Rows::sheet(Ui& ui, const RectF& r, float radius) {
    auto& t = theme();
    ui.fillRound(r, radius, t.highContrast ? t.surface : t.dark ? rgb(0xFFFFFF, .055f) : rgb(0xFFFFFF));
    ui.strokeRound(r, radius, t.highContrast ? t.stroke : alpha(t.stroke, .7f));
}
RectF Rows::row(float height) {
    RectF r = left.takeTop(height).inset(14, 0);
    if (!first) ui.fill(RectF::xywh(r.l, r.t, r.w(), 1), alpha(theme().stroke, .8f));
    first = false;
    return r;
}
void Rows::value(const std::wstring& name, const std::wstring& v, float height) {
    RectF r = row(height);
    ui.label(name, r.takeLeft(std::min(190.f, r.w() * .4f)), { 13, 450 });
    ui.label(v, r, { .size = 13, .align = Align::End }, theme().dim);
}
static void words(Ui& ui, RectF r, const std::wstring& title, const std::wstring& detail) {
    if (detail.empty()) { ui.text(title, r, theme().text, { 13, 450 }); return; }
    r = r.inset(0, 9);
    ui.text(title, r.takeTop(18), theme().text, { 13, 450 });
    ui.text(detail, r, theme().dim, { .size = 11.5f });
}
void Rows::toggle(const std::string& id, const std::wstring& title, const std::wstring& detail, bool on, std::function<void()> click) {
    RectF r = row(detail.empty() ? 46.f : 54.f);
    words(ui, { r.l, r.t, r.r - 56, r.b }, title, detail);
    ui.toggle(id, { r.r - 60, r.t, r.r, r.b }, title, on, std::move(click)).r = r;
}
void Rows::slider(const std::string& id, const std::wstring& title, float v, float lo, float hi, const std::wstring& shown, std::function<void(float)> change, std::function<void(float)> done) {
    RectF r = row(46);
    ui.label(shown, r.takeRight(58), { .size = 13, .align = Align::End, .numeric = true }, theme().dim);
    ui.slider(id, r.takeRight(std::min(220.f, r.w() * .5f)), title, v, lo, hi, std::move(change), std::move(done));
    ui.label(title, r, { 13, 450 });
}
void Rows::choice(const std::string& id, const std::wstring& title, const std::string& current, const std::vector<std::pair<std::string, std::wstring>>& options, std::function<void(const std::string&)> set) {
    RectF r = row(46);
    float w = std::min(r.w() - 110, options.size() * 88.f);
    ui.segments(id, RectF::xywh(r.r - w, r.cy() - 13, w, 26), options, current, std::move(set));
    ui.label(title, { r.l, r.t, r.r - w - 8, r.b }, { 13, 450 });
}
void Rows::pick(const std::string& id, const std::wstring& title, const std::wstring& current, std::function<std::vector<MenuItem>()> items) {
    RectF r = row(46);
    float w = std::min(Gfx::get().measure(current, { 12.5f, 500 }) + 44, r.w() - 120);
    RectF b = RectF::xywh(r.r - w, r.cy() - 13, w, 26);
    auto* win = &ui.win;
    auto& c = ui.button(id, b, "", L"", [win, id, items] {
        auto* at = win->find(id);
        if (!at) return;
        RECT s = win->toScreen(at->r);
        showMenu(items(), { s.left, s.bottom + win->px(4) }, false, win->hwnd, win->ring);
    }, { .filled = true });
    c.name = title; c.value = current;
    ui.text(current, { b.l + 10, b.t, b.r - 24, b.b }, theme().text, { 12.5f, 500 });
    ui.icon("chevron", RectF::xywh(b.r - 21, b.cy() - 7, 14, 14), theme().dim, 2);
    ui.label(title, { r.l, r.t, b.l - 8, r.b }, { 13, 450 });
}
void Rows::action(const std::string& id, const std::wstring& title, const std::wstring& detail, const std::wstring& label, std::function<void()> click) {
    RectF r = row(detail.empty() ? 46.f : 54.f);
    float w = Gfx::get().measure(label, { 12, 500 }) + 26;
    auto& c = ui.button(id, RectF::xywh(r.r - w, r.cy() - 13, w, 26), "", label, std::move(click), { .filled = true, .text = 12 });
    c.name = label + L" " + title;
    words(ui, { r.l, r.t, r.r - w - 10, r.b }, title, detail);
}
void Rows::link(const std::string& id, const std::string& icon, const std::wstring& title, std::function<void()> click) {
    RectF r = row(42), all = { r.l - 10, r.t + 3, r.r + 10, r.b - 3 };
    if (ui.hot(id)) ui.fillRound(all, 7, theme().fill);
    if (ui.focused(id)) ui.focusRing(all, 7);
    if (!icon.empty()) { RectF i = r.takeLeft(18, 11); ui.icon(icon, RectF::xywh(i.l, i.cy() - 9, 18, 18), theme().dim); }
    ui.icon("forward", RectF::xywh(r.r - 14, r.cy() - 7, 14, 14), theme().dim, 2);
    ui.text(title, { r.l, r.t, r.r - 20, r.b }, theme().text, { 13, 450 });
    Control c;
    c.id = id; c.r = all; c.name = title; c.click = std::move(click);
    ui.add(std::move(c));
}

// ---- Window ----------------------------------------------------------------------------

void AppWindow::openFrame(const std::wstring& title, const std::wstring& name, float w, float h, float minW, float minH) {
    name_ = name; minW_ = minW; minH_ = minH;
    POINT p;
    GetCursorPos(&p);
    HMONITOR m = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    RECT area = monitorRect(m, true), last{};
    float k = monitorScale(m);
    DWORD saved[3]{}, n = sizeof saved; // width and height in dips, and whether it filled the screen
    if (RegGetValueW(HKEY_CURRENT_USER, kPlaces, name.c_str(), RRF_RT_REG_BINARY, nullptr, saved, &n) == ERROR_SUCCESS && n == sizeof saved && saved[0] < 20000 && saved[1] < 20000) { w = std::max(minW, static_cast<float>(saved[0])); h = std::max(minH, static_cast<float>(saved[1])); }
    int W = std::min<int>(static_cast<int>(w * k), area.right - area.left - 20), H = std::min<int>(static_cast<int>(h * k), area.bottom - area.top - 20);
    last.left = (area.left + area.right - W) / 2; last.top = (area.top + area.bottom - H) / 2;
    create({ .title = title, .style = WS_OVERLAPPEDWINDOW, .exStyle = 0 }, { last.left, last.top, last.left + W, last.top + H });
    onThemeChanged();
    DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof round);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    addGlass(Glass::Kind::Frosted, 0, { -40, -40, 1, 1 });
    onSize();
    full_ = saved[2] == 1;
}

void AppWindow::appear() {
    paintNow();
    ShowWindow(hwnd, full_ ? SW_SHOWMAXIMIZED : SW_SHOW);
    SetForegroundWindow(hwnd);
}
void AppWindow::front() { if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE); SetForegroundWindow(hwnd); }

void AppWindow::onSize() {
    if (!glass) return;
    RectF c = client(); // the glass rim and shadow lie outside the window; DWM draws the frame
    glass->setRect({ -3 * scale, -3 * scale, (c.r + 3) * scale, (c.b + 3) * scale }, false);
}
void AppWindow::onThemeChanged() { BOOL dark = theme().dark; DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark); }

std::optional<LRESULT> AppWindow::frame(UINT m, WPARAM w, LPARAM l) {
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
        return y < titleHeight && !c ? HTCAPTION : HTCLIENT;
    }
    case WM_NCMOUSEMOVE: if (w == HTMAXBUTTON) { if (hover != "maximize") { hover = "maximize"; invalidate(); } } else if (hover == "maximize") { hover.clear(); invalidate(); } return {};
    case WM_NCMOUSELEAVE: if (hover == "maximize") { hover.clear(); invalidate(); } return {};
    case WM_NCLBUTTONDOWN: if (w == HTMAXBUTTON) return 0; return {};
    case WM_NCLBUTTONUP: if (w == HTMAXBUTTON) { PostMessageW(hwnd, WM_SYSCOMMAND, IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE, 0); return 0; } return {};
    case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = { px(minW_), px(minH_) }; return 0;
    case WM_SETTINGCHANGE:
        if (w == SPI_SETDESKWALLPAPER) Glass::refreshStill();
        else if (w == SPI_SETHIGHCONTRAST || w == SPI_SETCLIENTAREAANIMATION || (l && !wcscmp(reinterpret_cast<const wchar_t*>(l), L"ImmersiveColorSet"))) refreshTheme();
        return {};
    case WM_COPYDATA: {
        auto* d = reinterpret_cast<COPYDATASTRUCT*>(l);
        if (d->dwData != 2 || d->cbData > 65536 || d->cbData % sizeof(wchar_t)) return FALSE;
        std::wstring a(static_cast<const wchar_t*>(d->lpData), d->cbData / sizeof(wchar_t));
        post([this, a] { arguments(a, true); front(); });
        return TRUE;
    }
    case WM_CLOSE: {
        if (!mayClose()) return 0;
        WINDOWPLACEMENT p{ sizeof p };
        if (!name_.empty() && GetWindowPlacement(hwnd, &p)) {
            RECT& r = p.rcNormalPosition;
            bool full = IsZoomed(hwnd) || (IsIconic(hwnd) && (p.flags & WPF_RESTORETOMAXIMIZED));
            DWORD v[3] = { static_cast<DWORD>((r.right - r.left) / scale), static_cast<DWORD>((r.bottom - r.top) / scale), full ? 1u : 0u };
            RegSetKeyValueW(HKEY_CURRENT_USER, kPlaces, name_.c_str(), REG_BINARY, v, sizeof v);
        }
        PostQuitMessage(0);
        return 0;
    }
    }
    return {};
}

void AppWindow::page(Ui& ui, const RectF& r) {
    auto& t = theme();
    ui.fill(r, alpha(t.dark ? t.surface : rgb(0xF6F6F8), t.highContrast || t.reducedTransparency ? 1 : .95f));
    if (r.l > 1) ui.fill(RectF::xywh(r.l, r.t, 1, r.h()), t.stroke);
}

bool AppWindow::sideItem(Ui& ui, RectF& nav, const std::string& id, const std::string& icon, const std::wstring& title, uint32_t colour, bool on, std::function<void()> click) {
    auto& t = theme();
    RectF b = nav.takeTop(30, 2);
    if (on) ui.fillRound(b, 7, t.accent); else if (ui.hot(id)) ui.fillRound(b, 7, t.fill);
    RectF in = b.inset(8, 0), tile = RectF::xywh(in.l, b.cy() - 10.5f, 21, 21);
    if (t.highContrast) ui.icon(icon, tile.inset(2), on ? t.onAccent : t.text);
    else { ui.squircle(tile, mix(rgb(colour), rgb(0xFFFFFF), .18f), rgb(colour)); ui.icon(icon, tile.inset(3.8f), rgb(0xFFFFFF), 2.2f); }
    in.l += 30;
    ui.text(title, in, on ? t.onAccent : t.text, { 13, 450 });
    if (ui.focused(id)) ui.focusRing(b, 7);
    Control c;
    c.id = id; c.r = b; c.role = Role::Tab; c.name = title; c.selected = on; c.click = std::move(click);
    ui.add(std::move(c));
    return on;
}

void AppWindow::clipControls(size_t from, const RectF& r) {
    auto& all = const_cast<std::vector<Control>&>(controls());
    for (size_t i = from; i < all.size(); ++i) { all[i].r.t = std::clamp(all[i].r.t, r.t, r.b); all[i].r.b = std::clamp(all[i].r.b, r.t, r.b); }
}

// ---- Helpers ---------------------------------------------------------------------------

std::vector<std::wstring> splitArguments(const std::wstring& line) {
    int n = 0;
    LPWSTR* v = CommandLineToArgvW((L"x " + line).c_str(), &n);
    std::vector<std::wstring> out;
    for (int i = 1; v && i < n; ++i) if (*v[i]) {
        out.push_back(v[i]);
        if (out.back().back() == L'"') out.back().back() = L'\\'; // "C:\" is read as C:"
    }
    if (v) LocalFree(v);
    return out;
}

bool ask(HWND owner, const std::wstring& title, const std::wstring& text, const std::wstring& yes, bool danger) {
    TASKDIALOGCONFIG c{ sizeof c };
    TASKDIALOG_BUTTON b[] = { { 100, yes.c_str() } };
    c.hwndParent = owner;
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    c.pszWindowTitle = L" ";
    c.pszMainInstruction = title.c_str();
    c.pszContent = text.c_str();
    c.cButtons = 1;
    c.pButtons = b;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.nDefaultButton = danger ? IDCANCEL : 100;
    int hit = 0;
    if (SUCCEEDED(TaskDialogIndirect(&c, &hit, nullptr, nullptr))) return hit == 100;
    return MessageBoxW(owner, (title + L"\n\n" + text).c_str(), L" ", MB_OKCANCEL | (danger ? MB_DEFBUTTON2 : 0)) == IDOK;
}

std::wstring pickFile(HWND owner, bool save, const std::vector<std::pair<std::wstring, std::wstring>>& types, const std::wstring& name, const std::wstring& folder, const wchar_t* extension) {
    com_ptr<IFileDialog> d;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileDialog), d.put_void()))) return {};
    std::vector<COMDLG_FILTERSPEC> f;
    for (auto& [n, p] : types) f.push_back({ n.c_str(), p.c_str() });
    d->SetFileTypes(static_cast<UINT>(f.size()), f.data());
    if (extension) d->SetDefaultExtension(extension);
    if (!name.empty()) d->SetFileName(name.c_str());
    com_ptr<IShellItem> item;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, __uuidof(IShellItem), item.put_void()))) d->SetFolder(item.get());
    item = nullptr;
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(d->Show(owner)) && SUCCEEDED(d->GetResult(item.put())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) out = p;
    CoTaskMemFree(p);
    return out;
}

void openUri(const std::wstring& target, const std::wstring& args) {
    AllowSetForegroundWindow(ASFW_ANY);
    auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL));
    if (r <= 32) log(L"could not open %s: %d", target.c_str(), static_cast<int>(r));
}

// ---- Process ---------------------------------------------------------------------------

static LONG WINAPI appCrashed(EXCEPTION_POINTERS* e) {
    log(L"crash %08X at %p (module base %p)", static_cast<unsigned>(e->ExceptionRecord->ExceptionCode), e->ExceptionRecord->ExceptionAddress, GetModuleHandleW(nullptr));
    return EXCEPTION_CONTINUE_SEARCH; // Windows writes its own report too
}

int runApp(const wchar_t* id, const wchar_t* title, const wchar_t* line, const std::function<std::unique_ptr<AppWindow>()>& make) {
    std::wstring args;
    for (auto& a : splitArguments(line)) { // names without a folder mean this process's folder, which a running one does not know
        wchar_t full[2048];
        bool file = a[0] != L'-' && a.find(L':') == std::wstring::npos && GetFileAttributesW(a.c_str()) != INVALID_FILE_ATTRIBUTES && GetFullPathNameW(a.c_str(), 2048, full, nullptr);
        args += (args.empty() ? L"\"" : L" \"") + (file ? std::wstring(full) : a) + (a.back() == L'\\' ? L"\\\"" : L"\"");
    }
    Handle mutex(CreateMutexW(nullptr, TRUE, (std::wstring(L"Local\\") + id).c_str()));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        static std::wstring wanted = id; // titles change with what is open, so a property marks the window
        HWND other = nullptr;
        for (int i = 0; i < 40 && !other; ++i) {
            EnumWindows([](HWND h, LPARAM p) -> BOOL { if (GetPropW(h, wanted.c_str())) { *reinterpret_cast<HWND*>(p) = h; return FALSE; } return TRUE; }, reinterpret_cast<LPARAM>(&other));
            if (!other) Sleep(50);
        }
        DWORD pid = 0;
        DWORD_PTR r = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        COPYDATASTRUCT d{ 2, static_cast<DWORD>(args.size() * sizeof(wchar_t)), args.data() };
        if (other && SendMessageTimeoutW(other, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&d), SMTO_ABORTIFHUNG, 5000, &r)) return 0;
    }
    SetUnhandledExceptionFilter(appCrashed);
    winrt::check_hresult(OleInitialize(nullptr));
    SetCurrentProcessExplicitAppUserModelID(id);
    initUiThread();
    try {
        Settings::get().load();
        theme().refresh();
        Gfx::get().init();
        auto w = make();
        SetPropW(w->hwnd, id, w->hwnd);
        w->arguments(args, false);
        w->appear();
        MSG m;
        while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    } catch (const winrt::hresult_error& e) {
        log(L"%s failed: %08X %s", title, static_cast<unsigned>(e.code()), e.message().c_str());
        MessageBoxW(nullptr, (std::wstring(title) + L" could not start.\n\n" + std::wstring(e.message())).c_str(), title, MB_OK | MB_ICONERROR);
        TerminateProcess(GetCurrentProcess(), 1);
    }
    TerminateProcess(GetCurrentProcess(), 0); // faster and safer than static destructors that touch COM
    return 0;
}

} // namespace vt
