# Testing

Every push builds Vitrine, installs it from its installer on two fresh machines and drives it there with real mouse and keyboard input and real apps ([workflow](../.github/workflows/build.yml), [checks](../tests/e2e.cpp)). A release stays a draft until the installer downloaded from it has passed the same run.

| Machine | What it stands for |
| --- | --- |
| Windows 11 Enterprise, build 26200, Arm | A real Windows 11 desktop. It runs the x64 build under emulation. |
| Windows Server 2025, build 26100, x64 | Native x64, but a server edition |

Neither has a graphics card, a second screen, sound, Wi-Fi or a battery. GitHub offers no clean x64 Windows 11 machine.

## What passes on both

1 January 2027: 69 of 69 desktop checks on each machine, the install and uninstall checks, and the unit tests.

- dock, bar and island open
- recovery guard is running
- Windows taskbar is hidden
- dock shows installed pinned apps
- bar and dock reserve screen space
- Start opens from the dock
- Start lists installed apps
- search narrows the list to 1
- Notepad launches from search
- Start closes after launching
- Notepad appears in the dock
- dock marks the active app
- clicking the active app minimizes it, and the dock shows that
- clicking again restores and focuses it
- dock context menu opens
- an app can be hidden while it runs
- the hidden app is saved
- settings open
- a hidden app can be shown again from settings
- dragging reorders the dock
- the order is saved
- snap targets appear during a drag and do not take focus
- left half
- targets disappear after the drop
- bottom right quarter
- dropping outside finishes the ordinary move
- Escape cancels the drag without snapping
- Windows edge docking is paused, so each drag has one outcome
- the maximize target maximizes
- the island expands when clicked
- the open island takes keyboard focus
- a timer starts from the island
- Ctrl+Tab changes module
- Escape collapses the island
- Ctrl+Alt+I opens the island
- both media sessions are discovered
- switching sessions shows the other player
- pause reaches the player and its state comes back
- next track reaches the player
- the control panel opens from the bar
- the calendar opens from the clock
- bar menus open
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
- search stays inside the chosen folder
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

- A real graphics card: the look of the live blur, GPU memory and smoothness
- Two or more screens, and screens with different scaling
- Replacing Explorer at a real sign-in, and holding Shift to skip it
- Sound, Wi-Fi, Bluetooth and battery controls with real hardware
- High contrast, reduced motion and reduced transparency, beyond reading the code
- A screen reader session, although every check above finds controls through UI Automation
- A clean Windows 11 installation on x64
