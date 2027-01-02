# Installs Vitrine from its installer, drives it with real apps, measures it, then uninstalls it.
# It uses the mouse and keyboard, so run it on a machine nobody is using.
param([Parameter(Mandatory)][string]$Setup, [Parameter(Mandatory)][string]$Tools, [string]$Out = "results")
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$Tools = (Resolve-Path $Tools).Path
$failed = 0
function Check($ok, $what) { $line = "$(if ($ok) { 'PASS' } else { 'FAIL' })  $what"; Write-Host $line; Add-Content "$Out/install.txt" $line; if (-not $ok) { $script:failed++ } }

$os = Get-CimInstance Win32_OperatingSystem
"$($os.Caption) $($os.Version), $env:PROCESSOR_ARCHITECTURE, $((Get-CimInstance Win32_Processor | Select-Object -First 1).Name), $([math]::Round($os.TotalVisibleMemorySize / 1MB)) GB" | Tee-Object "$Out/system.txt"
Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion, CurrentHorizontalResolution, CurrentVerticalResolution | Format-List | Out-String | Tee-Object -Append "$Out/system.txt"

# Install
$App = "$env:LOCALAPPDATA\Programs\Vitrine"
$p = Start-Process $Setup "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG=`"$Out\setup.log`"" -PassThru -Wait
Check ($p.ExitCode -eq 0) "the installer finishes (code $($p.ExitCode))"
foreach ($f in "Vitrine.exe", "VitrineFiles.exe", "VitrineText.exe", "VitrineCalculator.exe", "VitrinePhotos.exe", "VitrineActivity.exe", "VitrineSettings.exe", "VitrineGuard.exe", "widgets\example\manifest.json") { Check (Test-Path "$App\$f") "installed $f" }
Check ((Get-ItemProperty "HKCU:\Software\Classes\Vitrine.Widget\shell\open\command" -ErrorAction SilentlyContinue)."(default)" -match "--import") ".vwidget files open with Vitrine"
if ($failed) { exit 1 }

# A package made the way a user would make one: copy the example, change it, zip it.
$pkg = Join-Path ([IO.Path]::GetTempPath()) "vitrine-package"
Remove-Item -Recurse -Force $pkg -ErrorAction SilentlyContinue
Copy-Item -Recurse "$App/widgets/example" $pkg
$m = Get-Content "$pkg/manifest.json" -Raw | ConvertFrom-Json
$m.id = "test.imported"; $m.name = "Imported"
$m | ConvertTo-Json -Depth 9 | Set-Content "$pkg/manifest.json"
Compress-Archive -Path "$pkg/*" -DestinationPath "$Out/imported.zip" -Force
Move-Item -Force "$Out/imported.zip" "$Out/imported.vwidget"

& "$Tools/e2e.exe" $App $Out "$Out/imported.vwidget"
if ($LASTEXITCODE) { $failed++ }
& "$Tools/e2e.exe" --measure $App $Out
Get-Content "$Out/data/vitrine.log" -ErrorAction SilentlyContinue
Get-WinEvent -FilterHashtable @{ LogName = "Application"; Id = 1000, 1001; StartTime = (Get-Date).AddMinutes(-25) } -ErrorAction SilentlyContinue | Where-Object Message -match "Vitrine" | Select-Object -First 5 | ForEach-Object { $_.Message }

# Uninstall while the shell is running, which is the hard case.
Start-Process "$App\Vitrine.exe"
Start-Sleep 6
Start-Process "$App\VitrineText.exe"
Start-Sleep 3
Start-Process "$App\unins000.exe" "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART" -Wait
for ($i = 0; $i -lt 40 -and (Test-Path "$App\Vitrine.exe"); $i++) { Start-Sleep -Milliseconds 500 }
Check (-not (Test-Path "$App\Vitrine.exe")) "uninstalling removes the program"
Check (-not (Get-Process Vitrine, VitrineGuard, VitrineFiles, VitrineText, VitrineCalculator, VitrinePhotos, VitrineActivity, VitrineSettings -ErrorAction SilentlyContinue)) "nothing keeps running"
Check (-not (Test-Path "HKCU:\Software\Classes\Vitrine.Widget")) "the file association is gone"
$left = "HKCU:\Software\Classes\Directory\shell\open", "HKCU:\Software\Classes\Drive\shell\open", "HKCU:\Software\Classes\CLSID\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\shell\opennewwindow", "HKCU:\Software\Classes\Vitrine.TextFile", "HKCU:\Software\Vitrine" | Where-Object { Test-Path $_ }
Check (-not $left) "folders open in Explorer again and no key is left $left"
Check ([bool](Get-Process explorer -ErrorAction SilentlyContinue)) "Explorer is running"
Get-Content "$Out/report.txt" | Select-String "FAIL|DONE"
exit [int]($failed -gt 0)
