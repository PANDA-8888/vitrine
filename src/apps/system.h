// What the Settings app reads from Windows and changes in it. Reads that can take a while are meant
// for a worker; everything here is for the current user and needs no administrator.
#pragma once
#include "../ui/base.h"
#include "../ui/gfx.h"

namespace vt::sys {

// ---- Network and Bluetooth
struct Adapter { std::wstring name, kind, address, gateway, dns, mac; uint64_t speed = 0; bool wireless = false; };
struct Network { bool online = false; std::wstring name; std::vector<Adapter> adapters; };
Network network();
enum class Radio { None, Off, On };
struct Radios { Radio wifi = Radio::None, bluetooth = Radio::None; };
Radios radios();
bool setRadio(bool bluetooth, bool on);
struct Device { std::wstring name; bool connected = false; };
std::vector<Device> bluetoothDevices();

// ---- Displays
struct Mode { DWORD w = 0, h = 0, hz = 0; bool operator==(const Mode&) const = default; };
struct Display { std::wstring device, name; Mode now; std::vector<Mode> modes; RECT r{}; bool primary = false; int percent = 100; HMONITOR monitor = nullptr; };
std::vector<Display> displays();
bool setMode(const std::wstring& device, const Mode& m, bool keep); // without keep it lasts until the next change or sign-in
// Brightness through the cable of an external display. Slow, and many displays do not answer.
std::optional<int> brightness(HMONITOR m);
void setBrightness(HMONITOR m, int percent);

// ---- Sound
struct Endpoint { std::wstring id, name; bool isDefault = false; float volume = 0; bool muted = false; };
struct Voice { DWORD pid = 0; std::wstring key, name; float volume = 1; bool muted = false; };
std::vector<Endpoint> endpoints(bool input);
bool setDefaultEndpoint(const std::wstring& id);
void setVolume(const std::wstring& endpoint, std::optional<float> v, std::optional<bool> mute);
std::vector<Voice> voices();
void setVoice(const std::wstring& key, std::optional<float> v, std::optional<bool> mute);

// ---- Appearance
bool darkApps();
void setDark(bool dark);
std::wstring wallpaper();
bool setWallpaper(const std::wstring& path);

// ---- Power: seconds until the screen or the PC sleeps, 0 for never
struct Sleep { DWORD screen = 0, pc = 0; bool ok = false; };
Sleep sleepTimes(bool battery);
bool setSleep(bool battery, std::optional<DWORD> screen, std::optional<DWORD> pc);
std::wstring planName();

// ---- Apps
struct Program { std::wstring name, publisher, version, uninstall, package; uint64_t size = 0; };
std::vector<Program> programs();
std::wstring uninstall(HWND owner, const Program& p); // starts the app's own uninstaller; says what went wrong
bool removePackage(const std::wstring& fullName, std::wstring& error); // on a worker

// ---- Storage and this PC
struct Drive { std::wstring root, name, kind; uint64_t total = 0, free = 0; };
std::vector<Drive> drives();
struct Bin { uint64_t bytes = 0, items = 0; };
Bin recycleBin();
struct Pc { std::wstring name, windows, cpu, memory, graphics, type; };
Pc pc();

} // namespace vt::sys
