// Live data for the bar, island and widgets. Each source runs only while something that is
// visible subscribes to it, and all subscribers share one sample.
#pragma once
#include "../ui/gfx.h"
#include <set>

namespace vt {

struct MediaSession {
    std::wstring id, app, title, artist;
    bool playing = false, canToggle = false, canNext = false, canPrevious = false, canSeek = false;
    double position = 0, duration = 0;
    ULONGLONG stamp = 0; // GetTickCount64 when position was read
    Pixels art;
    double now() const;
};

struct TimerState {
    bool active = false, running = false, rang = false;
    double total = 300, left = 300;
    ULONGLONG started = 0;
    double remaining() const;
};

class Hub {
public:
    static Hub& get();
    using Token = std::shared_ptr<void>;
    // Providers: clock, seconds, battery, system, network, volume, media, timer.
    [[nodiscard]] Token subscribe(std::set<std::string> providers, std::function<void(const std::string&)> changed);
    Json value(const std::string& path) const;
    int consumers(const std::string& provider) const;
    bool sampling(const std::string& provider) const;

    // Volume of the default output
    float volume = 0;
    bool muted = false, hasAudio = false;
    std::wstring audioDevice;
    float loudness() const; // the peak of what the default output plays right now, 0 to 1
    void setVolume(float v);
    void setMuted(bool m);

    bool online = false;
    std::wstring networkName;
    std::string networkKind = "offline"; // wifi, ethernet, offline

    bool hasBattery = false, charging = false, saver = false;
    float battery = 0;
    int batteryMinutes = -1;

    float cpu = 0, memory = 0;
    double memoryUsed = 0, memoryTotal = 0, diskFree = 0, diskTotal = 0;
    std::vector<float> cpuHistory, memoryHistory;

    std::vector<MediaSession> sessions;
    const MediaSession* media() const;
    void selectMedia(const std::wstring& id);
    void mediaCommand(const std::string& command, double value = 0); // toggle, next, previous, seek

    void seek(double seconds);

    TimerState timer;
    void startTimer(double seconds);
    void toggleTimer();
    void resetTimer();

    void powerChanged(); // WM_POWERBROADCAST
    void timeChanged();
    void shutdown();

private:
    struct Subscriber { std::set<std::string> providers; std::function<void(const std::string&)> changed; };
    struct Impl;
    Hub();
    void notify(const std::string& provider);
    void update(); // starts and stops sources to match the subscribers
    void sampleSystem();
    void sampleBattery();
    void tickClock();
    void armTimer();
    void sendSeek();
    std::map<int, std::shared_ptr<Subscriber>> subs_;
    int next_ = 1;
    std::set<std::string> running_;
    std::unique_ptr<Impl> impl_;
    std::wstring selected_;
    Timer clock_, seconds_, system_, batteryTimer_, timerEnd_, timerTick_;
};

} // namespace vt
