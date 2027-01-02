// Activity Monitor: what runs on this PC, what it uses, and a way to end it. One call reads every
// process at once, and nothing is read while the window is minimized.
#include "../ui/appwindow.h"
#include <shlwapi.h>

namespace vt {

using winrt::com_ptr;

namespace {

// The process list of NtQuerySystemInformation, as 64-bit Windows lays it out. Unlike asking each
// process, it also covers the ones that belong to the system.
struct Text16 { USHORT length, room; PWSTR text; };
struct RawProcess {
    ULONG next, threads;
    LARGE_INTEGER privateSet;
    ULONG faults, threadPeak;
    ULONGLONG cycles;
    LARGE_INTEGER created, user, kernel;
    Text16 name;
    LONG priority;
    HANDLE pid, parent;
    ULONG handles, session;
    ULONG_PTR key;
    SIZE_T peakVirtual, virtualSize;
    ULONG pageFaults;
    SIZE_T peakSet, set, quota[4], pagefile, peakPagefile, privatePages;
    LARGE_INTEGER reads, writes, others, readBytes, writeBytes, otherBytes;
};
static_assert(sizeof(RawProcess) == 256);

struct Process {
    DWORD pid = 0;
    uint64_t created = 0, time = 0, memory = 0, io = 0;
    DWORD session = 0;
    std::wstring name;
};
struct Sample { std::vector<Process> all; ULONGLONG at = 0; uint64_t idle = 0, busy = 0; };

Sample take() {
    using Fn = LONG(WINAPI*)(int, void*, ULONG, ULONG*);
    static auto query = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    static std::vector<BYTE> b(1u << 20);
    static std::mutex one;
    std::lock_guard lock(one);
    Sample s;
    ULONG need = 0;
    LONG r = -1;
    for (int i = 0; query && i < 6 && (r = query(5, b.data(), static_cast<ULONG>(b.size()), &need)) != 0; ++i) { if (static_cast<ULONG>(r) != 0xC0000004) break; b.resize(static_cast<size_t>(need) + (256u << 10)); }
    s.at = GetTickCount64();
    FILETIME i, k, u;
    auto q = [](FILETIME f) { return static_cast<uint64_t>(f.dwHighDateTime) << 32 | f.dwLowDateTime; };
    if (GetSystemTimes(&i, &k, &u)) { s.idle = q(i); s.busy = q(k) + q(u); } // kernel time includes idle time
    if (r) return s;
    for (size_t at = 0;;) {
        auto* p = reinterpret_cast<const RawProcess*>(b.data() + at);
        Process x;
        x.pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(p->pid));
        x.created = static_cast<uint64_t>(p->created.QuadPart);
        x.time = static_cast<uint64_t>(p->user.QuadPart + p->kernel.QuadPart);
        x.memory = static_cast<uint64_t>(p->privateSet.QuadPart);
        x.io = static_cast<uint64_t>(p->readBytes.QuadPart + p->writeBytes.QuadPart);
        x.session = p->session;
        x.name = p->name.text ? std::wstring(p->name.text, p->name.length / sizeof(wchar_t)) : L"System";
        if (x.pid) s.all.push_back(std::move(x)); // 0 is what is left over
        if (!p->next) break;
        at += p->next;
    }
    return s;
}

// What an executable calls itself, and its icon.
struct Identity { std::wstring path, title; Pixels icon; };
std::wstring description(const std::wstring& path) {
    DWORD handle, n = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (!n) return {};
    std::vector<BYTE> b(n);
    struct { WORD lang, cp; }* tr = nullptr;
    UINT len = 0;
    wchar_t* text = nullptr;
    if (!GetFileVersionInfoW(path.c_str(), 0, n, b.data()) || !VerQueryValueW(b.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) || !len) return {};
    if (!VerQueryValueW(b.data(), format(L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->lang, tr->cp).c_str(), reinterpret_cast<void**>(&text), &len) || len < 2) return {};
    return text;
}

std::wstring bytes(double v, bool rate = false) {
    const wchar_t* unit = L"B";
    for (auto* u : { L"KB", L"MB", L"GB", L"TB" }) { if (v < 1000 && unit[0] != L'B') break; if (v < 1000 && !rate && unit[0] == L'B') break; v /= 1024; unit = u; if (v < 1000) break; }
    return format(v < 10 && unit[0] != L'K' ? L"%.1f %s" : L"%.0f %s", v, unit) + (rate ? L"/s" : L"");
}

enum class By { Name, Cpu, Memory, Disk, Pid };

} // namespace

class ActivityWindow;
static ActivityWindow* g_activity;

class ActivityWindow : public AppWindow {
public:
    static constexpr float kTop = 50, kHead = 30, kRow = 30, kFoot = 128;
    struct Row { std::wstring key, title; std::vector<std::pair<DWORD, uint64_t>> ids; float cpu = 0; uint64_t memory = 0; double disk = 0; bool mine = false; };
    Sample last;
    std::map<std::pair<DWORD, uint64_t>, std::pair<float, double>> rates; // cpu share and disk bytes for each second
    std::vector<Row> rows;
    std::map<std::wstring, Identity> who;      // by image name, or by pid and name where the path is not known yet
    std::map<DWORD, std::pair<uint64_t, std::wstring>> paths;
    std::set<std::wstring> asked;
    std::vector<float> cpuPast, memoryPast, diskPast;
    float cpu = 0;
    double disk = 0;
    MEMORYSTATUSEX mem{ sizeof mem };
    By by = By::Cpu;
    bool down = true, together = true, sampling = false;
    std::wstring selected, notice;
    EditState query;
    Scroller scroll;
    Timer timer, noticeTimer;
    RectF list;
    DWORD session = 0;

    void open() {
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        openFrame(L"Activity Monitor", L"Activity", 860, 640, 560, 380);
        titleHeight = kTop;
        sample();
        timer.start(400, [this] { sample(); timer.start(1500, [this] { sample(); }, true, 200); }, false);
    }
    void arguments(const std::wstring&, bool) override {}
    void say(const std::wstring& s) { notice = s; noticeTimer.start(7000, [this] { notice.clear(); invalidate(); }, false); invalidate(); }

    // ---- Reading -----------------------------------------------------------------------

    void sample() {
        if (sampling || (hwnd && IsIconic(hwnd))) return;
        sampling = true;
        background([] { auto s = std::make_shared<Sample>(take()); post([s] { if (g_activity) g_activity->sampled(*s); }); });
    }
    void sampled(Sample& s) {
        sampling = false;
        double seconds = last.at ? std::max(.05, (s.at - last.at) / 1000.0) : 0;
        static const double cores = std::max(1u, static_cast<unsigned>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));
        std::map<std::pair<DWORD, uint64_t>, const Process*> old;
        for (auto& p : last.all) old[{ p.pid, p.created }] = &p;
        rates.clear();
        disk = 0;
        for (auto& p : s.all) {
            auto it = old.find({ p.pid, p.created });
            if (it == old.end() || !seconds) continue;
            auto less = [](uint64_t a, uint64_t b) { return a > b ? static_cast<double>(a - b) : 0.0; };
            float c = static_cast<float>(std::min(1.0, less(p.time, it->second->time) / 1e7 / seconds / cores));
            double d = less(p.io, it->second->io) / seconds;
            rates[{ p.pid, p.created }] = { c, d };
            disk += d;
        }
        if (last.busy && s.busy > last.busy) cpu = std::clamp(1 - static_cast<float>(s.idle - last.idle) / static_cast<float>(s.busy - last.busy), 0.f, 1.f);
        GlobalMemoryStatusEx(&mem);
        auto keep = [](std::vector<float>& h, float v) { h.push_back(v); if (h.size() > 60) h.erase(h.begin()); };
        if (seconds) { keep(cpuPast, cpu); keep(memoryPast, mem.dwMemoryLoad / 100.f); keep(diskPast, static_cast<float>(disk)); }
        last = std::move(s);
        std::set<DWORD> alive;
        for (auto& p : last.all) alive.insert(p.pid);
        for (auto it = paths.begin(); it != paths.end();) it = alive.count(it->first) ? std::next(it) : paths.erase(it);
        build();
    }
    const std::wstring& pathOf(const Process& p) {
        auto& e = paths[p.pid];
        if (e.first == p.created) return e.second;
        e = { p.created, L"" };
        Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid));
        wchar_t b[1024];
        DWORD n = 1024;
        if (h && QueryFullProcessImageNameW(h.get(), 0, b, &n)) e.second.assign(b, n);
        return e.second;
    }
    const Identity* identity(const std::wstring& path) {
        auto it = who.find(path);
        if (it != who.end()) return &it->second;
        if (path.empty() || !asked.insert(path).second) return nullptr;
        background([path, size = px(20)] {
            Identity i{ path, description(path), nullptr };
            com_ptr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, __uuidof(IShellItem), item.put_void()))) i.icon = shellImage(item.get(), size, static_cast<SIIGBF>(SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK));
            post([i] { if (g_activity) { g_activity->who[i.path] = i; g_activity->renameSoon(); } });
        }, true);
        return nullptr;
    }
    Timer renaming;
    void renameSoon() { if (!renaming.running()) renaming.start(80, [this] { build(); }, false); }

    void build() {
        std::map<std::wstring, size_t> at;
        std::vector<Row> next;
        auto want = lower(query.text);
        for (auto& p : last.all) {
            auto& path = pathOf(p);
            auto* id = identity(path);
            std::wstring title = id && !id->title.empty() ? id->title : p.name;
            bool host = !_wcsicmp(p.name.c_str(), L"svchost.exe");
            if (host) title = L"Windows service host";
            std::wstring key = together ? L"g:" + lower(path.empty() ? p.name : path) : L"p:" + std::to_wstring(p.pid) + L":" + std::to_wstring(p.created);
            if (!want.empty() && lower(title).find(want) == std::wstring::npos && lower(p.name).find(want) == std::wstring::npos && std::to_wstring(p.pid) != want) continue;
            auto [it, fresh] = at.try_emplace(key, next.size());
            if (fresh) { next.push_back({ key, title }); next.back().mine = p.session == session; }
            auto& r = next[it->second];
            r.ids.push_back({ p.pid, p.created });
            r.memory += p.memory;
            if (auto k = rates.find({ p.pid, p.created }); k != rates.end()) { r.cpu += k->second.first; r.disk += k->second.second; }
        }
        auto cmp = [&](const Row& a, const Row& b) {
            auto sign = [](auto x, auto y) { return x < y ? -1 : x > y ? 1 : 0; };
            int c = by == By::Cpu ? sign(std::round(a.cpu * 1000), std::round(b.cpu * 1000)) : by == By::Memory ? sign(a.memory, b.memory) : by == By::Disk ? sign(std::round(a.disk / 1024), std::round(b.disk / 1024)) : by == By::Pid ? sign(a.ids[0].first, b.ids[0].first) : 0;
            if (c) return (c < 0) != down;
            if (by != By::Name && a.memory != b.memory) return a.memory > b.memory; // quiet ones keep a steady order
            int n = StrCmpLogicalW(a.title.c_str(), b.title.c_str());
            return by == By::Name ? (n < 0) != down && n : n < 0;
        };
        std::stable_sort(next.begin(), next.end(), cmp);
        rows = std::move(next);
        if (!selected.empty() && !chosen()) selected.clear();
        invalidate();
    }
    const Row* chosen() const { for (auto& r : rows) if (r.key == selected) return &r; return nullptr; }
    void sortBy(By b) { if (by == b) down = !down; else { by = b; down = b != By::Name && b != By::Pid; } scroll.set(0); build(); }

    // ---- Ending ------------------------------------------------------------------------

    void quit() {
        auto* r = chosen();
        if (!r) return;
        auto row = *r; // the list changes while the question is open
        if (std::any_of(row.ids.begin(), row.ids.end(), [](auto& i) { return i.first == GetCurrentProcessId(); })) { PostMessageW(hwnd, WM_CLOSE, 0, 0); return; }
        for (auto& [pid, made] : row.ids) {
            Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
            BOOL vital = FALSE;
            if (pid == 4 || (h && IsProcessCritical(h.get(), &vital) && vital)) { say(L"Windows needs “" + row.title + L"” and would stop at once without it."); return; }
        }
        std::set<DWORD> ids;
        for (auto& i : row.ids) ids.insert(i.first);
        struct Find { std::set<DWORD>* ids; std::vector<HWND> windows; } f{ &ids, {} };
        EnumWindows([](HWND h, LPARAM p) -> BOOL { auto& k = *reinterpret_cast<Find*>(p); DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (k.ids->count(pid) && IsWindowVisible(h) && !GetWindow(h, GW_OWNER) && GetWindowTextLengthW(h)) k.windows.push_back(h); return TRUE; }, reinterpret_cast<LPARAM>(&f));
        TASKDIALOGCONFIG c{ sizeof c };
        TASKDIALOG_BUTTON b[] = { { 100, L"Quit" }, { 101, L"Force Quit" } };
        auto title = L"Quit “" + row.title + L"”?";
        std::wstring text = f.windows.empty() ? L"It has no window that could ask you to save. Anything it has not saved is lost." : L"Quit closes its windows, and it can still ask you to save. Force Quit ends it at once, and anything that is not saved is lost.";
        if (row.ids.size() > 1) text += format(L"\n\nThis is about %zu processes.", row.ids.size());
        c.hwndParent = hwnd; c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW; c.pszWindowTitle = L" "; c.pszMainInstruction = title.c_str(); c.pszContent = text.c_str();
        c.cButtons = f.windows.empty() ? 1 : 2; c.pButtons = f.windows.empty() ? b + 1 : b; c.dwCommonButtons = TDCBF_CANCEL_BUTTON; c.nDefaultButton = IDCANCEL;
        int hit = IDCANCEL;
        TaskDialogIndirect(&c, &hit, nullptr, nullptr);
        if (hit == 100) for (auto h : f.windows) PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0);
        if (hit != 101) return;
        size_t refused = 0;
        for (auto& [pid, made] : row.ids) {
            Handle h(OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
            FILETIME t[4];
            if (!h) { if (GetLastError() == ERROR_ACCESS_DENIED) ++refused; continue; }
            if (!GetProcessTimes(h.get(), &t[0], &t[1], &t[2], &t[3]) || (static_cast<uint64_t>(t[0].dwHighDateTime) << 32 | t[0].dwLowDateTime) != made) continue; // the number belongs to another process by now
            if (!TerminateProcess(h.get(), 1)) ++refused;
        }
        if (refused) say(L"“" + row.title + L"” belongs to Windows or runs as administrator. Windows Task Manager can end it: see the menu at the top.");
        timer.start(300, [this] { sample(); timer.start(1500, [this] { sample(); }, true, 200); }, false);
    }

    // ---- Painting ----------------------------------------------------------------------

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = client();
        page(ui, r);
        RectF top = r.takeTop(kTop);
        ui.windowButtons(top.l + 18, top.t + 19, true, true);
        top.l += 90; top.r -= 12;
        auto& more = ui.button("more", top.takeRight(32, 4).inset(0, 9), "more", L"", [this] {
            RECT k = toScreen(Window::find("more")->r);
            showMenu({ { L"Group by App", "", [this] { together = !together; selected.clear(); build(); }, true, together }, MenuItem::separator(), { L"Show in Files", "folder", [this] { reveal(); }, chosen() != nullptr }, { L"Open Windows Task Manager", "window", [] { openUri(L"taskmgr.exe"); } } }, { k.left, k.bottom + px(3) }, false, hwnd, ring);
        }, { .iconSize = 17 });
        more.name = more.tip = L"More";
        ui.edit("search", top.takeRight(std::min(220.f, top.w() * .45f), 8).inset(0, 10), L"Search", query, L"Search", [this] { scroll.set(0); build(); }, "search");
        auto& q = ui.button("quit", top.takeRight(70, 8).inset(0, 11), "", L"Quit…", [this] { quit(); }, { .filled = true, .text = 12.5f });
        q.enabled = chosen() != nullptr; q.tip = L"End the chosen app (Del)";
        ui.label(L"Activity Monitor", top, { 14, 650 });
        paintFoot(ui, r.takeBottom(kFoot));
        r = r.inset(10, 0);
        RectF h = r.takeTop(kHead).inset(10, 0);
        auto col = [&](RectF b, const wchar_t* name, By s, Align a) {
            bool on = by == s;
            ui.text(std::wstring(name) + (on ? down ? L"  ↓" : L"  ↑" : L""), b, on ? t.text : t.dim, { 11.5f, on ? 600 : 500, a });
            Control c;
            c.id = "sort" + std::to_string(static_cast<int>(s)); c.r = b; c.name = std::wstring(L"Sort by ") + name; c.click = [this, s] { sortBy(s); };
            if (ui.focused(c.id)) ui.focusRing(b.inset(0, 4), 5);
            ui.add(std::move(c));
        };
        const float w[] = { 70, 90, 90, 84 };
        col(h.takeRight(w[0]), together ? L"Count" : L"PID", By::Pid, Align::End);
        col(h.takeRight(w[1]), L"Disk", By::Disk, Align::End);
        col(h.takeRight(w[2]), L"Memory", By::Memory, Align::End);
        col(h.takeRight(w[3]), L"CPU", By::Cpu, Align::End);
        col(h, L"Name", By::Name, Align::Start);
        ui.divider(RectF::xywh(r.l, r.t - 1, r.w(), 1));
        list = r;
        scroll.view = r.h(); scroll.extent = rows.size() * kRow;
        scroll.step(*this);
        if (rows.empty()) ui.label(query.text.empty() ? L"" : L"Nothing with that name is running", r, { .size = 13.5f, .align = Align::Center }, t.dim);
        ui.clip(r);
        size_t first = controls().size();
        for (size_t i = static_cast<size_t>(scroll.pos / kRow); i < rows.size(); ++i) {
            auto& x = rows[i];
            RectF b = RectF::xywh(r.l, r.t + i * kRow - scroll.pos, r.w() - 6, kRow).inset(0, 1);
            if (b.t > r.b) break;
            bool on = x.key == selected;
            std::string id = "row:" + narrow(x.key);
            if (on) ui.fillRound(b, 6, t.accent); else if (i % 2) ui.fillRound(b, 6, alpha(t.fill, .5f));
            if (ui.focused(id)) ui.focusRing(b.inset(1), 6);
            Color fg = on ? t.onAccent : t.text, dim = on ? alpha(fg, .85f) : t.dim;
            RectF in = { b.l + 10, b.t, b.r - 4, b.b };
            TextStyle num{ .size = 12.5f, .align = Align::End, .numeric = true };
            ui.text(together ? (x.ids.size() > 1 ? std::to_wstring(x.ids.size()) : L"") : std::to_wstring(x.ids[0].first), in.takeRight(w[0]), dim, num);
            ui.text(x.disk < 1024 ? L"–" : bytes(x.disk, true), in.takeRight(w[1]), dim, num);
            ui.text(bytes(static_cast<double>(x.memory)), in.takeRight(w[2]), fg, num);
            ui.text(format(L"%.1f%%", x.cpu * 100), in.takeRight(w[3]), x.cpu > .25f && !on ? t.warn : fg, num);
            RectF ic = in.takeLeft(20, 10);
            auto p = paths.find(x.ids[0].first);
            auto it = p == paths.end() ? who.end() : who.find(p->second.second);
            ic = RectF::xywh(ic.l, b.cy() - 9, 18, 18);
            if (it != who.end() && it->second.icon) ui.image(it->second.icon, ic); else ui.icon("window", ic, dim);
            ui.text(x.title, in, fg, { 13, 450 });
            Control c;
            c.id = id; c.r = b; c.role = Role::ListItem; c.name = x.title; c.selected = on; c.value = format(L"CPU %.1f%%, memory ", x.cpu * 100) + bytes(static_cast<double>(x.memory));
            c.click = [this, key = x.key] { selected = key; invalidate(); };
            c.doubleClick = [this, key = x.key] { selected = key; quit(); };
            c.context = [this, key = x.key](POINT at) { selected = key; invalidate(); showMenu({ { L"Quit…", "close", [this] { quit(); }, true, false, L"Del" }, { L"Show in Files", "folder", [this] { reveal(); } } }, at, false, hwnd, false); };
            ui.add(std::move(c));
        }
        ui.unclip();
        clipControls(first, r);
        scroll.bar(ui, { r.l, r.t + 2, r.r + 10, r.b - 2 }, "listbar");
    }
    void reveal() {
        auto* r = chosen();
        if (!r) return;
        auto it = paths.find(r->ids[0].first);
        if (it == paths.end() || it->second.second.empty()) say(L"Windows does not tell where this runs from.");
        else openUri(moduleFolder() + L"\\VitrineFiles.exe", L"\"" + it->second.second + L"\"");
    }
    void paintFoot(Ui& ui, RectF r) {
        auto& t = theme();
        ui.fill(RectF::xywh(r.l, r.t, r.w(), 1), t.stroke);
        r = r.inset(14, 12);
        if (!notice.empty()) ui.label(notice, r.takeBottom(20, 2), { 12, 500 });
        float w = (r.w() - 24) / 3;
        auto box = [&](const wchar_t* name, const std::wstring& big, const std::wstring& small, const std::vector<float>& past, float most, Color c) {
            RectF b = r.takeLeft(w, 12);
            Rows::sheet(ui, b);
            RectF in = b.inset(12, 9), head = in.takeTop(18, 4);
            ui.label(big, head.takeRight(100), { .size = 13, .weight = 600, .align = Align::End, .numeric = true });
            ui.label(name, head, { 12.5f, 550 });
            ui.label(small, in.takeBottom(15, 3), { .size = 11, .numeric = true }, t.dim);
            std::vector<D2D1_POINT_2F> line;
            for (size_t i = 0; i < past.size(); ++i) line.push_back({ in.r - (past.size() - 1 - i) * in.w() / 59, in.b - 1 - std::clamp(past[i] / most, 0.f, 1.f) * (in.h() - 2) });
            ui.clip(in);
            if (line.size() > 1) ui.polyline(line, c, 1.6f, &in);
            ui.unclip();
        };
        size_t n = last.all.size();
        box(L"CPU", format(L"%.0f%%", cpu * 100), format(L"%zu processes", n), cpuPast, 1, t.accent);
        box(L"Memory", format(L"%lu%%", mem.dwMemoryLoad), bytes(static_cast<double>(mem.ullTotalPhys - mem.ullAvailPhys)) + L" of " + bytes(static_cast<double>(mem.ullTotalPhys)), memoryPast, 1, t.good);
        float most = 1 << 20;
        for (float v : diskPast) most = std::max(most, v * 1.15f);
        box(L"Disk and other transfers", bytes(disk, true), L"The line is scaled to its highest point", diskPast, most, t.warn);
    }

    // ---- Input -------------------------------------------------------------------------

    void onWheel(float n, float, float) override { scroll.wheel(*this, n * kRow * 3); }
    bool onKey(int vk, bool ctrl, bool, bool) override {
        if (ctrl && vk == 'F') { Window::setFocus("search", false); return true; }
        if (focus == "search") { if (vk == VK_ESCAPE) { query.set(L""); focus.clear(); editing = nullptr; build(); return true; } if (vk != VK_DOWN) return false; }
        if (vk == VK_DELETE) { quit(); return true; }
        if ((vk == VK_DOWN || vk == VK_UP || vk == VK_HOME || vk == VK_END) && !rows.empty()) {
            int i = -1, n = static_cast<int>(rows.size());
            for (int k = 0; k < n; ++k) if (rows[static_cast<size_t>(k)].key == selected) i = k;
            i = vk == VK_HOME ? 0 : vk == VK_END ? n - 1 : std::clamp(i + (vk == VK_DOWN ? 1 : -1), 0, n - 1);
            selected = rows[static_cast<size_t>(i)].key;
            scroll.reveal(i * kRow, (i + 1) * kRow);
            editing = nullptr;
            paintNow();
            Window::setFocus("row:" + narrow(selected));
            return true;
        }
        return false;
    }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override { if (m == WM_SIZE && w != SIZE_MINIMIZED) post([this] { sample(); }); return frame(m, w, l); }
};

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    return runApp(L"Vitrine.Activity", L"Activity Monitor", line, [] { auto w = std::make_unique<ActivityWindow>(); g_activity = w.get(); w->open(); return w; });
}
