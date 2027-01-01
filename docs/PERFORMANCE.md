# Performance

Low resource use is a release criterion. `tests/run-e2e.ps1` measures the installed release build and writes `performance.txt`. Shell numbers cover the whole always-running process tree: `Vitrine.exe` and `VitrineGuard.exe`.

## Budgets

Set from the first baseline on Windows 11 and Windows Server 2025 on 1 January 2027.

| What | Budget |
| --- | --- |
| Processor while idle, 30 s | 0.5% of one logical processor |
| Private memory while idle | 60 MB |
| Private memory after use | 75 MB |
| GPU memory while idle | 150 MB on a 4K screen |
| Frame time while the island, dock or a dragged window moves | Median of one screen refresh, 99% within two |
| Start to visible dock | 1.5 s |
| File manager to a listed `System32` | 0.5 s |
| File manager private memory | 100 MB |

## Measurements

GitHub's hosted machines have no graphics card. Windows draws in software there, at 64 Hz on a 1024 by 768 screen, so these frame times say nothing about a real PC. An empty desktop already shows the same late frames.

| | Windows 11 Enterprise 26200, Arm (x64 build under emulation) | Windows Server 2025, x64 |
| --- | --- | --- |
| Hardware | 4 cores of Cobalt 200, 16 GB | 4 cores of EPYC 9V74, 16 GB |
| Idle processor, of one logical processor | 0.10% | 0.00% |
| Idle private memory | 48.2 MB | 20.4 MB |
| Private memory after use | 49.3 MB | 21.5 MB |
| Start to visible dock | 797 ms | 266 ms |
| Empty desktop, median and 99% frame | 15.8 and 31.8 ms | 15.8 and 31.5 ms |
| Island, median and 99% frame | 15.9 and 32.8 ms | 15.8 and 31.6 ms |
| Dock, median and 99% frame | 15.9 and 32.3 ms | 15.8 and 31.5 ms |
| Window drag with snap targets | 15.9 and 32.8 ms | 15.8 and 31.7 ms |
| File manager to a listed `System32` | 188 ms | 140 ms |
| File manager private memory | 38.0 MB | 23.9 MB |
| First search result in `System32` | 328 ms | 328 ms |

Emulation adds memory of its own, which explains most of the difference between the two columns.

Measurements with a real graphics card are still to come.

## How it is measured

- Processor time is the difference in kernel and user time over 30 seconds, starting 15 seconds after launch.
- Memory is the private commit of the processes. GPU memory is the sum of dedicated and shared use from the Windows *GPU Process Memory* counters.
- Frame times are the intervals between desktop compositor frames. A late frame shows as a longer interval.
