# Testing

Every push builds Vitrine, installs it from its installer on two fresh machines and drives it there with real mouse and keyboard input and real apps ([workflow](../.github/workflows/build.yml), [checks](../tests/e2e.cpp)). A release stays a draft until the installer downloaded from it has passed the same run.

| Machine | What it stands for |
| --- | --- |
| Windows 11 Enterprise, build 26200, Arm | A real Windows 11 desktop. It runs the x64 build under emulation. |
| Windows Server 2025, build 26100, x64 | Native x64, but a server edition |

Neither has a graphics card, a second screen, sound, Wi-Fi or a battery. GitHub offers no clean x64 Windows 11 machine. The server runs with Windows' transparency effects off, so both kinds of glass are exercised.

## On a real PC

This is about version 0.1.0. The new look and motion of 0.2.0 has not run on a real PC yet.

1 January 2027, Windows 11 Home 25H2 on x64 with a GeForce RTX 2080 Ti, a 4K screen at 150% and a second screen at 100%. The PC was in daily use, not a clean installation. Builds were release candidates of 0.1.0.

| Windows transparency effects | Result |
| --- | --- |
| Off | 77 of 77 desktop checks |
| On | 75 of 77. Widgets did not stay visible with Show desktop, so moving one failed too. This is fixed since, and not run again on this PC. |

- Live blur follows what is behind a panel. With transparency effects off, panels show the blurred wallpaper.
- Snapping across two screens with different scaling lands on the exact pixels.
- In the run with transparency effects off, the open island showed the wallpaper sharp behind its text. This is fixed since, and not run again on this PC.

## What passes on both

2 January 2027, version 0.2.0: 86 of 86 desktop checks on each machine, the install and uninstall checks, and the unit tests.

- dock, bar and notch open
- recovery guard is running
- Windows taskbar is hidden
- dock shows installed pinned apps
- the bar keeps its strip and the dock takes none
- the dock slides away by itself
- the dock rises when the pointer rests at the bottom edge
- the dock leaves when the pointer does
- Start opens from the dock
- Start lists installed apps: 178
- search narrows the list to 1
- Notepad launches from search
- Start closes after launching
- Notepad appears in the dock as 
- dock marks the active app
- clicking the active app minimizes it, and the dock shows that
- clicking again restores and focuses it
- dock context menu opens
- an app can be hidden while it runs
- the hidden app is saved
- settings open
- a hidden app can be shown again from settings
- settings leaves the dock when it closes
- dragging reorders the dock
- the order is saved
- snap targets appear during a drag and do not take focus
- left half
- targets disappear after the drop
- bottom right quarter: got 964,560 948x512
- dropping outside finishes the ordinary move
- Escape cancels the drag without snapping
- Windows edge docking is paused, so each drag has one outcome
- the maximize target maximizes
- a maximized window fills the screen and the bar and notch leave
- the bar and notch return when the pointer rests at the top edge
- the returned bar can be used
- the bar stays while its panel is open
- they leave again with the pointer
- they stay once the window is smaller again
- and the bar has its strip of the screen back
- maximizing without a drag hides them too
- a click beside the open notch shrinks it again
- the notch grows into its panel when clicked
- the open notch takes keyboard focus
- a timer starts from the notch
- Ctrl+Tab changes module
- Escape shrinks the notch
- Ctrl+Alt+I opens the notch
- both media sessions are discovered
- switching sessions shows the other player
- pause reaches the player and its state comes back
- next track reaches the player
- the tray button brings up Windows' notification icons
- the hidden icons open
- the Windows taskbar hides again afterwards
- the control panel opens from the bar
- the calendar opens from the clock
- bar menus open
- the light appearance can be chosen
- a widget package is imported
- widgets are placed on the desktop
- widgets show on the desktop when windows are minimized
- widgets stay visible with Show desktop
- a widget can be moved
- the file manager opens
- it lists real files and folders
- Enter opens a folder
- Alt+Left goes back
- copy and paste copies a file
- the copy appears in the list
- a new folder is made and ready to name
- inline rename works
- Delete moves the file to the Recycle Bin
- the Recycle Bin holds it
- a file added by another program appears
- search finds files in subfolders that are not indexed
- search stays inside the chosen folder: 2 results
- opening another folder adds a tab to the same window
- closing the window ends the process
- one shell process is running
- the taskbar comes back after a crash
- the guard restarts the shell after a crash
- recovery closes the shell
- recovery leaves Explorer's taskbar visible
- the taskbar's own auto-hide setting is restored
- Windows edge docking is restored

## Not tested yet

- Version 0.2.0 on a real graphics card, and its bar over games
- Glass over white windows on a real graphics card
- Screens that are connected or removed while Vitrine runs
- Replacing Explorer at a real sign-in, and holding Shift to skip it
- Sound, Wi-Fi, Bluetooth and battery controls with real hardware
- High contrast and reduced motion, beyond reading the code
- A screen reader session, although every check above finds controls through UI Automation
- A clean Windows 11 installation on x64
