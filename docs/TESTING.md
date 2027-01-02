# Testing

Every push builds Vitrine, installs it from its installer on two fresh machines and drives it there with real mouse and keyboard input and real apps ([workflow](../.github/workflows/build.yml), [checks](../tests/e2e.cpp)). A release stays a draft until the installer downloaded from it has passed the same run.

| Machine | What it stands for |
| --- | --- |
| Windows 11 Enterprise, build 26200, Arm | A real Windows 11 desktop. It runs the x64 build under emulation. |
| Windows Server 2025, build 26100, x64 | Native x64, but a server edition |

Neither has a graphics card, a second screen, sound, Wi-Fi or a battery. GitHub offers no clean x64 Windows 11 machine. The server runs with Windows' transparency effects off, so both kinds of glass are exercised.

## On a real PC

This is about version 0.1.0. Later versions have not been through these tests on a real PC.

1 January 2027, Windows 11 Home 25H2 on x64 with a GeForce RTX 2080 Ti, a 4K screen at 150% and a second screen at 100%. The PC was in daily use, not a clean installation. Builds were release candidates of 0.1.0.

| Windows transparency effects | Result |
| --- | --- |
| Off | 77 of 77 desktop checks |
| On | 75 of 77. Widgets did not stay visible with Show desktop, so moving one failed too. This is fixed since, and not run again on this PC. |

- Live blur follows what is behind a panel. With transparency effects off, panels show the blurred wallpaper.
- Snapping across two screens with different scaling lands on the exact pixels.
- In the run with transparency effects off, the open island showed the wallpaper sharp behind its text. This is fixed since, and not run again on this PC.

## What passes

2 January 2027, version 0.5.0: 169 of 169 desktop checks on the x64 server and 168 of 168 on Windows 11 on Arm, the install and uninstall checks, and the unit tests. Windows' own animation setting is off during these tests, and Vitrine's movement is on. The music player in them is a small test program that answers slowly on purpose.

- dock, bar and notch open
- recovery guard is running
- Windows taskbar is hidden
- dock shows installed pinned apps
- the bar keeps its strip and the dock takes none
- the dock slides away by itself
- the dock rises when the pointer rests at the bottom edge
- the dock leaves when the pointer does
- Start opens from the dock
- Start lists installed apps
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
- left half: wanted 8,40 948x1032, got 8,40 948x1032
- targets disappear after the drop
- bottom right quarter: got 964,560 948x512
- dropping outside finishes the ordinary move: wanted 212,482 948x512, got 212,482 948x512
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
- the time line can be dragged
- a drag along the time line jumps once, on release
- the shell survives 25 fast drags in a row
- and it still answers at once
- play reaches the player
- the tray button brings up Windows' notification icons
- the hidden icons open
- the Windows taskbar hides again afterwards
- the control panel opens from the bar
- the calendar opens from the clock
- bar menus open
- with the volume open, a click on the clock opens the calendar
- and a click on the volume goes back
- a click on the Windows logo closes the volume and opens its menu
- the next click opens the menu of app
- the next click opens the menu of file
- the next click opens the menu of edit
- the next click opens the menu of view
- the next click opens the menu of go
- the next click opens the menu of menu
- the next click opens the menu of file
- a click on the clock closes a menu and opens the calendar
- a click on the notch closes the calendar and opens the notch
- a click on a menu closes the notch and opens the menu
- a second click closes the menu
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
- search stays inside the chosen folder
- opening another folder adds a tab to the same window
- closing the window ends the process
- one shell process is running
- the taskbar comes back after a crash
- a crash puts the transparency effects back too
- the guard restarts the shell after a crash
- and glass has its transparency effects again
- recovery closes the shell
- recovery leaves Explorer's taskbar visible
- the taskbar's own auto-hide setting is restored
- Windows edge docking is restored
- Windows transparency effects are as they were before, off
- transparency effects that were off are on while it runs and off after it closes
- transparency effects that were on are on while it runs and on after it closes

The apps in place of the Windows ones:

- the editor shows the file in a tab
- what is typed is saved with the line ends of the file
- the encoding of the file is kept
- undo works after saving
- unsaved text and open tabs are there again after a restart
- 12*(3+4) gives 84
- the calculator changes to Scientific: Mode
- the calculator changes to Programmer: Mode
- the calculator changes to Convert: Mode
- the close button fills the top right corner, as in Windows
- Photos shows the pictures of a folder
- a picture opens large
- the arrow key shows the next picture
- Activity Monitor lists what runs
- maximize, restore and minimize work from the buttons of the window
- search finds one process by its number
- it asks before it ends a program
- Force Quit ends it
- Settings shows its pages
- a slider changes the pointer speed in Windows
- search finds a setting
- Enter opens the first result
- a folder that another program opens is shown by Files
- Win+E opens Files
- the switch is there: replace:text
- the switch is there: replace:files
- switched off, the Windows app is back in the dock
- and folders open in Explorer again
- switched on, ours take their places again

## Not tested yet

- The test run on a real graphics card since version 0.1.0, and the bar over games
- The time line with Spotify and other real players
- Glass over white windows on a real graphics card
- Screens that are connected or removed while Vitrine runs
- Replacing Explorer at a real sign-in, and holding Shift to skip it
- Sound, Wi-Fi, Bluetooth, brightness and battery controls with real hardware, also in Settings
- Changing the resolution and uninstalling an app from Settings
- High contrast and reduced motion, beyond reading the code
- A screen reader session, although every check above finds controls through UI Automation
- A clean Windows 11 installation on x64
