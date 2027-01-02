#include "hub.h"
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <winrt/windows.media.control.h>
#include <winrt/windows.networking.connectivity.h>
#include <winrt/windows.storage.streams.h>
#include <shcore.h>

namespace vt {

using namespace winrt;
namespace wmc = winrt::Windows::Media::Control;
namespace net = winrt::Windows::Networking::Connectivity;

double MediaSession::now() const {
    double p = position + (playing ? (GetTickCount64() - stamp) / 1000.0 : 0);
    return duration > 0 ? std::min(p, duration) : p;
}

double TimerState::remaining() const {
    return running ? std::max(0.0, left - (GetTickCount64() - started) / 1000.0) : left;
}

// ---- Audio -----------------------------------------------------------------------------

struct AudioEvents : implements<AudioEvents, IAudioEndpointVolumeCallback, IMMNotificationClient> {
    std::function<void(bool deviceChanged)> changed;
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) noexcept override { post([c = changed] { c(false); }); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) noexcept override {
        if (flow == eRender && role == eMultimedia) post([c = changed] { c(true); });
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) noexcept override { return S_OK; }
};

// Spotify frames its covers: plain bands at both sides and its own name below. Only the cover is wanted.
static Pixels bareCover(const std::wstring& app, Pixels p) {
    if (!p || lower(app).find(L"spotify") == std::wstring::npos || p->w != p->h || p->w < 64) return p;
    int left = p->w * 33 / 300, side = p->w * 234 / 300;
    auto at = [&](int x, int y) { return p->px[static_cast<size_t>(y) * p->w + x]; };
    for (int y = 2; y < p->h - 2; y += 7) for (int x : { 2, left / 2, p->w - 1 - left / 2, p->w - 3 }) {
        uint32_t a = at(x, y), b = at(2, 2);
        for (int k = 0; k < 32; k += 8) if (std::abs(static_cast<int>(a >> k & 255) - static_cast<int>(b >> k & 255)) > 6) return p; // no frame here
    }
    auto out = std::make_shared<lens::Image>();
    out->w = out->h = side;
    out->px.resize(static_cast<size_t>(side) * side);
    for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) out->px[static_cast<size_t>(y) * side + x] = at(left + x, y);
    return out;
}

struct Hub::Impl {
    com_ptr<IMMDeviceEnumerator> devices;
    com_ptr<IAudioEndpointVolume> endpoint;
    com_ptr<IAudioMeterInformation> meter;
    com_ptr<AudioEvents> audioEvents;

    event_token network{};
    bool networkOn = false;

    wmc::GlobalSystemMediaTransportControlsSessionManager manager{ nullptr };
    event_token sessionsChanged{}, currentChanged{};
    std::vector<wmc::GlobalSystemMediaTransportControlsSession> live;
    struct Tokens { event_token a, b, c; };
    std::vector<Tokens> tokens;
    bool mediaOn = false, mediaBusy = false, mediaAgain = false;

    FILETIME idle{}, kernel{}, user{};
};

Hub& Hub::get() { static Hub* h = new Hub; return *h; }
Hub::Hub() : impl_(std::make_unique<Impl>()) {}

static std::wstring appName(const std::wstring& aumid) {
    com_ptr<IShellItem> item;
    PWSTR n = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHCreateItemFromParsingName((L"shell:AppsFolder\\" + aumid).c_str(), nullptr, __uuidof(IShellItem), item.put_void())) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &n)) && n) s = n;
    CoTaskMemFree(n);
    if (s.empty()) { // plain executables report their file name
        s = aumid.substr(aumid.find_last_of(L'\\') + 1);
        if (auto dot = lower(s).rfind(L".exe"); dot != std::wstring::npos) s.resize(dot);
        if (!s.empty()) s[0] = static_cast<wchar_t>(towupper(s[0]));
    }
    return s;
}

// ---- Subscriptions ---------------------------------------------------------------------

Hub::Token Hub::subscribe(std::set<std::string> providers, std::function<void(const std::string&)> changed) {
    int id = next_++;
    subs_[id] = std::make_shared<Subscriber>(Subscriber{ std::move(providers), std::move(changed) });
    update();
    return Token(nullptr, [this, id](void*) { subs_.erase(id); update(); });
}

int Hub::consumers(const std::string& p) const {
    return static_cast<int>(std::count_if(subs_.begin(), subs_.end(), [&](auto& s) { return s.second->providers.count(p); }));
}
bool Hub::sampling(const std::string& p) const { return running_.count(p) != 0; }

void Hub::notify(const std::string& p) {
    auto copy = subs_;
    for (auto& [id, s] : copy) if (subs_.count(id) && s->providers.count(p)) s->changed(p);
}

void Hub::update() {
    std::set<std::string> want;
    for (auto& [id, s] : subs_) want.insert(s->providers.begin(), s->providers.end());
    auto starts = [&](const char* p) { return want.count(p) && !running_.count(p); };
    auto stops = [&](const char* p) { return !want.count(p) && running_.count(p); };
    auto& im = *impl_;
    bool startClock = starts("clock"), stopClock = stops("clock"), startSystem = starts("system"), stopSystem = stops("system");
    bool startBattery = starts("battery"), stopBattery = stops("battery"), startVolume = starts("volume"), stopVolume = stops("volume");
    bool startNet = starts("network"), stopNet = stops("network"), startMedia = starts("media"), stopMedia = stops("media");
    bool startSeconds = starts("seconds"), stopSeconds = stops("seconds"), timerChanged = starts("timer") || stops("timer");
    running_ = want;

    if (startClock) tickClock();
    if (stopClock) clock_.stop();
    if (startSeconds) seconds_.start(1000, [this] { notify("seconds"); });
    if (stopSeconds) seconds_.stop();
    if (timerChanged) armTimer();
    if (startSystem) { im.idle = im.kernel = im.user = {}; sampleSystem(); system_.start(2000, [this] { sampleSystem(); notify("system"); }, true, 500); }
    if (stopSystem) system_.stop();
    if (startBattery) { sampleBattery(); batteryTimer_.start(60000, [this] { powerChanged(); }, true, 15000); }
    if (stopBattery) batteryTimer_.stop();

    if (startVolume) {
        auto refresh = [this](bool device) {
            auto& i = *impl_;
            if (device || !i.endpoint) {
                if (i.endpoint) i.endpoint->UnregisterControlChangeNotify(i.audioEvents.get());
                i.endpoint = nullptr;
                i.meter = nullptr;
                audioDevice.clear();
                com_ptr<IMMDevice> d;
                if (i.devices && SUCCEEDED(i.devices->GetDefaultAudioEndpoint(eRender, eMultimedia, d.put())) &&
                    SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, i.endpoint.put_void()))) {
                    i.endpoint->RegisterControlChangeNotify(i.audioEvents.get());
                    d->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, i.meter.put_void());
                    com_ptr<IPropertyStore> ps;
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, ps.put())) && SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) audioDevice = v.pwszVal;
                    PropVariantClear(&v);
                }
            }
            hasAudio = i.endpoint != nullptr;
            BOOL m = FALSE;
            if (hasAudio) { i.endpoint->GetMasterVolumeLevelScalar(&volume); i.endpoint->GetMute(&m); }
            muted = m;
            notify("volume");
        };
        if (!im.devices && SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), im.devices.put_void()))) {
            im.audioEvents = make_self<AudioEvents>();
            im.audioEvents->changed = refresh;
            im.devices->RegisterEndpointNotificationCallback(im.audioEvents.get());
        }
        refresh(true);
    }
    if (stopVolume && im.devices) {
        if (im.endpoint) im.endpoint->UnregisterControlChangeNotify(im.audioEvents.get());
        im.devices->UnregisterEndpointNotificationCallback(im.audioEvents.get());
        im.endpoint = nullptr;
        im.meter = nullptr;
        im.devices = nullptr;
        im.audioEvents = nullptr;
    }

    if (startNet) {
        auto refresh = [this] {
            background([this] {
                bool on = false;
                std::wstring name;
                std::string kind = "offline";
                try {
                    if (auto p = net::NetworkInformation::GetInternetConnectionProfile()) {
                        on = p.GetNetworkConnectivityLevel() != net::NetworkConnectivityLevel::None;
                        name = p.ProfileName();
                        kind = !on ? "offline" : p.IsWlanConnectionProfile() ? "wifi" : "ethernet";
                    }
                } catch (const hresult_error&) {}
                post([=, this] { online = on; networkName = name; networkKind = kind; notify("network"); });
            });
        };
        try { im.network = net::NetworkInformation::NetworkStatusChanged([refresh](auto&&) { refresh(); }); im.networkOn = true; } catch (const hresult_error&) {}
        refresh();
    }
    if (stopNet && im.networkOn) { net::NetworkInformation::NetworkStatusChanged(im.network); im.networkOn = false; }

    if (startMedia) {
        im.mediaOn = true;
        struct Refresh {
            static void run(Hub* h) {
                auto& i = *h->impl_;
                if (!i.mediaOn || !i.manager) return;
                if (i.mediaBusy) { i.mediaAgain = true; return; }
                i.mediaBusy = true;
                std::wstring chosen = h->selected_;
                std::map<std::wstring, std::pair<std::wstring, Pixels>> known;
                for (auto& s : h->sessions) known[s.id] = { s.title + L"\n" + s.artist, s.art };
                background([h, manager = i.manager, chosen, known] {
                    std::vector<MediaSession> out;
                    std::vector<wmc::GlobalSystemMediaTransportControlsSession> live;
                    std::wstring current;
                    try {
                        if (auto c = manager.GetCurrentSession()) current = c.SourceAppUserModelId();
                        for (auto s : manager.GetSessions()) {
                            try {
                                MediaSession m;
                                m.id = s.SourceAppUserModelId();
                                m.app = appName(m.id);
                                auto info = s.GetPlaybackInfo();
                                m.playing = info.PlaybackStatus() == wmc::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                                auto c = info.Controls();
                                m.canToggle = c.IsPlayPauseToggleEnabled() || c.IsPlayEnabled() || c.IsPauseEnabled();
                                m.canNext = c.IsNextEnabled();
                                m.canPrevious = c.IsPreviousEnabled();
                                auto t = s.GetTimelineProperties();
                                m.duration = std::chrono::duration<double>(t.EndTime() - t.StartTime()).count();
                                m.position = std::chrono::duration<double>(t.Position() - t.StartTime()).count();
                                m.stamp = GetTickCount64();
                                if (m.playing && t.LastUpdatedTime().time_since_epoch().count() > 0) {
                                    double age = std::chrono::duration<double>(clock::now() - t.LastUpdatedTime()).count();
                                    if (age > 0 && age < 86400) m.position += age;
                                }
                                m.canSeek = c.IsPlaybackPositionEnabled() && m.duration > 0;
                                auto p = s.TryGetMediaPropertiesAsync().get();
                                m.title = p.Title();
                                m.artist = p.Artist().empty() ? p.AlbumArtist() : p.Artist();
                                auto k = known.find(m.id);
                                if (k != known.end() && k->second.first == m.title + L"\n" + m.artist && k->second.second) m.art = k->second.second;
                                else if (auto ref = p.Thumbnail()) {
                                    auto stream = ref.OpenReadAsync().get();
                                    com_ptr<IStream> com;
                                    if (SUCCEEDED(CreateStreamOverRandomAccessStream(static_cast<::IUnknown*>(get_abi(stream)), __uuidof(IStream), com.put_void()))) m.art = bareCover(m.id, pixelsFromStream(com.get(), 256));
                                }
                                out.push_back(std::move(m));
                                live.push_back(s);
                            } catch (const hresult_error&) {} // the player closed while being read
                        }
                    } catch (const hresult_error& e) { log(L"media sessions: %08X", static_cast<unsigned>(e.code())); }
                    post([h, out, live, current] {
                        auto& im2 = *h->impl_;
                        im2.mediaBusy = false;
                        if (!im2.mediaOn) return;
                        for (size_t n = 0; n < im2.live.size(); ++n) try {
                            im2.live[n].PlaybackInfoChanged(im2.tokens[n].a);
                            im2.live[n].MediaPropertiesChanged(im2.tokens[n].b);
                            im2.live[n].TimelinePropertiesChanged(im2.tokens[n].c);
                        } catch (const hresult_error&) {}
                        im2.live = live;
                        im2.tokens.clear();
                        auto again = [h](auto&&, auto&&) { post([h] { run(h); }); };
                        for (auto& s : im2.live) im2.tokens.push_back({ s.PlaybackInfoChanged(again), s.MediaPropertiesChanged(again), s.TimelinePropertiesChanged(again) });
                        h->sessions = out;
                        // The system's current session leads unless the user picked another one.
                        std::stable_sort(h->sessions.begin(), h->sessions.end(), [&](auto& a, auto& b) { return (a.id == current) > (b.id == current); });
                        h->notify("media");
                        if (std::exchange(im2.mediaAgain, false)) run(h);
                    });
                });
            }
        };
        if (im.manager) Refresh::run(this);
        else background([this] {
            try {
                auto m = wmc::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                post([this, m] {
                    auto& i = *impl_;
                    if (i.manager) return;
                    i.manager = m;
                    i.sessionsChanged = m.SessionsChanged([this](auto&&, auto&&) { post([this] { Refresh::run(this); }); });
                    i.currentChanged = m.CurrentSessionChanged([this](auto&&, auto&&) { post([this] { Refresh::run(this); }); });
                    Refresh::run(this);
                });
            } catch (const hresult_error& e) { log(L"media sessions are not available: %08X %s", static_cast<unsigned>(e.code()), e.message().c_str()); }
        });
    }
    if (stopMedia) im.mediaOn = false;
}

// ---- Sources ---------------------------------------------------------------------------

void Hub::tickClock() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    UINT wait = (60 - t.wSecond) * 1000 - t.wMilliseconds + 20;
    clock_.start(wait, [this] { notify("clock"); tickClock(); }, false);
}
void Hub::timeChanged() { if (running_.count("clock")) { tickClock(); notify("clock"); } }

void Hub::sampleSystem() {
    auto& im = *impl_;
    FILETIME i, k, u;
    auto q = [](FILETIME f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    if (GetSystemTimes(&i, &k, &u)) {
        uint64_t busy = (q(k) - q(im.kernel)) + (q(u) - q(im.user)), idle = q(i) - q(im.idle);
        if (q(im.kernel) && busy) cpu = std::clamp(1 - static_cast<float>(idle) / busy, 0.f, 1.f);
        im.idle = i; im.kernel = k; im.user = u;
    }
    MEMORYSTATUSEX m{ sizeof m };
    if (GlobalMemoryStatusEx(&m)) {
        memoryTotal = static_cast<double>(m.ullTotalPhys);
        memoryUsed = memoryTotal - static_cast<double>(m.ullAvailPhys);
        memory = static_cast<float>(memoryUsed / std::max(1.0, memoryTotal));
    }
    wchar_t win[MAX_PATH] = L"C:\\";
    GetWindowsDirectoryW(win, MAX_PATH);
    win[3] = 0;
    ULARGE_INTEGER avail, total;
    if (GetDiskFreeSpaceExW(win, &avail, &total, nullptr)) { diskFree = static_cast<double>(avail.QuadPart); diskTotal = static_cast<double>(total.QuadPart); }
    auto keep = [](std::vector<float>& h, float v) { h.push_back(v); if (h.size() > 60) h.erase(h.begin()); };
    keep(cpuHistory, cpu);
    keep(memoryHistory, memory);
}

void Hub::sampleBattery() {
    SYSTEM_POWER_STATUS s{};
    if (!GetSystemPowerStatus(&s)) return;
    hasBattery = s.BatteryFlag != 255 && !(s.BatteryFlag & 128) && s.BatteryLifePercent <= 100;
    battery = hasBattery ? s.BatteryLifePercent / 100.f : 0;
    charging = s.ACLineStatus == 1;
    saver = s.SystemStatusFlag == 1;
    batteryMinutes = s.BatteryLifeTime == static_cast<DWORD>(-1) ? -1 : static_cast<int>(s.BatteryLifeTime / 60);
}
void Hub::powerChanged() { if (running_.count("battery")) { sampleBattery(); notify("battery"); } }

void Hub::setVolume(float v) {
    auto& e = impl_->endpoint;
    if (!e) return;
    e->SetMasterVolumeLevelScalar(std::clamp(v, 0.f, 1.f), nullptr);
    if (muted && v > 0) e->SetMute(FALSE, nullptr);
}
float Hub::loudness() const {
    float v = 0;
    return impl_->meter && SUCCEEDED(impl_->meter->GetPeakValue(&v)) ? v : 0;
}
void Hub::setMuted(bool m) { if (impl_->endpoint) impl_->endpoint->SetMute(m, nullptr); }

const MediaSession* Hub::media() const {
    for (auto& s : sessions) if (s.id == selected_) return &s;
    return sessions.empty() ? nullptr : &sessions.front();
}
void Hub::selectMedia(const std::wstring& id) { selected_ = id; notify("media"); }

void Hub::mediaCommand(const std::string& cmd, double v) {
    auto* m = media();
    if (!m) return;
    for (auto& s : impl_->live) {
        try {
            if (s.SourceAppUserModelId() != m->id) continue;
            if (cmd == "toggle") s.TryTogglePlayPauseAsync();
            else if (cmd == "next") s.TrySkipNextAsync();
            else if (cmd == "previous") s.TrySkipPreviousAsync();
            else if (cmd == "seek") s.TryChangePlaybackPositionAsync(static_cast<int64_t>(v * 1e7));
        } catch (const hresult_error& e) { log(L"media command failed: %08X", static_cast<unsigned>(e.code())); }
        return;
    }
}

// ---- Countdown timer -------------------------------------------------------------------

void Hub::armTimer() {
    timerEnd_.stop();
    timerTick_.stop();
    if (!timer.running) return;
    timerEnd_.start(static_cast<UINT>(timer.remaining() * 1000) + 1, [this] {
        timer.left = 0;
        timer.running = false;
        timer.rang = true;
        MessageBeep(MB_ICONASTERISK);
        armTimer();
        notify("timer");
    }, false, 10);
    if (running_.count("timer")) timerTick_.start(1000, [this] { notify("timer"); });
}
void Hub::startTimer(double s) { timer = { true, true, false, s, s, GetTickCount64() }; armTimer(); notify("timer"); }
void Hub::toggleTimer() {
    if (timer.running) { timer.left = timer.remaining(); timer.running = false; }
    else { if (timer.left <= 0) timer.left = timer.total; timer.running = timer.active = true; timer.rang = false; timer.started = GetTickCount64(); }
    armTimer();
    notify("timer");
}
void Hub::resetTimer() { timer = { false, false, false, timer.total, timer.total, 0 }; armTimer(); notify("timer"); }

void Hub::shutdown() { subs_.clear(); update(); }

// ---- Values for widget bindings --------------------------------------------------------

Json Hub::value(const std::string& path) const {
    size_t dot = path.find('.');
    std::string p = path.substr(0, dot), f = dot == std::string::npos ? "" : path.substr(dot + 1);
    if (p == "clock") {
        SYSTEMTIME t;
        GetLocalTime(&t);
        auto date = [&](const wchar_t* fmt, DWORD flags = 0) { wchar_t b[80] = {}; GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, flags, &t, fmt, b, 80, nullptr); return narrow(b); };
        if (f == "time") { wchar_t b[40] = {}; GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, b, 40); return narrow(b); }
        if (f == "seconds") return t.wSecond;
        if (f == "hour") return t.wHour;
        if (f == "minute") return t.wMinute;
        if (f == "day") return t.wDay;
        if (f == "weekday") return date(L"dddd");
        if (f == "month") return date(L"MMMM");
        if (f == "year") return t.wYear;
        if (f == "date") return date(nullptr, DATE_LONGDATE);
        if (f == "dayProgress") return (t.wHour * 60 + t.wMinute) / 1440.0;
    } else if (p == "battery") {
        if (f == "present") return hasBattery;
        if (f == "level") return static_cast<double>(battery);
        if (f == "charging") return charging;
        if (f == "saver") return saver;
        if (f == "remaining") return std::max(0, batteryMinutes) * 60;
    } else if (p == "system") {
        if (f == "cpu") return static_cast<double>(cpu);
        if (f == "memory") return static_cast<double>(memory);
        if (f == "memoryUsed") return memoryUsed;
        if (f == "memoryTotal") return memoryTotal;
        if (f == "disk") return diskTotal > 0 ? 1 - diskFree / diskTotal : 0;
        if (f == "diskFree") return diskFree;
        if (f == "uptime") return GetTickCount64() / 1000.0;
    } else if (p == "network") {
        if (f == "connected") return online;
        if (f == "name") return narrow(networkName);
        if (f == "kind") return networkKind;
    } else if (p == "media") {
        auto* m = media();
        if (f == "active") return m != nullptr;
        if (!m) return {};
        if (f == "title") return narrow(m->title);
        if (f == "artist") return narrow(m->artist);
        if (f == "app") return narrow(m->app);
        if (f == "playing") return m->playing;
        if (f == "position") return m->now();
        if (f == "duration") return m->duration;
        if (f == "progress") return m->duration > 0 ? m->now() / m->duration : 0;
    } else if (p == "timer") {
        if (f == "active") return timer.active;
        if (f == "running") return timer.running;
        if (f == "remaining") return std::ceil(timer.remaining());
        if (f == "total") return timer.total;
        if (f == "progress") return timer.total > 0 ? 1 - timer.remaining() / timer.total : 0;
    }
    return {};
}

} // namespace vt
