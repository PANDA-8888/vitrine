#include "system.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <highlevelmonitorconfigurationapi.h>
#include <mmdeviceapi.h>
#include <physicalmonitorenumerationapi.h>
#include <powrprof.h>
#include <shlwapi.h>
#include <winrt/windows.applicationmodel.h>
#include <winrt/windows.devices.enumeration.h>
#include <winrt/windows.devices.radios.h>
#include <winrt/windows.management.deployment.h>
#include <winrt/windows.networking.connectivity.h>
#include <winrt/windows.storage.h>

namespace vt::sys {

using winrt::com_ptr;

static std::wstring text(HKEY root, const std::wstring& key, const wchar_t* name, DWORD view = 0) {
    wchar_t b[2048];
    DWORD n = sizeof b;
    return RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ | view, nullptr, b, &n) == ERROR_SUCCESS ? b : L"";
}
static DWORD number(HKEY root, const std::wstring& key, const wchar_t* name, DWORD otherwise, DWORD view = 0) {
    DWORD v = 0, n = sizeof v;
    return RegGetValueW(root, key.c_str(), name, RRF_RT_REG_DWORD | view, nullptr, &v, &n) == ERROR_SUCCESS ? v : otherwise;
}
static std::wstring trim(std::wstring s) {
    auto a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

// ---- Network ---------------------------------------------------------------------------

Network network() {
    Network out;
    try {
        if (auto p = winrt::Windows::Networking::Connectivity::NetworkInformation::GetInternetConnectionProfile()) {
            out.online = p.GetNetworkConnectivityLevel() == winrt::Windows::Networking::Connectivity::NetworkConnectivityLevel::InternetAccess;
            out.name = p.ProfileName();
        }
    } catch (...) {}
    ULONG n = 64 * 1024;
    std::vector<BYTE> b;
    ULONG r = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 4 && r == ERROR_BUFFER_OVERFLOW; ++i) { b.resize(n); r = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(b.data()), &n); }
    if (r != NO_ERROR) return out;
    auto shown = [](const SOCKET_ADDRESS& a) {
        wchar_t s[INET6_ADDRSTRLEN] = {};
        if (a.lpSockaddr->sa_family == AF_INET) InetNtopW(AF_INET, &reinterpret_cast<sockaddr_in*>(a.lpSockaddr)->sin_addr, s, INET6_ADDRSTRLEN);
        else if (a.lpSockaddr->sa_family == AF_INET6) InetNtopW(AF_INET6, &reinterpret_cast<sockaddr_in6*>(a.lpSockaddr)->sin6_addr, s, INET6_ADDRSTRLEN);
        return std::wstring(s);
    };
    auto first = [&](auto* list) { std::wstring v4, v6; for (auto* x = list; x; x = x->Next) (x->Address.lpSockaddr->sa_family == AF_INET ? v4 : v6) = shown(x->Address); return v4.empty() ? v6 : v4; };
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(b.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
        Adapter x;
        x.name = a->FriendlyName ? a->FriendlyName : L"";
        x.kind = a->Description ? a->Description : L"";
        x.wireless = a->IfType == IF_TYPE_IEEE80211;
        x.address = first(a->FirstUnicastAddress);
        x.gateway = first(a->FirstGatewayAddress);
        x.dns = first(a->FirstDnsServerAddress);
        x.speed = a->ReceiveLinkSpeed == ~0ull ? 0 : a->ReceiveLinkSpeed;
        for (ULONG i = 0; i < a->PhysicalAddressLength; ++i) x.mac += format(i ? L":%02X" : L"%02X", a->PhysicalAddress[i]);
        if (x.gateway.empty() && !x.wireless && a->IfType != IF_TYPE_ETHERNET_CSMACD) continue;
        out.adapters.push_back(std::move(x));
    }
    std::stable_sort(out.adapters.begin(), out.adapters.end(), [](auto& a, auto& b) { return a.gateway.empty() < b.gateway.empty(); });
    return out;
}

namespace wr = winrt::Windows::Devices::Radios;
Radios radios() {
    Radios out;
    try {
        for (auto r : wr::Radio::GetRadiosAsync().get()) {
            auto* to = r.Kind() == wr::RadioKind::WiFi ? &out.wifi : r.Kind() == wr::RadioKind::Bluetooth ? &out.bluetooth : nullptr;
            if (to) *to = r.State() == wr::RadioState::On ? Radio::On : Radio::Off;
        }
    } catch (...) {}
    return out;
}
bool setRadio(bool bluetooth, bool on) {
    bool done = false;
    try {
        if (wr::Radio::RequestAccessAsync().get() != wr::RadioAccessStatus::Allowed) return false;
        for (auto r : wr::Radio::GetRadiosAsync().get())
            if (r.Kind() == (bluetooth ? wr::RadioKind::Bluetooth : wr::RadioKind::WiFi)) done = r.SetStateAsync(on ? wr::RadioState::On : wr::RadioState::Off).get() == wr::RadioAccessStatus::Allowed || done;
    } catch (...) {}
    return done;
}
std::vector<Device> bluetoothDevices() {
    std::vector<Device> out;
    namespace de = winrt::Windows::Devices::Enumeration;
    // Classic and low energy devices that are paired, in the query language of the device list.
    const wchar_t* ids[] = { L"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}", L"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}" };
    for (auto* id : ids) try {
        auto props = winrt::single_threaded_vector<winrt::hstring>({ L"System.Devices.Aep.IsConnected" });
        auto q = std::wstring(L"System.Devices.Aep.ProtocolId:=\"") + id + L"\" AND System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#True";
        for (auto d : de::DeviceInformation::FindAllAsync(q, props, de::DeviceInformationKind::AssociationEndpoint).get()) {
            bool on = false;
            if (auto v = d.Properties().TryLookup(L"System.Devices.Aep.IsConnected")) on = winrt::unbox_value_or<bool>(v, false);
            std::wstring name(d.Name());
            if (name.empty()) continue;
            auto it = std::find_if(out.begin(), out.end(), [&](auto& x) { return x.name == name; }); // one device can be in both lists
            if (it == out.end()) out.push_back({ name, on }); else it->connected |= on;
        }
    } catch (...) {}
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.connected > b.connected; });
    return out;
}

// ---- Displays --------------------------------------------------------------------------

std::vector<Display> displays() {
    std::vector<Display> out;
    // The names of the monitors, by the name of the output they hang on.
    std::map<std::wstring, std::wstring> names;
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) == ERROR_SUCCESS) {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) == ERROR_SUCCESS) for (UINT32 i = 0; i < np; ++i) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME s{};
            s.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof s, paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id };
            DISPLAYCONFIG_TARGET_DEVICE_NAME t{};
            t.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof t, paths[i].targetInfo.adapterId, paths[i].targetInfo.id };
            if (DisplayConfigGetDeviceInfo(&s.header) == ERROR_SUCCESS && DisplayConfigGetDeviceInfo(&t.header) == ERROR_SUCCESS) names[s.viewGdiDeviceName] = t.monitorFriendlyDeviceName;
        }
    }
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, RECT*, LPARAM p) -> BOOL {
        MONITORINFOEXW i;
        i.cbSize = sizeof i;
        if (!GetMonitorInfoW(m, &i)) return TRUE;
        Display d;
        d.device = i.szDevice; d.r = i.rcMonitor; d.primary = i.dwFlags & MONITORINFOF_PRIMARY; d.monitor = m;
        reinterpret_cast<std::vector<Display>*>(p)->push_back(d);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&out));
    for (auto& d : out) {
        auto it = names.find(d.device);
        d.name = it != names.end() && !it->second.empty() ? it->second : L"Built-in or unnamed display";
        DEVMODEW m{};
        m.dmSize = sizeof m;
        if (EnumDisplaySettingsExW(d.device.c_str(), ENUM_CURRENT_SETTINGS, &m, 0)) d.now = { m.dmPelsWidth, m.dmPelsHeight, m.dmDisplayFrequency };
        for (DWORD i = 0; EnumDisplaySettingsExW(d.device.c_str(), i, &m, 0); ++i) {
            if (m.dmBitsPerPel != 32 || m.dmPelsWidth < 800 || m.dmPelsHeight < 600 || (m.dmDisplayFlags & DM_INTERLACED)) continue;
            Mode x{ m.dmPelsWidth, m.dmPelsHeight, m.dmDisplayFrequency };
            if (std::find(d.modes.begin(), d.modes.end(), x) == d.modes.end()) d.modes.push_back(x);
        }
        std::sort(d.modes.begin(), d.modes.end(), [](auto& a, auto& b) { return std::tuple(a.w * static_cast<uint64_t>(a.h), a.w, a.hz) > std::tuple(b.w * static_cast<uint64_t>(b.h), b.w, b.hz); });
        UINT x = 96, y = 96;
        using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
        if (auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "GetDpiForMonitor")))) f(d.monitor, 0, &x, &y);
        d.percent = static_cast<int>(x * 100 / 96);
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.primary > b.primary; });
    return out;
}
bool setMode(const std::wstring& device, const Mode& m, bool keep) {
    DEVMODEW d{};
    d.dmSize = sizeof d;
    if (!EnumDisplaySettingsExW(device.c_str(), ENUM_CURRENT_SETTINGS, &d, 0)) return false;
    d.dmPelsWidth = m.w; d.dmPelsHeight = m.h; d.dmDisplayFrequency = m.hz;
    d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    if (ChangeDisplaySettingsExW(device.c_str(), &d, nullptr, CDS_TEST, nullptr) != DISP_CHANGE_SUCCESSFUL) return false;
    return ChangeDisplaySettingsExW(device.c_str(), &d, nullptr, keep ? CDS_UPDATEREGISTRY : 0, nullptr) == DISP_CHANGE_SUCCESSFUL;
}
template <class F> static void physical(HMONITOR m, F f) {
    DWORD n = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(m, &n) || !n) return;
    std::vector<PHYSICAL_MONITOR> all(n);
    if (!GetPhysicalMonitorsFromHMONITOR(m, n, all.data())) return;
    for (auto& p : all) f(p.hPhysicalMonitor);
    DestroyPhysicalMonitors(n, all.data());
}
std::optional<int> brightness(HMONITOR m) {
    std::optional<int> out;
    physical(m, [&](HANDLE h) { DWORD lo, now, hi; if (!out && GetMonitorBrightness(h, &lo, &now, &hi) && hi > lo) out = static_cast<int>((now - lo) * 100 / (hi - lo)); });
    return out;
}
void setBrightness(HMONITOR m, int percent) {
    physical(m, [&](HANDLE h) { DWORD lo, now, hi; if (GetMonitorBrightness(h, &lo, &now, &hi) && hi > lo) SetMonitorBrightness(h, lo + (hi - lo) * static_cast<DWORD>(percent) / 100); });
}

// ---- Sound -----------------------------------------------------------------------------

static com_ptr<IMMDeviceEnumerator> devices() { com_ptr<IMMDeviceEnumerator> e; CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), e.put_void()); return e; }
static std::wstring idOf(IMMDevice* d) { PWSTR s = nullptr; std::wstring out; if (d && SUCCEEDED(d->GetId(&s))) out = s; CoTaskMemFree(s); return out; }

std::vector<Endpoint> endpoints(bool input) {
    std::vector<Endpoint> out;
    auto e = devices();
    com_ptr<IMMDeviceCollection> all;
    auto flow = input ? eCapture : eRender;
    if (!e || FAILED(e->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, all.put()))) return out;
    com_ptr<IMMDevice> def;
    e->GetDefaultAudioEndpoint(flow, eMultimedia, def.put());
    auto chosen = idOf(def.get());
    UINT n = 0;
    all->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        com_ptr<IMMDevice> d;
        if (FAILED(all->Item(i, d.put()))) continue;
        Endpoint x;
        x.id = idOf(d.get());
        x.isDefault = x.id == chosen;
        com_ptr<IPropertyStore> ps;
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, ps.put())) && SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) x.name = v.pwszVal;
        PropVariantClear(&v);
        com_ptr<IAudioEndpointVolume> vol;
        BOOL m = FALSE;
        if (SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, vol.put_void()))) { vol->GetMasterVolumeLevelScalar(&x.volume); vol->GetMute(&m); }
        x.muted = m;
        out.push_back(std::move(x));
    }
    return out;
}

// Windows documents no call that changes the default device. This interface has been the same since
// Windows 7 and every audio switcher uses it; the result is read back, so a change in a later
// version shows up as "could not" and not as a wrong state.
struct PolicyConfig : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE a1() = 0; virtual HRESULT STDMETHODCALLTYPE a2() = 0; virtual HRESULT STDMETHODCALLTYPE a3() = 0; virtual HRESULT STDMETHODCALLTYPE a4() = 0; virtual HRESULT STDMETHODCALLTYPE a5() = 0;
    virtual HRESULT STDMETHODCALLTYPE a6() = 0; virtual HRESULT STDMETHODCALLTYPE a7() = 0; virtual HRESULT STDMETHODCALLTYPE a8() = 0; virtual HRESULT STDMETHODCALLTYPE a9() = 0; virtual HRESULT STDMETHODCALLTYPE a10() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
};
bool setDefaultEndpoint(const std::wstring& id) {
    static const GUID kClient = { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } }, kPolicy = { 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };
    com_ptr<PolicyConfig> p;
    if (FAILED(CoCreateInstance(kClient, nullptr, CLSCTX_ALL, kPolicy, p.put_void()))) return false;
    for (auto r : { eConsole, eMultimedia, eCommunications }) p->SetDefaultEndpoint(id.c_str(), r);
    for (bool in : { false, true }) for (auto& e : endpoints(in)) if (e.id == id) return e.isDefault;
    return false;
}
void setVolume(const std::wstring& endpoint, std::optional<float> v, std::optional<bool> mute) {
    auto e = devices();
    com_ptr<IMMDevice> d;
    com_ptr<IAudioEndpointVolume> vol;
    if (!e || FAILED(e->GetDevice(endpoint.c_str(), d.put())) || FAILED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, vol.put_void()))) return;
    if (v) { vol->SetMasterVolumeLevelScalar(std::clamp(*v, 0.f, 1.f), nullptr); if (*v > 0) vol->SetMute(FALSE, nullptr); }
    if (mute) vol->SetMute(*mute, nullptr);
}
template <class F> static void eachVoice(F f) {
    auto e = devices();
    com_ptr<IMMDevice> d;
    com_ptr<IAudioSessionManager2> m;
    com_ptr<IAudioSessionEnumerator> all;
    if (!e || FAILED(e->GetDefaultAudioEndpoint(eRender, eMultimedia, d.put())) || FAILED(d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, m.put_void())) || FAILED(m->GetSessionEnumerator(all.put()))) return;
    int n = 0;
    all->GetCount(&n);
    for (int i = 0; i < n; ++i) {
        com_ptr<IAudioSessionControl> c;
        if (FAILED(all->GetSession(i, c.put()))) continue;
        auto c2 = c.try_as<IAudioSessionControl2>();
        auto vol = c.try_as<ISimpleAudioVolume>();
        AudioSessionState state{};
        PWSTR id = nullptr;
        if (!c2 || !vol || FAILED(c->GetState(&state)) || state == AudioSessionStateExpired || FAILED(c2->GetSessionInstanceIdentifier(&id))) continue;
        std::wstring key = id;
        CoTaskMemFree(id);
        f(c.get(), c2.get(), vol.get(), key);
    }
}
std::vector<Voice> voices() {
    std::vector<Voice> out;
    eachVoice([&](IAudioSessionControl* c, IAudioSessionControl2* c2, ISimpleAudioVolume* vol, const std::wstring& key) {
        Voice v;
        v.key = key;
        c2->GetProcessId(&v.pid);
        PWSTR s = nullptr;
        if (c2->IsSystemSoundsSession() == S_OK) v.name = L"System sounds";
        else if (SUCCEEDED(c->GetDisplayName(&s)) && s && *s && *s != L'@') v.name = s;
        CoTaskMemFree(s);
        if (v.name.empty()) {
            Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, v.pid));
            wchar_t b[1024];
            DWORD n = 1024;
            if (h && QueryFullProcessImageNameW(h.get(), 0, b, &n)) {
                com_ptr<IShellItem2> item;
                PWSTR d = nullptr;
                if (SUCCEEDED(SHCreateItemFromParsingName(b, nullptr, __uuidof(IShellItem2), item.put_void())) && SUCCEEDED(item->GetString(PKEY_FileDescription, &d)) && d) v.name = trim(d);
                CoTaskMemFree(d);
                if (v.name.empty()) v.name = PathFindFileNameW(b);
            }
        }
        if (v.name.empty()) return;
        BOOL m = FALSE;
        vol->GetMasterVolume(&v.volume);
        vol->GetMute(&m);
        v.muted = m;
        out.push_back(std::move(v));
    });
    return out;
}
void setVoice(const std::wstring& key, std::optional<float> v, std::optional<bool> mute) {
    eachVoice([&](IAudioSessionControl*, IAudioSessionControl2*, ISimpleAudioVolume* vol, const std::wstring& k) {
        if (k != key) return;
        if (v) { vol->SetMasterVolume(std::clamp(*v, 0.f, 1.f), nullptr); vol->SetMute(FALSE, nullptr); }
        if (mute) vol->SetMute(*mute, nullptr);
    });
}

// ---- Appearance ------------------------------------------------------------------------

static constexpr wchar_t kColours[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
bool darkApps() { return !number(HKEY_CURRENT_USER, kColours, L"AppsUseLightTheme", 1); }
void setDark(bool dark) {
    DWORD light = !dark;
    for (auto* n : { L"AppsUseLightTheme", L"SystemUsesLightTheme" }) RegSetKeyValueW(HKEY_CURRENT_USER, kColours, n, REG_DWORD, &light, sizeof light);
    background([] { DWORD_PTR r; SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 200, &r); });
}
std::wstring wallpaper() { wchar_t b[MAX_PATH] = {}; SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, b, 0); return b; }
bool setWallpaper(const std::wstring& path) {
    com_ptr<IDesktopWallpaper> w;
    return SUCCEEDED(CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_ALL, __uuidof(IDesktopWallpaper), w.put_void())) && SUCCEEDED(w->SetWallpaper(nullptr, path.c_str()));
}

// ---- Power -----------------------------------------------------------------------------

static const GUID kVideo = { 0x7516b95f, 0xf776, 0x4464, { 0x8c, 0x53, 0x06, 0x16, 0x7f, 0x40, 0xcc, 0x99 } }, kVideoOff = { 0x3c0bc021, 0xc8a8, 0x4e07, { 0xa9, 0x73, 0x6b, 0x14, 0xcb, 0xcb, 0x2b, 0x7e } };
static const GUID kSleepGroup = { 0x238c9fa8, 0x0aad, 0x41ed, { 0x83, 0xf4, 0x97, 0xbe, 0x24, 0x2c, 0x8f, 0x20 } }, kStandby = { 0x29f6c1db, 0x86da, 0x48c5, { 0x9f, 0xdb, 0xf2, 0xb6, 0x7b, 0x1f, 0x44, 0xda } };
struct Plan { GUID* id = nullptr; Plan() { PowerGetActiveScheme(nullptr, &id); } ~Plan() { LocalFree(id); } Plan(const Plan&) = delete; };
Sleep sleepTimes(bool battery) {
    Plan p;
    Sleep s;
    auto read = battery ? PowerReadDCValueIndex : PowerReadACValueIndex;
    if (p.id) s.ok = read(nullptr, p.id, &kVideo, &kVideoOff, &s.screen) == ERROR_SUCCESS && read(nullptr, p.id, &kSleepGroup, &kStandby, &s.pc) == ERROR_SUCCESS;
    return s;
}
bool setSleep(bool battery, std::optional<DWORD> screen, std::optional<DWORD> pc) {
    Plan p;
    if (!p.id) return false;
    auto write = battery ? PowerWriteDCValueIndex : PowerWriteACValueIndex;
    bool ok = (!screen || write(nullptr, p.id, &kVideo, &kVideoOff, *screen) == ERROR_SUCCESS) && (!pc || write(nullptr, p.id, &kSleepGroup, &kStandby, *pc) == ERROR_SUCCESS);
    return PowerSetActiveScheme(nullptr, p.id) == ERROR_SUCCESS && ok;
}
std::wstring planName() {
    Plan p;
    wchar_t b[256] = {};
    DWORD n = sizeof b;
    return p.id && PowerReadFriendlyName(nullptr, p.id, nullptr, nullptr, reinterpret_cast<UCHAR*>(b), &n) == ERROR_SUCCESS ? b : L"";
}

// ---- Apps ------------------------------------------------------------------------------

std::vector<Program> programs() {
    std::vector<Program> out;
    const std::wstring base = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    struct Place { HKEY root; REGSAM view; DWORD flag; };
    for (auto& p : { Place{ HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, RRF_SUBKEY_WOW6464KEY }, Place{ HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, RRF_SUBKEY_WOW6432KEY }, Place{ HKEY_CURRENT_USER, 0, 0 } }) {
        HKEY k;
        if (RegOpenKeyExW(p.root, base.c_str(), 0, KEY_READ | p.view, &k) != ERROR_SUCCESS) continue;
        wchar_t name[256];
        for (DWORD i = 0, n = 256; RegEnumKeyExW(k, i, name, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, n = 256) {
            auto sub = base + L"\\" + name;
            auto get = [&](const wchar_t* v) { return text(p.root, sub, v, p.flag); };
            Program x;
            x.name = trim(get(L"DisplayName"));
            x.uninstall = get(L"UninstallString");
            if (x.name.empty() || x.uninstall.empty() || number(p.root, sub, L"SystemComponent", 0, p.flag) || !get(L"ParentKeyName").empty()) continue;
            if (number(p.root, sub, L"WindowsInstaller", 0, p.flag) && name[0] == L'{') x.uninstall = std::wstring(L"msiexec.exe /x") + name;
            x.publisher = get(L"Publisher");
            x.version = get(L"DisplayVersion");
            x.size = static_cast<uint64_t>(number(p.root, sub, L"EstimatedSize", 0, p.flag)) * 1024;
            if (std::none_of(out.begin(), out.end(), [&](auto& o) { return o.name == x.name && o.version == x.version; })) out.push_back(std::move(x));
        }
        RegCloseKey(k);
    }
    try {
        namespace am = winrt::Windows::ApplicationModel;
        for (auto p : winrt::Windows::Management::Deployment::PackageManager().FindPackagesForUserWithPackageTypes(L"", winrt::Windows::Management::Deployment::PackageTypes::Main)) try {
            if (p.IsFramework() || p.IsResourcePackage() || p.SignatureKind() == am::PackageSignatureKind::System) continue;
            Program x;
            x.name = p.DisplayName();
            x.publisher = p.PublisherDisplayName();
            x.package = p.Id().FullName();
            auto v = p.Id().Version();
            x.version = format(L"%u.%u.%u.%u", v.Major, v.Minor, v.Build, v.Revision);
            if (!x.name.empty() && x.name.rfind(L"ms-resource:", 0) != 0) out.push_back(std::move(x));
        } catch (...) {}
    } catch (...) {}
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
std::wstring uninstall(HWND owner, const Program& p) {
    std::wstring s = trim(p.uninstall), file, args;
    wchar_t full[4096];
    if (DWORD n = ExpandEnvironmentStringsW(s.c_str(), full, 4096); n && n <= 4096) s = full;
    if (!s.empty() && s[0] == L'"') { auto e = s.find(L'"', 1); file = s.substr(1, e == std::wstring::npos ? e : e - 1); args = e == std::wstring::npos ? L"" : s.substr(e + 1); }
    else { auto e = lower(s).find(L".exe"); if (e == std::wstring::npos) return L"The uninstaller could not be read."; file = s.substr(0, e + 4); args = s.substr(e + 4); }
    SHELLEXECUTEINFOW e{ sizeof e };
    e.fMask = SEE_MASK_FLAG_NO_UI; e.hwnd = owner; e.lpFile = file.c_str(); e.lpParameters = args.c_str(); e.nShow = SW_SHOWNORMAL; // its own manifest asks for an administrator if it needs one
    if (ShellExecuteExW(&e) || GetLastError() == ERROR_CANCELLED) return {};
    return L"The uninstaller did not start. " + errorText(HRESULT_FROM_WIN32(GetLastError()));
}
bool removePackage(const std::wstring& fullName, std::wstring& error) {
    try {
        auto r = winrt::Windows::Management::Deployment::PackageManager().RemovePackageAsync(fullName).get();
        if (SUCCEEDED(r.ExtendedErrorCode())) return true;
        error = r.ErrorText();
    } catch (const winrt::hresult_error& e) { error = e.message(); }
    return false;
}

// ---- Storage and this PC ---------------------------------------------------------------

std::vector<Drive> drives() {
    std::vector<Drive> out;
    wchar_t all[512] = {};
    GetLogicalDriveStringsW(511, all);
    for (auto* d = all; *d; d += wcslen(d) + 1) {
        UINT t = GetDriveTypeW(d);
        ULARGE_INTEGER f, n;
        if ((t != DRIVE_FIXED && t != DRIVE_REMOVABLE) || !GetDiskFreeSpaceExW(d, nullptr, &n, &f)) continue; // a network drive can take long to answer
        wchar_t label[64] = {}, fs[32] = {};
        GetVolumeInformationW(d, label, 64, nullptr, nullptr, nullptr, fs, 32);
        out.push_back({ d, *label ? label : t == DRIVE_FIXED ? L"Local Disk" : L"Removable Disk", fs, n.QuadPart, f.QuadPart });
    }
    return out;
}
Bin recycleBin() { SHQUERYRBINFO q{ sizeof q }; if (FAILED(SHQueryRecycleBinW(nullptr, &q))) return {}; return { static_cast<uint64_t>(q.i64Size), static_cast<uint64_t>(q.i64NumItems) }; }

Pc pc() {
    Pc p;
    wchar_t b[256];
    DWORD n = 256;
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, b, &n)) p.name = b;
    const std::wstring nt = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    OSVERSIONINFOW v{ sizeof v };
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (auto f = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) f(&v);
    auto name = text(HKEY_LOCAL_MACHINE, nt, L"ProductName");
    if (v.dwBuildNumber >= 22000 && name.rfind(L"Windows 10", 0) == 0) name.replace(0, 10, L"Windows 11"); // the value was never changed
    p.windows = name + L" " + text(HKEY_LOCAL_MACHINE, nt, L"DisplayVersion") + format(L" (%lu.%lu)", v.dwBuildNumber, number(HKEY_LOCAL_MACHINE, nt, L"UBR", 0));
    p.cpu = trim(text(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
    ULONGLONG kb = 0;
    if (GetPhysicallyInstalledSystemMemory(&kb)) p.memory = format(L"%.0f GB", kb / 1048576.0);
    else { MEMORYSTATUSEX m{ sizeof m }; GlobalMemoryStatusEx(&m); p.memory = format(L"%.0f GB", m.ullTotalPhys / 1073741824.0); }
    com_ptr<IDXGIFactory1> f;
    com_ptr<IDXGIAdapter1> a;
    DXGI_ADAPTER_DESC1 d;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), f.put_void())) && f->EnumAdapters1(0, a.put()) == S_OK && SUCCEEDED(a->GetDesc1(&d))) p.graphics = d.Description;
    SYSTEM_INFO s;
    GetNativeSystemInfo(&s);
    p.type = s.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? L"64-bit, ARM" : L"64-bit, x64";
    return p;
}

} // namespace vt::sys
