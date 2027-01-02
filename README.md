# Vitrine

A native desktop shell for Windows 11 with the calm look and motion of a Mac: a menu bar with a notch, a dock that stays out of the way, snap targets for real windows, a file manager and desktop widgets. C++20, Win32 and Windows Composition. No browser runtime, no background services.

### [⬇ Download the latest installer for Windows 11 x64](https://github.com/PANDA-8888/vitrine/releases/latest)

Get the `.exe` file under **Assets** on the release page. `SHA256SUMS.txt` beside it holds the checksum.

> The installer is not code signed yet, so Windows SmartScreen may say "Windows protected your PC". Compare the checksum, then choose **More info** and **Run anyway** if you want to go on.

![The desktop with the menu bar, the notch and the raised dock](docs/images/dock.png)

![The open notch with a song and its time line](docs/images/notch.png)

![The calendar panel over the desktop](docs/images/calendar.png)

![Settings, Text Editor, Activity Monitor, Photos and Calculator](docs/images/apps.png)

## What it does

- **Dock.** Hidden until the pointer rests at the bottom edge, then it slides up and its icons grow under the pointer. Launch, switch, drag to reorder, pin or hide. Running and minimized apps each have their own marker. It can also stay visible.
- **Menu bar.** Its text floats on the wallpaper, and it becomes a frosted band over a maximized app. It has the Windows menu, menus for the app in front, sound, network, battery, controls and the clock with its calendar.
- **Notch.** A black notch in the middle of the bar. It shows the cover and moving sound waves of playing music, a running timer, and for a moment a changed volume or a plugged-in charger. It grows into a panel with media, timer, system and widget pages when clicked. You choose the pages.
- **Full screen.** When an app is maximized or full screen, the bar and the notch slide away. They come back when the pointer rests at the top edge.
- **Start.** Searches and launches the apps that are really installed.
- **Media.** Lists every Windows media session, switches between them and controls playback.
- **Snap targets.** Drag any window to see targets and an exact preview. Drop on a target to apply it. Drop anywhere else for an ordinary move.
- **Files.** Tabs, favorites, breadcrumbs, previews, real file operations with progress and the Recycle Bin. Search uses the Windows index and scans folders that are not indexed.
- **Apps in place of the Windows ones.** Files, Settings, Text Editor, Calculator, Photos and Activity Monitor take the place of File Explorer, Windows Settings, Notepad, Calculator, Photos and Task Manager in the dock and in Start. Folders and Win+E open in Files while Vitrine runs. Each app has a switch under Settings, Default Apps to go back to the Windows one. Nothing from Windows is removed.
- **Widgets.** Place, resize, configure, import, export and share. [Make your own](docs/WIDGETS.md) with JSON and images. Widgets cannot run code.
- **Follows Windows.** Light and dark, high contrast and reduced transparency. Movement can be turned off, or made to follow Windows' animation setting. Panels can be glass or solid. Glass turns on Windows' transparency effects while Vitrine runs, and puts them back as they were when it closes. Everything works from the keyboard.

| Shortcut | Action |
| --- | --- |
| Ctrl+Alt+Space | Start (Ctrl+Alt+S if another app already uses it) |
| Ctrl+Alt+I | Notch |
| Ctrl+Alt+D | Dock |
| Ctrl+Alt+M | Bar menus |
| Ctrl+Alt+F | Search files |

## Install

Run the installer. It needs no administrator rights and installs for your account only. Vitrine runs beside Explorer: it hides the Windows taskbar while it is open and brings it back when you quit. Starting at sign-in is optional.

To leave, open the Windows menu on the bar and choose **Return to the Windows Taskbar**, or uninstall Vitrine in Windows Settings under Apps.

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
- With a maximized window, the top right corner does not bring the bar back, because that is where its own close button is.
- The dock and bar are on the main screen only. Snap targets work on every screen.
- In sign-in replacement mode, notification icons and toast notifications are not available.
- The rest of Windows, such as other app windows, keeps its own look.
- Windows lets only you choose what opens a type of file. To open text files and pictures from everywhere in Vitrine's apps, choose them once under Settings, Default Apps, **Change what opens files**.
- Settings covers what people change often. For the rest it opens the right page of Windows' own Settings.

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

[MIT](LICENSE). Includes [miniz](third_party/miniz/LICENSE), also MIT, and the [Inter](third_party/inter/OFL.txt) typeface under the SIL Open Font License. Vitrine is not made by or connected to Microsoft or Apple.
