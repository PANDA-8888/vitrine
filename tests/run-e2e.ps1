param([string]$App = "build/bin", [string]$Out = "results")
$ErrorActionPreference = "Stop"
$App = (Resolve-Path $App).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
$os = Get-CimInstance Win32_OperatingSystem
"$($os.Caption) $($os.Version), $env:PROCESSOR_ARCHITECTURE" | Tee-Object "$Out/system.txt"
Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion, CurrentHorizontalResolution, CurrentVerticalResolution | Format-List | Out-String | Tee-Object -Append "$Out/system.txt"

# A package made the way a user would make one: copy the example, change it, zip it.
$pkg = Join-Path ([IO.Path]::GetTempPath()) "vitrine-package"
Remove-Item -Recurse -Force $pkg -ErrorAction SilentlyContinue
Copy-Item -Recurse "$App/widgets/example" $pkg
$m = Get-Content "$pkg/manifest.json" -Raw | ConvertFrom-Json
$m.id = "test.imported"; $m.name = "Imported"
$m | ConvertTo-Json -Depth 9 | Set-Content "$pkg/manifest.json"
Compress-Archive -Path "$pkg/*" -DestinationPath "$Out/imported.zip" -Force
Move-Item -Force "$Out/imported.zip" "$Out/imported.vwidget"

& "$App/e2e.exe" $App $Out "$Out/imported.vwidget"
$code = $LASTEXITCODE
Get-Content "$Out/data/vitrine.log" -ErrorAction SilentlyContinue
Get-WinEvent -FilterHashtable @{ LogName = "Application"; Id = 1000, 1001; StartTime = (Get-Date).AddMinutes(-15) } -ErrorAction SilentlyContinue | Where-Object Message -match "Vitrine" | Select-Object -First 5 | ForEach-Object { $_.Message }
exit $code
