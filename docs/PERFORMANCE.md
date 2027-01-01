# Performance

Low resource use is a release criterion. `tests/run-e2e.ps1` measures a release build with `e2e.exe --measure` and writes `performance.txt`. Numbers cover the whole always-running process tree: `Vitrine.exe` and `VitrineGuard.exe`.

_Budgets are set from the first Windows 11 baseline. That baseline has not been taken yet._
