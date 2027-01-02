# Recovery

`VitrineGuard.exe` is a small program that does not depend on the shell, its graphics or its settings. It exists to give you Explorer back.

| What goes wrong | What happens |
| --- | --- |
| Vitrine crashes or is ended in Task Manager | The guard shows the taskbar at once, then restarts Vitrine. After three crashes in five minutes it stops. |
| Vitrine does not start at sign-in (replacement mode) | After 30 seconds without a working desktop, the guard ends it. After three failures in five minutes it starts Explorer. |
| You want out | `VitrineGuard.exe --restore` closes Vitrine, restores the taskbar with its own auto-hide setting, removes the sign-in replacement and starts Explorer. |

## What Vitrine changes in Windows

- **Taskbar.** Set to auto-hide and hidden while Vitrine runs. The original setting is saved first in `HKCU\Software\Vitrine`.
- **Edge docking.** Windows' own drag-to-edge docking is paused while snap targets are on, for this session only. It is never saved, so it also returns at the next sign-in.
- **Folders.** While Vitrine runs and Files is switched on, folders, drives and Win+E open in Files, through `Directory\shell\open`, `Drive\shell\open` and `CLSID\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}` under `HKCU\Software\Classes`. They are removed when Vitrine closes, by the guard after a crash, and by the uninstaller. If another file manager has set them, Vitrine leaves them alone.
- **Open with.** Text Editor and Photos are listed in Windows' own choice of apps for text files and pictures. Nothing opens in them from Windows until you choose so.
- **Start at sign-in**, if you choose it: `Vitrine` under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
- **Sign-in replacement**, if you choose it: the `Shell` value under `HKCU\Software\Microsoft\Windows\CurrentVersion\Policies\System`. This is where the Custom User Interface policy is stored.

It replaces no system files and injects nothing into other programs.

## By hand, without Vitrine's files

Press Ctrl+Shift+Esc for Task Manager, choose **Run new task**, tick the administrator box and run:

```
reg delete HKCU\Software\Microsoft\Windows\CurrentVersion\Policies\System /v Shell /f
```

Then run `explorer.exe`. If you approved the administrator box with a different account, `HKCU` is that account's settings, so run the command from your own administrator account instead.

Uninstalling runs the recovery first. If the sign-in replacement cannot be removed, the uninstaller stops and keeps the files, so your next sign-in never points at a missing program.
