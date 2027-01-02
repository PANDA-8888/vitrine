// Settings: the things people change often, set right here, and a search that also reaches every page
// of Windows' own Settings. What a page shows is read on a worker, so the window never waits.
#include "../ui/appwindow.h"
#include "../ui/defaults.h"
#include "system.h"

namespace vt {

using winrt::com_ptr;

namespace {

struct Page { const char* id; const char* icon; const wchar_t* title; uint32_t colour; };
constexpr Page kPages[] = {
    { "network", "wifi", L"Network", 0x0A78FF }, { "bluetooth", "bluetooth", L"Bluetooth", 0x0A78FF },
    { "display", "desktop", L"Displays", 0x0A84FF }, { "sound", "volume", L"Sound", 0xFF375F }, { "appearance", "moon", L"Appearance", 0x1C1C1E }, { "input", "search", L"Mouse & Keyboard", 0x8E8E93 }, { "power", "bolt", L"Power", 0x34C759 },
    { "apps", "grid", L"Apps", 0x5E5CE6 }, { "defaults", "check", L"Default Apps", 0xFF9F0A }, { "storage", "drive", L"Storage", 0x8E8E93 },
    { "windows", "windows", L"More from Windows", 0x0078D4 }, { "about", "info", L"About", 0x8E8E93 },
};

// Places that search finds: on a page of ours, or in Windows' own Settings.
struct Place { const wchar_t* title; const wchar_t* words; const char* page; const wchar_t* uri; };
constexpr Place kPlaces[] = {
    { L"Wi-Fi on or off", L"wireless network internet", "network", nullptr }, { L"IP address and DNS", L"network ethernet router gateway mac", "network", nullptr },
    { L"Bluetooth on or off", L"devices headphones", "bluetooth", nullptr },
    { L"Resolution and refresh rate", L"display screen monitor hz", "display", nullptr }, { L"Display brightness", L"screen monitor", "display", nullptr },
    { L"Output and input device", L"sound speaker microphone headphones audio", "sound", nullptr }, { L"Volume of each app", L"sound mixer audio", "sound", nullptr },
    { L"Light or dark", L"theme mode appearance colour color", "appearance", nullptr }, { L"Wallpaper", L"background desktop picture", "appearance", nullptr }, { L"Animation effects", L"motion", "appearance", nullptr },
    { L"Pointer speed", L"mouse cursor acceleration buttons scroll wheel", "input", nullptr }, { L"Key repeat", L"keyboard delay rate", "input", nullptr },
    { L"Sleep and screen off", L"power battery standby", "power", nullptr },
    { L"Uninstall an app", L"remove programs installed", "apps", nullptr }, { L"Use Vitrine's apps or the Windows ones", L"default replace notepad explorer task manager", "defaults", nullptr },
    { L"Free space and Recycle Bin", L"storage disk drive empty", "storage", nullptr }, { L"About this PC", L"processor memory ram graphics version", "about", nullptr },
    { L"Windows Update", L"updates security patch", nullptr, L"ms-settings:windowsupdate" },
    { L"Wi-Fi networks", L"wireless join password", nullptr, L"ms-availablenetworks:" }, { L"VPN", L"network private", nullptr, L"ms-settings:network-vpn" }, { L"Mobile hotspot", L"share internet", nullptr, L"ms-settings:network-mobilehotspot" }, { L"Proxy", L"network", nullptr, L"ms-settings:network-proxy" }, { L"Airplane mode", L"flight radio", nullptr, L"ms-settings:network-airplanemode" }, { L"Advanced network settings", L"adapter reset", nullptr, L"ms-settings:network-advancedsettings" },
    { L"Add a Bluetooth device", L"pair connect", nullptr, L"ms-settings-connectabledevices:devicediscovery" }, { L"Printers and scanners", L"print", nullptr, L"ms-settings:printers" }, { L"Camera", L"webcam", nullptr, L"ms-settings:camera" }, { L"Touchpad", L"trackpad gestures", nullptr, L"ms-settings:devices-touchpad" }, { L"Pen and Windows Ink", L"stylus", nullptr, L"ms-settings:pen" }, { L"AutoPlay", L"usb memory card", nullptr, L"ms-settings:autoplay" }, { L"USB", L"devices", nullptr, L"ms-settings:usb" },
    { L"Scale, arrangement and multiple displays", L"screen monitor dpi zoom size orientation rotate", nullptr, L"ms-settings:display" }, { L"Night light", L"blue warm evening", nullptr, L"ms-settings:nightlight" }, { L"HDR", L"colour color display", nullptr, L"ms-settings:display-hdr" }, { L"Graphics", L"gpu performance", nullptr, L"ms-settings:display-advancedgraphics" },
    { L"Notifications", L"alerts banners", nullptr, L"ms-settings:notifications" }, { L"Do not disturb and focus", L"quiet", nullptr, L"ms-settings:quiethours" }, { L"Clipboard", L"history copy paste", nullptr, L"ms-settings:clipboard" }, { L"Remote Desktop", L"rdp", nullptr, L"ms-settings:remotedesktop" }, { L"Power mode", L"performance battery", nullptr, L"ms-settings:powersleep" }, { L"Troubleshoot", L"fix problem", nullptr, L"ms-settings:troubleshoot" }, { L"Recovery", L"reset restore pc", nullptr, L"ms-settings:recovery" }, { L"Activation", L"product key licence license", nullptr, L"ms-settings:activation" },
    { L"Accent colour and transparency", L"color theme", nullptr, L"ms-settings:colors" }, { L"Themes", L"appearance desktop icons cursor", nullptr, L"ms-settings:themes" }, { L"Lock screen", L"picture", nullptr, L"ms-settings:lockscreen" }, { L"Fonts", L"typeface install", nullptr, L"ms-settings:fonts" }, { L"Taskbar", L"tray", nullptr, L"ms-settings:taskbar" },
    { L"Startup apps", L"autostart login boot", nullptr, L"ms-settings:startupapps" }, { L"Optional features", L"windows components", nullptr, L"ms-settings:optionalfeatures" }, { L"Default apps for file types and links", L"browser open with", nullptr, L"ms-settings:defaultapps" },
    { L"Your account", L"user profile picture", nullptr, L"ms-settings:yourinfo" }, { L"Sign-in options", L"password pin fingerprint face hello", nullptr, L"ms-settings:signinoptions" }, { L"Email and accounts", L"mail", nullptr, L"ms-settings:emailandaccounts" }, { L"Family and other users", L"people account", nullptr, L"ms-settings:otherusers" }, { L"Windows Backup", L"sync onedrive", nullptr, L"ms-settings:backup" },
    { L"Date and time", L"clock zone", nullptr, L"ms-settings:dateandtime" }, { L"Language and region", L"keyboard layout country format", nullptr, L"ms-settings:regionlanguage" }, { L"Typing", L"autocorrect suggestions", nullptr, L"ms-settings:typing" }, { L"Speech", L"voice", nullptr, L"ms-settings:speech" },
    { L"Game Mode", L"gaming performance", nullptr, L"ms-settings:gaming-gamemode" }, { L"Captures", L"record screen game bar", nullptr, L"ms-settings:gaming-gamedvr" },
    { L"Text size", L"accessibility bigger font", nullptr, L"ms-settings:easeofaccess-display" }, { L"Magnifier", L"accessibility zoom", nullptr, L"ms-settings:easeofaccess-magnifier" }, { L"Narrator", L"accessibility screen reader", nullptr, L"ms-settings:easeofaccess-narrator" }, { L"Contrast themes", L"accessibility high", nullptr, L"ms-settings:easeofaccess-highcontrast" }, { L"Captions", L"accessibility subtitles", nullptr, L"ms-settings:easeofaccess-closedcaptioning" }, { L"Sticky keys and on-screen keyboard", L"accessibility", nullptr, L"ms-settings:easeofaccess-keyboard" },
    { L"Windows Security", L"virus defender firewall antivirus", nullptr, L"windowsdefender:" }, { L"Privacy and permissions", L"tracking security", nullptr, L"ms-settings:privacy" }, { L"Location", L"privacy gps", nullptr, L"ms-settings:privacy-location" }, { L"Microphone permission", L"privacy", nullptr, L"ms-settings:privacy-microphone" }, { L"Camera permission", L"privacy webcam", nullptr, L"ms-settings:privacy-webcam" }, { L"Find my device", L"lost", nullptr, L"ms-settings:findmydevice" }, { L"Device encryption", L"bitlocker", nullptr, L"ms-settings:deviceencryption" },
    { L"Storage Sense and temporary files", L"clean up disk", nullptr, L"ms-settings:storagesense" }, { L"Rename this PC", L"name computer", nullptr, L"ms-settings:about" },
};

std::wstring size(double v) {
    const wchar_t* u[] = { L"bytes", L"KB", L"MB", L"GB", L"TB" };
    int i = 0;
    while (v >= 1000 && i < 4) { v /= 1024; ++i; }
    return format(i > 2 && v < 100 ? L"%.1f %s" : L"%.0f %s", v, u[i]);
}
std::wstring duration(DWORD s) { return !s ? L"Never" : s % 3600 == 0 ? format(s == 3600 ? L"%lu hour" : L"%lu hours", s / 3600) : s >= 60 ? format(s < 120 ? L"%lu minute" : L"%lu minutes", s / 60) : format(L"%lu seconds", s); }
std::wstring modeName(const sys::Mode& m) { return format(L"%lu × %lu", m.w, m.h); }

} // namespace

class SettingsApp;
static SettingsApp* g_app;

class SettingsApp : public AppWindow {
public:
    static constexpr float kNav = 216, kHead = 52;
    std::string page = "network";
    std::wstring notice;
    bool bad = false, reading = false, visited = false;
    EditState query, programQuery;
    Scroller scroll;
    Timer poll, noticeTimer, revert;

    sys::Network net;
    sys::Radios radio;
    bool radiosKnown = false, devicesKnown = false;
    std::vector<sys::Device> devices;
    std::vector<sys::Display> displays;
    std::map<std::wstring, int> bright;            // by output, for displays that answer
    struct Trial { std::wstring device; sys::Mode old, now; int left = 15; };
    std::optional<Trial> trial;
    std::vector<sys::Endpoint> outputs, inputs;
    std::vector<sys::Voice> voices;
    bool soundKnown = false;
    std::wstring paper;
    Pixels paperImage;
    sys::Sleep ac, dc;
    std::wstring plan;
    std::vector<sys::Program> programs;
    bool programsKnown = false;
    std::vector<sys::Drive> drives;
    sys::Bin bin;
    sys::Pc pc;
    std::wstring textWith, imageWith;

    void open() {
        openFrame(L"Settings", L"Settings", 860, 640, 640, 420);
        titleHeight = kHead;
        poll.start(3000, [this] { if (GetForegroundWindow() == hwnd && page != "apps" && page != "display" && press.empty()) read(); }, true, 500);
    }
    void arguments(const std::wstring& line, bool running) override {
        for (auto& a : splitArguments(line)) {
            auto s = lower(a);
            if (s.rfind(L"ms-settings:", 0) == 0) {
                if (auto* own = defaults::ownPage(s)) { go(own); return; }
                openUri(a); // Windows has a page for it and this app has not
                continue;
            }
            for (auto& p : kPages) if (s == widen(p.id)) { go(p.id); return; }
        }
        if (!running) go("network");
    }
    void go(const std::string& p) { page = p; query.set(L""); notice.clear(); scroll.set(0); visited = true; read(); invalidate(); }
    void say(const std::wstring& s, bool isBad = true) { notice = s; bad = isBad; noticeTimer.start(8000, [this] { notice.clear(); invalidate(); }, false); invalidate(); }
    // Work off the interface thread, then back to it. The window lives as long as the process.
    template <class F, class G> void work(F f, G then) { background([f, then] { auto r = std::make_shared<decltype(f())>(f()); post([r, then] { then(*r); if (g_app) g_app->invalidate(); }); }); }
    void act(std::function<bool()> f, const std::wstring& failed) { work([f] { return f(); }, [this, failed](bool ok) { if (!ok) say(failed); read(); }); }

    // ---- Reading -----------------------------------------------------------------------

    void read() {
        if (page == "network") {
            work([] { return sys::network(); }, [this](auto& n) { net = n; });
            readRadios();
        } else if (page == "bluetooth") {
            readRadios();
            work([] { return sys::bluetoothDevices(); }, [this](auto& d) { devices = d; devicesKnown = true; });
        } else if (page == "display") {
            work([] { return sys::displays(); }, [this](auto& d) {
                displays = d;
                for (auto& x : displays) work([m = x.monitor] { return sys::brightness(m); }, [this, k = x.device](auto& b) { if (b) bright[k] = *b; else bright.erase(k); });
            });
        } else if (page == "sound") {
            work([] { return std::tuple(sys::endpoints(false), sys::endpoints(true), sys::voices()); }, [this](auto& t) { if (!press.empty()) return; std::tie(outputs, inputs, voices) = t; soundKnown = true; });
        } else if (page == "appearance") {
            auto now = sys::wallpaper();
            if (now != paper || !paperImage) {
                paper = now;
                background([now, s = px(480)] {
                    com_ptr<IShellItem> item;
                    Pixels p;
                    if (!now.empty() && SUCCEEDED(SHCreateItemFromParsingName(now.c_str(), nullptr, __uuidof(IShellItem), item.put_void()))) p = shellImage(item.get(), s, SIIGBF_THUMBNAILONLY);
                    post([p] { if (g_app) { g_app->paperImage = p; g_app->invalidate(); } });
                }, true);
            }
        } else if (page == "power") { ac = sys::sleepTimes(false); dc = sys::sleepTimes(true); plan = sys::planName(); }
        else if (page == "apps") { if (!reading) { reading = true; work([] { return sys::programs(); }, [this](auto& p) { programs = p; programsKnown = true; reading = false; }); } }
        else if (page == "storage") work([] { return std::pair(sys::drives(), sys::recycleBin()); }, [this](auto& p) { drives = p.first; bin = p.second; });
        else if (page == "defaults") { textWith = handlerName(L".txt"); imageWith = handlerName(L".png"); }
        else if (page == "about" && pc.windows.empty()) work([] { return sys::pc(); }, [this](auto& p) { pc = p; });
        invalidate();
    }
    void readRadios() { work([] { return sys::radios(); }, [this](auto& r) { radio = r; radiosKnown = true; }); }
    static std::wstring handlerName(const wchar_t* ext) { wchar_t b[256] = {}; DWORD n = 256; return SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYAPPNAME, ext, L"open", b, &n)) ? b : L"Not set"; }

    // ---- Painting ----------------------------------------------------------------------

    void paint(Ui& ui) override {
        auto& t = theme();
        RectF r = client(), nav = r.takeLeft(kNav);
        AppWindow::page(ui, r);
        ui.windowButtons(nav.l + 18, nav.t + 19, true, true);
        nav = nav.inset(10, 0);
        nav.t += kHead - 4;
        ui.edit("search", nav.takeTop(28, 10), L"Search settings", query, L"Search", [this] { scroll.set(0); invalidate(); }, "search");
        for (auto& p : kPages) sideItem(ui, nav, std::string("page:") + p.id, p.icon, p.title, p.colour, query.text.empty() && page == p.id, [this, id = p.id] { go(id); });
        RectF foot = nav.takeBottom(40).inset(0, 5);
        ui.button("desktop", foot, "desktop", L"Desktop & Dock…", [] { openUri(moduleFolder() + L"\\Vitrine.exe", L"--settings dock"); }, { .align = Align::Start, .iconSize = 16 });

        RectF head = r.takeTop(kHead).inset(24, 0);
        std::wstring title = L"Results";
        if (query.text.empty()) for (auto& p : kPages) if (page == p.id) title = p.title;
        ui.label(title, head, { 16, 700 });
        r = { r.l + 24, r.t, r.r - 24, r.b };
        float over = r.w() - 700; // lines stay short enough to read in a wide window
        if (over > 0) r = r.inset(over / 2, 0);
        if (!notice.empty()) {
            RectF n = r.takeTop(40, 12);
            Rows::sheet(ui, n);
            ui.icon(bad ? "info" : "check", RectF::xywh(n.l + 12, n.cy() - 9, 18, 18), bad ? t.bad : t.good, 2.2f);
            ui.label(notice, { n.l + 40, n.t, n.r - 10, n.b }, { .size = 12, .wrap = true });
        }
        if (trial) {
            RectF n = r.takeTop(48, 12).inset(0, 2);
            Rows::sheet(ui, n);
            RectF in = n.inset(14, 9);
            ui.button("keep", in.takeRight(70, 8), "", L"Keep", [this] { keepMode(); }, { .filled = true, .primary = true, .text = 12.5f });
            ui.button("revert", in.takeRight(80, 8), "", L"Go Back", [this] { revertMode(); }, { .filled = true, .text = 12.5f });
            ui.label(format(L"Keep this resolution? It goes back in %d seconds.", trial->left), in, { 13, 500 });
        }
        scroll.view = r.h();
        scroll.step(*this);
        view_ = { r.l - 4, r.t - 2, r.r + 4, r.b };
        ui.clip(view_);
        size_t from = controls().size();
        RectF p = r.offset(0, -scroll.pos);
        float top = p.t;
        Rows rows{ ui, p };
        if (!query.text.empty()) results(rows);
        else if (page == "network") network(rows);
        else if (page == "bluetooth") bluetooth(rows);
        else if (page == "display") display(rows);
        else if (page == "sound") sound(rows);
        else if (page == "appearance") appearance(rows);
        else if (page == "input") input(rows);
        else if (page == "power") power(rows);
        else if (page == "apps") apps(rows);
        else if (page == "defaults") defaultApps(rows);
        else if (page == "storage") storage(rows);
        else if (page == "windows") windows(rows);
        else about(rows);
        float extent = p.t - top + 6;
        if (std::fabs(extent - scroll.extent) > .5f) { scroll.extent = extent; if (scroll.pos > scroll.limit()) { scroll.set(scroll.pos); invalidate(); } }
        ui.unclip();
        clipControls(from, r);
        scroll.bar(ui, { r.l, r.t, client().r - 4, r.b - 4 }, "pagebar");
    }
    RectF view_;
    void windowsLink(Rows& r, const std::string& id, const std::wstring& title, const std::wstring& uri) { r.link(id, "windows", title, [uri] { openUri(uri); }); }
    void waiting(Rows& r, const wchar_t* s = L"Reading…") { r.group(46); r.ui.label(s, r.row(46), { 13 }, theme().dim); }

    void results(Rows& r) {
        std::vector<std::wstring> want;
        for (size_t a = 0; a < query.text.size();) { auto b = query.text.find(L' ', a); if (b == std::wstring::npos) b = query.text.size(); if (b > a) want.push_back(lower(query.text.substr(a, b - a))); a = b + 1; }
        std::vector<std::pair<int, const Place*>> hits;
        for (auto& p : kPlaces) {
            auto t = lower(p.title), all = L" " + t + L" " + p.words + (p.page ? L" " + lower(widen(p.page)) : L"");
            if (!std::all_of(want.begin(), want.end(), [&](auto& w) { return all.find(w) != std::wstring::npos; })) continue;
            hits.push_back({ (!want.empty() && t.rfind(want[0], 0) == 0 ? 0 : !want.empty() && t.find(want[0]) != std::wstring::npos ? 2 : 4) + (p.page ? 0 : 1), &p });
        }
        std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first < b.first; });
        if (hits.empty()) { waiting(r, L"Nothing was found"); return; }
        r.group(hits.size() * 42.f);
        size_t n = 0;
        for (auto& [rank, p] : hits) {
            const char* icon = "windows";
            if (p->page) for (auto& q : kPages) if (!strcmp(q.id, p->page)) icon = q.icon;
            r.link("result" + std::to_string(n++), icon, p->title, [this, p] { if (p->page) go(p->page); else openUri(p->uri); });
        }
        r.note(L"Results with the Windows logo open in Windows' own Settings.", 20);
    }

    void network(Rows& r) {
        bool wifi = radiosKnown && radio.wifi != sys::Radio::None;
        r.group(54 + (wifi ? 46.f : 0) + 42);
        RectF b = r.row(54);
        ui_status(r.ui, b, net.online ? "check" : "offline", net.name.empty() ? L"Not connected" : net.name, net.online ? L"Connected to the internet" : L"No internet", net.online);
        if (wifi) r.toggle("wifi", L"Wi-Fi", L"", radio.wifi == sys::Radio::On, [this] { toggleRadio(false); });
        windowsLink(r, "networks", L"Choose a Wi-Fi network", L"ms-availablenetworks:");
        int n = 0;
        for (auto& a : net.adapters) {
            r.header(a.name);
            std::vector<std::pair<std::wstring, std::wstring>> v = { { L"IP address", a.address }, { L"Router", a.gateway }, { L"DNS", a.dns }, { L"Link speed", a.speed ? format(a.speed >= 1000000000 ? L"%.1f Gbit/s" : L"%.0f Mbit/s", a.speed / (a.speed >= 1000000000 ? 1e9 : 1e6)) : L"" }, { L"Hardware address", a.mac }, { L"Adapter", a.kind } };
            v.erase(std::remove_if(v.begin(), v.end(), [](auto& x) { return x.second.empty(); }), v.end());
            r.group(v.size() * 38.f);
            for (auto& [k, x] : v) r.value(k, x);
            if (++n == 4) break;
        }
        r.group(3 * 42);
        windowsLink(r, "vpn", L"VPN", L"ms-settings:network-vpn");
        windowsLink(r, "hotspot", L"Mobile hotspot", L"ms-settings:network-mobilehotspot");
        windowsLink(r, "advancednet", L"Advanced network settings", L"ms-settings:network-advancedsettings");
    }
    static void ui_status(Ui& ui, RectF b, const char* icon, const std::wstring& title, const std::wstring& detail, bool good) {
        ui.icon(icon, RectF::xywh(b.l, b.cy() - 11, 22, 22), good ? theme().good : theme().dim, 2.2f);
        b.l += 34;
        b = b.inset(0, 9);
        ui.label(title, b.takeTop(18), { 13.5f, 600 });
        ui.label(detail, b, { .size = 11.5f }, theme().dim);
    }
    void toggleRadio(bool bt) {
        auto& x = bt ? radio.bluetooth : radio.wifi;
        bool on = x != sys::Radio::On;
        x = on ? sys::Radio::On : sys::Radio::Off;
        invalidate();
        act([bt, on] { return sys::setRadio(bt, on); }, L"Windows did not allow this change.");
    }
    void bluetooth(Rows& r) {
        if (!radiosKnown) { waiting(r); return; }
        if (radio.bluetooth == sys::Radio::None) { waiting(r, L"This PC has no Bluetooth, or its driver is missing."); }
        else { r.group(46); r.toggle("bluetooth", L"Bluetooth", L"", radio.bluetooth == sys::Radio::On, [this] { toggleRadio(true); }); }
        if (!devices.empty()) {
            r.header(L"My devices");
            r.group(devices.size() * 38.f);
            for (auto& d : devices) r.value(d.name, d.connected ? L"Connected" : L"Not connected");
        }
        r.group(2 * 42);
        windowsLink(r, "adddevice", L"Add a device", L"ms-settings-connectabledevices:devicediscovery");
        windowsLink(r, "alldevices", L"All devices, remove a device", L"ms-settings:connecteddevices");
    }

    // ---- Displays ----------------------------------------------------------------------

    void display(Rows& r) {
        if (displays.empty()) { waiting(r); return; }
        for (size_t i = 0; i < displays.size(); ++i) {
            auto& d = displays[i];
            auto n = std::to_string(i);
            r.header(d.name + (displays.size() > 1 && d.primary ? L"  (main display)" : L""));
            auto b = bright.find(d.device);
            r.group(46 * 2 + 38 + (b != bright.end() ? 46.f : 0));
            if (b != bright.end()) r.slider("brightness" + n, L"Brightness", static_cast<float>(b->second), 0, 100, format(L"%d%%", b->second), [this, k = d.device](float v) { bright[k] = static_cast<int>(v); }, [this, k = d.device, m = d.monitor](float v) { bright[k] = static_cast<int>(v); background([m, v] { sys::setBrightness(m, static_cast<int>(v)); }); });
            r.pick("resolution" + n, L"Resolution", modeName(d.now), [this, d] {
                std::vector<MenuItem> out;
                std::set<std::pair<DWORD, DWORD>> seen;
                for (auto& m : d.modes) if (seen.insert({ m.w, m.h }).second && out.size() < 18) {
                    auto best = m; // keeps the refresh rate where the new size has it too
                    for (auto& x : d.modes) if (x.w == m.w && x.h == m.h && x.hz == d.now.hz) best = x;
                    out.push_back({ modeName(m), "", [this, d, best] { tryMode(d, best); }, true, m.w == d.now.w && m.h == d.now.h });
                }
                return out;
            });
            r.pick("refresh" + n, L"Refresh rate", format(L"%lu Hz", d.now.hz), [this, d] {
                std::vector<MenuItem> out;
                for (auto& m : d.modes) if (m.w == d.now.w && m.h == d.now.h) out.push_back({ format(L"%lu Hz", m.hz), "", [this, d, m] { tryMode(d, m); }, true, m.hz == d.now.hz });
                return out;
            });
            r.value(L"Size of text and apps", format(L"%d%%", d.percent));
        }
        r.group(3 * 42);
        windowsLink(r, "scale", L"Scale, arrangement and rotation", L"ms-settings:display");
        windowsLink(r, "nightlight", L"Night light", L"ms-settings:nightlight");
        windowsLink(r, "hdr", L"HDR", L"ms-settings:display-hdr");
    }
    void tryMode(const sys::Display& d, const sys::Mode& m) {
        if (m == d.now) return;
        if (trial) revertMode();
        if (!sys::setMode(d.device, m, false)) { say(L"The display did not accept that."); return; }
        trial = Trial{ d.device, d.now, m };
        revert.start(1000, [this] { if (trial && --trial->left <= 0) revertMode(); invalidate(); });
        read();
    }
    void keepMode() { if (!trial) return; auto t = *trial; trial.reset(); revert.stop(); if (!sys::setMode(t.device, t.now, true)) say(L"Windows did not save the new resolution."); read(); invalidate(); }
    void revertMode() { if (!trial) return; auto t = *trial; trial.reset(); revert.stop(); sys::setMode(t.device, t.old, false); read(); invalidate(); }
    bool mayClose() override { revertMode(); return true; }

    // ---- Sound -------------------------------------------------------------------------

    void sound(Rows& r) {
        if (!soundKnown) { waiting(r); return; }
        auto side = [&](std::vector<sys::Endpoint>& list, const wchar_t* title, const std::string& id, const wchar_t* none) {
            r.header(title);
            if (list.empty()) { waiting(r, none); return; }
            sys::Endpoint* now = nullptr;
            for (auto& e : list) if (e.isDefault) now = &e;
            r.group(46 * 3.f);
            r.pick(id + "device", L"Device", now ? now->name : L"None", [this, list] {
                std::vector<MenuItem> out;
                for (auto& e : list) out.push_back({ e.name, "", [this, key = e.id] { act([key] { return sys::setDefaultEndpoint(key); }, L"Windows did not switch to that device."); }, true, e.isDefault });
                return out;
            });
            if (!now) now = &list[0];
            auto key = now->id;
            auto* vol = &list;
            auto set = [vol, key](auto f) { for (auto& e : *vol) if (e.id == key) f(e); };
            r.slider(id + "volume", L"Volume", now->volume, 0, 1, format(L"%.0f%%", now->volume * 100), [set, key](float v) { set([&](auto& e) { e.volume = v; e.muted = false; }); sys::setVolume(key, v, {}); });
            r.toggle(id + "mute", L"Mute", L"", now->muted, [this, set, key] { set([&](auto& e) { e.muted = !e.muted; sys::setVolume(key, {}, e.muted); }); invalidate(); });
        };
        side(outputs, L"Output", "out", L"No speakers or headphones are connected.");
        side(inputs, L"Input", "in", L"No microphone is connected.");
        if (!voices.empty()) {
            r.header(L"Apps");
            r.group(voices.size() * 46.f);
            for (size_t i = 0; i < voices.size(); ++i) { auto& v = voices[i]; r.slider("voice" + std::to_string(i), v.name, v.muted ? 0 : v.volume, 0, 1, format(L"%.0f%%", (v.muted ? 0 : v.volume) * 100), [this, key = v.key](float x) { for (auto& o : voices) if (o.key == key) { o.volume = x; o.muted = false; } sys::setVoice(key, x, {}); }); }
        }
        r.group(42);
        windowsLink(r, "moresound", L"More sound settings", L"ms-settings:sound");
    }

    // ---- Appearance --------------------------------------------------------------------

    void appearance(Rows& r) {
        r.group(46 + 46);
        r.choice("dark", L"Appearance", sys::darkApps() ? "dark" : "light", { { "light", L"Light" }, { "dark", L"Dark" } }, [this](const std::string& v) { sys::setDark(v == "dark"); invalidate(); });
        BOOL moves = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
        r.toggle("animations", L"Windows animations", L"", moves, [this, moves] { if (!SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, reinterpret_cast<void*>(static_cast<INT_PTR>(!moves)), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE)) say(L"Windows did not accept this change."); invalidate(); });
        r.header(L"Wallpaper");
        r.group(130);
        RectF b = r.row(130).inset(0, 14), pic = b.takeLeft(178, 16);
        r.ui.fillRound(pic, 8, theme().fill);
        if (paperImage) r.ui.image(paperImage, pic, 1, 8, true); else r.ui.icon("picture", RectF::xywh(pic.cx() - 14, pic.cy() - 14, 28, 28), theme().dim);
        r.ui.label(paper.empty() ? L"One colour" : defaults::leaf(paper), b.takeTop(24), { 13, 550 });
        r.ui.button("choosewallpaper", b.takeTop(28, 8).takeLeft(130), "", L"Choose Picture…", [this] {
            auto f = pickFile(hwnd, false, { { L"Pictures", L"*.jpg;*.jpeg;*.png;*.bmp;*.heic;*.webp;*.tif;*.tiff" } });
            if (!f.empty()) act([f] { return sys::setWallpaper(f); }, L"Windows could not use that picture.");
        }, { .filled = true, .text = 12.5f });
        r.group(5 * 42);
        windowsLink(r, "slideshow", L"Slideshow and other wallpapers", L"ms-settings:personalization-background");
        windowsLink(r, "accent", L"Accent colour and transparency", L"ms-settings:colors");
        windowsLink(r, "themes", L"Themes", L"ms-settings:themes");
        windowsLink(r, "lockscreen", L"Lock screen", L"ms-settings:lockscreen");
        windowsLink(r, "fonts", L"Fonts", L"ms-settings:fonts");
    }

    // ---- Mouse and keyboard --------------------------------------------------------------

    static constexpr UINT kSave = SPIF_UPDATEINIFILE | SPIF_SENDCHANGE;
    static void* value(INT_PTR v) { return reinterpret_cast<void*>(v); }
    void input(Rows& r) {
        int speed = 10, mouse[3]{}, delay = 1;
        UINT lines = 3;
        DWORD rate = 31;
        SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &speed, 0);
        SystemParametersInfoW(SPI_GETMOUSE, 0, mouse, 0);
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        SystemParametersInfoW(SPI_GETKEYBOARDDELAY, 0, &delay, 0);
        SystemParametersInfoW(SPI_GETKEYBOARDSPEED, 0, &rate, 0);
        bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        auto whole = [](float v) { return static_cast<int>(std::lround(v)); };
        r.header(L"Mouse");
        r.group(46 * 5 + 8);
        r.slider("speed", L"Pointer speed", static_cast<float>(speed), 1, 20, std::to_wstring(speed), [this, whole](float v) { SystemParametersInfoW(SPI_SETMOUSESPEED, 0, value(whole(v)), kSave); invalidate(); });
        r.toggle("acceleration", L"Pointer acceleration", L"The pointer goes further when you move faster", mouse[2] != 0, [this, on = mouse[2] != 0] { int m[3] = { on ? 0 : 6, on ? 0 : 10, on ? 0 : 1 }; SystemParametersInfoW(SPI_SETMOUSE, 0, m, kSave); invalidate(); });
        bool pages = lines == WHEEL_PAGESCROLL;
        r.slider("wheel", L"Lines for each wheel step", static_cast<float>(pages ? 20 : std::min(lines, 20u)), 1, 20, pages ? L"Page" : std::to_wstring(lines), [this, whole](float v) { SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, static_cast<UINT>(whole(v)), nullptr, kSave); invalidate(); });
        UINT twice = GetDoubleClickTime();
        r.slider("doubleclick", L"Double-click time", static_cast<float>(twice), 200, 900, format(L"%.1f s", twice / 1000.0), [this](float v) { SystemParametersInfoW(SPI_SETDOUBLECLICKTIME, static_cast<UINT>(v), nullptr, kSave); invalidate(); });
        r.choice("button", L"Main button", swapped ? "right" : "left", { { "left", L"Left" }, { "right", L"Right" } }, [this](const std::string& v) { SystemParametersInfoW(SPI_SETMOUSEBUTTONSWAP, v == "right", nullptr, kSave); invalidate(); });
        r.header(L"Keyboard");
        r.group(46 * 2);
        r.slider("repeat", L"Key repeat speed", static_cast<float>(rate), 0, 31, std::to_wstring(rate + 1), [this, whole](float v) { SystemParametersInfoW(SPI_SETKEYBOARDSPEED, static_cast<UINT>(whole(v)), nullptr, kSave); invalidate(); });
        r.slider("delay", L"Delay until a key repeats", static_cast<float>(delay), 0, 3, delay == 0 ? L"Short" : delay == 3 ? L"Long" : delay == 1 ? L"Medium" : L"Longer", [this, whole](float v) { SystemParametersInfoW(SPI_SETKEYBOARDDELAY, static_cast<UINT>(whole(v)), nullptr, kSave); invalidate(); });
        r.group(3 * 42);
        windowsLink(r, "touchpad", L"Touchpad", L"ms-settings:devices-touchpad");
        windowsLink(r, "typing", L"Typing and autocorrect", L"ms-settings:typing");
        windowsLink(r, "language", L"Language and keyboard layout", L"ms-settings:regionlanguage");
    }

    // ---- Power -------------------------------------------------------------------------

    void power(Rows& r) {
        SYSTEM_POWER_STATUS s{};
        bool battery = GetSystemPowerStatus(&s) && !(s.BatteryFlag & 128) && s.BatteryFlag != 255;
        if (battery) {
            r.group(54);
            ui_status(r.ui, r.row(54), s.ACLineStatus == 1 ? "bolt" : "battery", format(L"%u%%", s.BatteryLifePercent), s.ACLineStatus == 1 ? L"Plugged in" : L"On battery", s.ACLineStatus == 1 || s.BatteryLifePercent > 20);
        }
        auto group = [&](const wchar_t* title, const std::string& id, const sys::Sleep& now, bool dcSide) {
            r.header(title);
            r.group(46 * 2);
            auto times = [this, dcSide](bool screen, DWORD at) {
                std::vector<MenuItem> out;
                for (DWORD m : { 1, 2, 3, 5, 10, 15, 20, 30, 45, 60, 120, 180, 300, 0 }) out.push_back({ duration(m * 60), "", [this, dcSide, screen, v = m * 60] { if (!sys::setSleep(dcSide, screen ? std::optional(v) : std::nullopt, screen ? std::nullopt : std::optional(v))) say(L"Windows did not accept this change."); read(); }, true, at == m * 60 });
                return out;
            };
            r.pick(id + "screen", L"Turn the screen off after", duration(now.screen), [times, v = now.screen] { return times(true, v); });
            r.pick(id + "sleep", L"Put the PC to sleep after", duration(now.pc), [times, v = now.pc] { return times(false, v); });
        };
        if (ac.ok) group(battery ? L"Plugged in" : L"Sleep", "ac", ac, false);
        if (battery && dc.ok) group(L"On battery", "dc", dc, true);
        r.group(38 + 42);
        r.value(L"Power plan", plan.empty() ? L"Unknown" : plan);
        windowsLink(r, "powermode", L"Power mode and battery use", L"ms-settings:powersleep");
    }

    // ---- Apps --------------------------------------------------------------------------

    void apps(Rows& r) {
        r.ui.edit("programs", r.p.takeTop(28, 12).takeLeft(260), L"Search apps", programQuery, L"Search apps", [this] { invalidate(); }, "search");
        if (!programsKnown) { waiting(r); return; }
        std::vector<const sys::Program*> show;
        auto want = lower(programQuery.text);
        for (auto& p : programs) if (want.empty() || lower(p.name + L" " + p.publisher).find(want) != std::wstring::npos) show.push_back(&p);
        if (show.empty()) { waiting(r, L"No app has that name"); return; }
        r.group(show.size() * 54.f);
        for (size_t i = 0; i < show.size(); ++i) {
            auto& p = *show[i];
            float y = r.left.t;
            if (y > view_.b || y + 54 < view_.t) { r.left.t += 54; r.first = false; continue; } // only what is in sight is painted
            std::wstring about = p.publisher;
            for (auto& s : { p.version, p.size ? size(static_cast<double>(p.size)) : std::wstring() }) if (!s.empty()) about += (about.empty() ? L"" : L"  ·  ") + s;
            r.action("uninstall" + std::to_string(i), p.name, about.empty() ? L" " : about, L"Uninstall…", [this, p] { remove(p); });
        }
        r.group(2 * 42);
        windowsLink(r, "startup", L"Startup apps", L"ms-settings:startupapps");
        windowsLink(r, "features", L"Optional features", L"ms-settings:optionalfeatures");
    }
    void remove(const sys::Program& p) {
        if (!ask(hwnd, L"Uninstall “" + p.name + L"”?", p.package.empty() ? L"This starts the app's own uninstaller." : L"The app and what it has saved are removed from this PC.", L"Uninstall")) return;
        if (p.package.empty()) { auto e = sys::uninstall(hwnd, p); if (!e.empty()) say(e); return; }
        say(L"Removing “" + p.name + L"”…", false);
        work([id = p.package] { std::wstring e; bool ok = sys::removePackage(id, e); return std::pair(ok, e); }, [this, name = p.name](auto& x) { if (x.first) say(L"“" + name + L"” was removed.", false); else say(L"“" + name + L"” was not removed. " + x.second); read(); });
    }

    // ---- Default apps --------------------------------------------------------------------

    void defaultApps(Rows& r) {
        r.group(defaults::apps().size() * 54.f);
        for (auto& a : defaults::apps()) {
            bool on = defaults::replaces(a);
            bool sameName = !wcscmp(a.name, a.windows);
            r.toggle(std::string("replace:") + a.key, a.name, sameName ? std::wstring(L"Instead of the one from Windows") : std::wstring(L"Instead of ") + a.windows, on, [this, &a, on] { defaults::choose(a, !on); invalidate(); });
        }
        r.note(L"An app that is on takes the place of the Windows one in the dock and in Start. With Files on, folders and Win+E open in Files while Vitrine runs. Nothing from Windows is removed.", 50);
        r.header(L"Opening files");
        r.group(38 * 2 + 54);
        r.value(L"Text files open in", textWith);
        r.value(L"Pictures open in", imageWith);
        r.action("windowsdefaults", L"Change what opens files", L"Windows lets only you change this, on its own page", L"Open…", [] { openUri(L"ms-settings:defaultapps?registeredAppUser=Vitrine"); });
    }

    // ---- Storage and the rest ------------------------------------------------------------

    void storage(Rows& r) {
        auto& t = theme();
        if (drives.empty()) { waiting(r); return; }
        r.group(drives.size() * 66.f);
        for (auto& d : drives) {
            RectF b = r.row(66).inset(0, 10), top = b.takeTop(20, 6);
            double used = static_cast<double>(d.total - d.free);
            r.ui.label(size(static_cast<double>(d.free)) + L" free of " + size(static_cast<double>(d.total)), top.takeRight(220), { .size = 12.5f, .align = Align::End }, t.dim);
            r.ui.label(d.name + L" (" + d.root.substr(0, 2) + L")", top, { 13, 550 });
            float part = d.total ? static_cast<float>(used / static_cast<double>(d.total)) : 0;
            r.ui.progress(b.takeTop(8), part, part > .9f ? t.bad : t.accent);
        }
        r.group(54 + 42 * 2);
        r.action("emptybin", L"Recycle Bin", bin.items ? format(bin.items == 1 ? L"%llu item, " : L"%llu items, ", bin.items) + size(static_cast<double>(bin.bytes)) : L"Empty", L"Empty…", [this] {
            if (!bin.items) { say(L"The Recycle Bin is already empty.", false); return; }
            if (ask(hwnd, L"Empty the Recycle Bin?", L"What is in it is deleted for good.", L"Empty")) act([] { auto hr = SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND); return SUCCEEDED(hr) || !sys::recycleBin().items; }, L"The Recycle Bin could not be emptied.");
        });
        windowsLink(r, "temporary", L"Temporary files", L"ms-settings:storagesense");
        windowsLink(r, "disks", L"Disks and volumes", L"ms-settings:disksandvolumes");
    }
    void windows(Rows& r) {
        r.note(L"These pages stay with Windows, because only Windows can change what is on them. Search finds them too.", 22);
        std::vector<const Place*> show;
        for (auto& p : kPlaces) if (p.uri) show.push_back(&p);
        r.group(show.size() * 42.f);
        int n = 0;
        for (auto* p : show) windowsLink(r, "place" + std::to_string(n++), p->title, p->uri);
    }
    void about(Rows& r) {
        if (pc.windows.empty()) { waiting(r); return; }
        r.group(38 * 7.f);
        r.value(L"Name", pc.name);
        r.value(L"Processor", pc.cpu);
        r.value(L"Memory", pc.memory);
        r.value(L"Graphics", pc.graphics);
        r.value(L"System", pc.type);
        r.value(L"Windows", pc.windows);
        auto m = GetTickCount64() / 60000;
        r.value(L"Running for", m < 60 ? format(L"%llu min", m) : m < 1440 ? format(L"%llu h %llu min", m / 60, m % 60) : format(L"%llu d %llu h", m / 1440, m / 60 % 24));
        r.group(3 * 42);
        windowsLink(r, "update", L"Windows Update", L"ms-settings:windowsupdate");
        windowsLink(r, "rename", L"Rename this PC", L"ms-settings:about");
        windowsLink(r, "activation", L"Activation", L"ms-settings:activation");
    }

    // ---- Input -------------------------------------------------------------------------

    void onWheel(float n, float, float) override { scroll.wheel(*this, n * 80); }
    bool onKey(int vk, bool ctrl, bool, bool) override {
        if (ctrl && vk == 'F') { Window::setFocus(page == "apps" ? "programs" : "search", false); return true; }
        if (focus == "search" && vk == VK_ESCAPE && !query.text.empty()) { query.set(L""); scroll.set(0); invalidate(); return true; }
        if (focus == "search" && vk == VK_RETURN && !query.text.empty()) { activate("result0"); return true; }
        if (vk == VK_NEXT || vk == VK_PRIOR) { scroll.wheel(*this, (vk == VK_NEXT ? -1 : 1) * scroll.view * .9f); return true; }
        return false;
    }
    std::optional<LRESULT> onMessage(UINT m, WPARAM w, LPARAM l) override {
        if (m == WM_ACTIVATE && LOWORD(w) != WA_INACTIVE && visited) post([this] { read(); });
        if (m == WM_DISPLAYCHANGE && page == "display") post([this] { read(); });
        return frame(m, w, l);
    }
};

} // namespace vt

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    using namespace vt;
    return runApp(L"Vitrine.System", L"Settings", line, [] { auto w = std::make_unique<SettingsApp>(); g_app = w.get(); w->open(); return w; });
}
