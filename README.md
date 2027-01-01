# Vitrine

A native glass desktop shell for Windows 11: a dock, a slim top bar with a live island, snap targets for real windows, a file manager and desktop widgets. C++20, Win32 and Windows Composition. No browser runtime, no background services.

### [⬇ Download the latest installer for Windows 11 x64](https://github.com/PANDA-8888/vitrine/releases/latest)

Get `Vitrine-<version>-x64-setup.exe` from the release page. `SHA256SUMS.txt` beside it holds the checksum.

> The installer is not code signed yet, so Windows SmartScreen may say "Windows protected your PC". Compare the checksum, then choose **More info** and **Run anyway** if you want to go on.

![The dock, the top bar and the settings window in glass over a blue wallpaper](docs/images/settings.png)

![The open island with processor and memory use](docs/images/island.png)

## What it does

- **Dock.** Start, pinned and running apps and a compact tray in one glass band. Launch, switch, drag to reorder, pin, unpin or hide. Running, active and minimized apps each have their own marker.
- **Start.** Searches and launches the apps that are really installed.
- **Top bar and island.** Menus, sound, network, battery, date and time. The island in the centre opens into media, timer, system and widget modules. You choose which modules it has, their order and what it shows when closed.
- **Media.** Lists every Windows media session, switches between them and controls playback.
- **Snap targets.** Drag any window to see targets and an exact preview. Drop on a target to apply it. Drop anywhere else for an ordinary move.
- **Files.** Tabs, favorites, breadcrumbs, previews, real file operations with progress and the Recycle Bin. Search uses the Windows index and scans folders that are not indexed.
- **Widgets.** Place, resize, configure, import, export and share. [Make your own](docs/WIDGETS.md) with JSON and images. Widgets cannot run code.
- **Follows Windows.** Light and dark, high contrast, reduced motion and reduced transparency. Settings can also keep the panels always glass or always solid. Everything works from the keyboard.

| Shortcut | Action |
| --- | --- |
| Ctrl+Alt+Space | Start (Ctrl+Alt+S if another app already uses it) |
| Ctrl+Alt+I | Island |
| Ctrl+Alt+D | Dock |
| Ctrl+Alt+M | Bar menus |
| Ctrl+Alt+F | Search files |

## Install

Run the installer. It needs no administrator rights and installs for your account only. Vitrine runs beside Explorer: it hides the Windows taskbar while it is open and brings it back when you quit. Starting at sign-in is optional.

To leave, open the logo menu on the bar and choose Quit, or uninstall Vitrine in Windows Settings under Apps.

## Supported editions

| | Home | Pro, Enterprise, Education, IoT Enterprise |
| --- | --- | --- |
| Beside Explorer (normal install) | Yes | Yes |
| Instead of Explorer at sign-in (optional, experimental) | No | Yes |

Windows 11 x64 only. The sign-in replacement uses the documented *Custom User Interface* policy, which Windows Home does not apply. It asks for administrator approval once. The Windows sign-in screen and administrator prompts are never replaced.

## Recovery

If Vitrine crashes, its guard process puts the taskbar back and restarts it. After three crashes in five minutes it stops trying and leaves you with Explorer.

To get Explorer back yourself, use any of these:

1. Open **Restore Explorer (Vitrine recovery)** from the Start menu.
2. Press Ctrl+Shift+Esc, choose **Run new task** and enter
   `%LOCALAPPDATA%\Programs\Vitrine\VitrineGuard.exe --restore`
3. If Vitrine replaces Explorer at sign-in, hold **Shift** while you sign in.

More detail is in [docs/RECOVERY.md](docs/RECOVERY.md).

## Status

This is an early version. [docs/TESTING.md](docs/TESTING.md) says what has been tested and on what. [docs/PERFORMANCE.md](docs/PERFORMANCE.md) has the budgets and measurements.

Known gaps:

- The Windows key still opens the Windows Start menu. Use Ctrl+Alt+Space.
- The dock and bar are on the main screen only. Snap targets work on every screen.
- In sign-in replacement mode, notification icons and toast notifications are not available.
- The rest of Windows, such as Settings and app windows, keeps its own look.

## Build

Visual Studio 2022 or later with the C++ desktop workload and a Windows 11 SDK:

```
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

Programs land in `build\bin`. The installer is built with [Inno Setup](https://jrsoftware.org/isinfo.php): `iscc installer\vitrine.iss`.

`tests\run-e2e.ps1` installs Vitrine and drives it with real apps, mouse and keyboard. Run it on a spare machine.

## License

[MIT](LICENSE). Includes [miniz](third_party/miniz/LICENSE), also MIT.
