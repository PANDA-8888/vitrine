# Performance

Low resource use is a release criterion. `tests/run-e2e.ps1` measures the installed release build and writes `performance.txt`. Shell numbers cover the whole always-running process tree: `Vitrine.exe` and `VitrineGuard.exe`.

## Budgets

Set from the baselines on Windows 11 on 1 January 2027. The first memory budgets (60 MB idle, 75 MB after use) came from a machine without a graphics card. A real card and a 4K screen add about 20 MB, so these two were raised.

| What | Budget |
| --- | --- |
| Processor while idle, 30 s | 0.5% of one logical processor |
| Private memory while idle | 75 MB |
| Private memory after use | 90 MB |
| GPU memory while idle | 50 MB on a 4K screen |
| Frame time while the island, dock or a dragged window moves | Median of one screen refresh, 99% within two |
| Start to visible dock | 1.5 s |
| File manager to a listed `System32` | 0.5 s |
| File manager private memory | 100 MB |

## On a real PC

Measured with version 0.1.0, before the new look and motion.

Windows 11 Home 25H2 (build 26200), Ryzen 9 3900X, 32 GB, GeForce RTX 2080 Ti (driver 32.0.16.1088). Main screen 3840 by 2160 at 150% and 165 Hz, second screen 2560 by 1440 at 100%. One refresh takes 6.1 ms. One run each on 1 January 2027.

| | Glass, live blur | Glass, blurred wallpaper | Solid panels |
| --- | --- | --- | --- |
| Windows transparency effects | On | Off | Off |
| Idle processor, of one logical processor | 0.16% | 0.00% | 0.10% |
| Idle private memory | 67.2 MB | 67.8 MB | 65.2 MB |
| Private memory after use | 69.5 MB | 69.3 MB | 67.1 MB |
| Idle GPU memory | 27.3 MB | 28.0 MB | 20.2 MB |
| Start to visible dock | 1.1 to 1.4 s | 1.1 to 1.4 s | 0.5 s |
| Empty desktop: median, 99%, longest frame | 6.1, 6.3, 6.5 ms | 6.1, 6.4, 6.5 ms | 6.1, 6.1, 6.2 ms |
| Island opening and closing | 6.1, 8.0, 13.1 ms | 6.1, 7.3, 8.2 ms | 6.1, 7.0, 7.9 ms |
| Pointer across the dock | 6.1, 7.1, 8.3 ms | 6.1, 7.0, 7.2 ms | 6.1, 6.8, 7.1 ms |
| Window drag with snap targets | 6.0, 7.1, 8.1 ms | 6.0, 7.1, 7.5 ms | 6.0, 7.0, 7.3 ms |
| File manager to a listed `System32` | 328 ms | 328 ms | 344 ms |
| File manager private memory | 60.4 MB | 61.9 MB | 59.6 MB |
| First search result in `System32`, after the last key | 328 ms | 313 ms | 328 ms |

The solid column comes from an earlier build of the same evening. Wallpaper decoding has since moved off the UI thread to shorten the start with glass. That is not measured on this PC yet.

## On GitHub's machines

GitHub's hosted machines have no graphics card. Windows draws in software there, at 64 Hz on a 1920 by 1080 screen, so these frame times say nothing about a real PC. An empty desktop already shows the same late frames. Measured with version 0.4.0.

| | Windows 11 Enterprise 26200, Arm (x64 build under emulation) | Windows Server 2025, x64 |
| --- | --- | --- |
| Hardware | 4 cores of Cobalt 200, 16 GB | 4 cores of EPYC 9V74, 16 GB |
| Idle processor, of one logical processor | 0.00% | 0.00% |
| Idle private memory | 72.4 MB | 35.7 MB |
| Private memory after use | 73.3 MB | 37.1 MB |
| Start to visible dock | 656 ms | 282 ms |
| Empty desktop, median and 99% frame | 15.8 and 31.6 ms | 15.9 and 31.5 ms |
| Notch, median and 99% frame | 15.9 and 31.6 ms | 15.9 and 31.7 ms |
| Dock, median and 99% frame | 16.0 and 32.0 ms | 15.9 and 32.6 ms |
| Window drag with snap targets | 15.9 and 31.7 ms | 15.9 and 33.1 ms |
| File manager to a listed `System32` | 156 ms | 171 ms |
| File manager private memory | 40.5 MB | 26.9 MB |
| First search result in `System32` | 250 ms | 297 ms |

Emulation adds memory of its own, which explains most of the difference between the two columns.

## Start of the apps

From the start to a window on the screen, on the same two machines with version 0.5.0. The first number is the first start, the second the better of two more. The clock has steps of 16 ms.

| | Windows 11, Arm: ours | the one from Windows | Server 2025, x64: ours | the one from Windows |
| --- | --- | --- | --- | --- |
| Text Editor, Notepad | 141, 78 ms | 219, 172 ms | 110, 78 ms | 78, 47 ms (the old, classic Notepad) |
| Calculator | 78, 79 ms | 1172, 343 ms | 78, 78 ms | 2843, 266 ms |
| Settings | 78, 78 ms | 1875, 329 ms | 94, 78 ms | 2547, 454 ms |
| Activity Monitor, Task Manager | 78, 79 ms | 875, 235 ms | 78, 62 ms | 656, 328 ms |
| Photos | 78, 78 ms | not measured | 79, 63 ms | not measured |

## How it is measured

- Processor time is the difference in kernel and user time over 30 seconds, starting 15 seconds after launch.
- Memory is the private commit of the processes. GPU memory is the sum of dedicated and shared use from the Windows *GPU Process Memory* counters.
- Frame times are the intervals between desktop compositor frames. A late frame shows as a longer interval.
