# Build the standalone Windows executable apps/harness_vm/ui/dist/byos-bench.exe
# Requires: Windows Python 3.9+ and PyInstaller (pip install pyinstaller).
# Run from PowerShell:  powershell -ExecutionPolicy Bypass -File apps\harness_vm\ui\build_exe.ps1
$ErrorActionPreference = "Stop"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = (Resolve-Path (Join-Path $Here "..\..\..")).Path
$Ui = Join-Path $Repo "apps\harness_vm\ui"
$X1600 = Join-Path $Repo "apps\harness_vm\x1600"
$Dist = Join-Path $Ui "dist"
$Work = Join-Path $Ui "build\pyinstaller"
$Spec = Join-Path $Ui "build\byos-bench.spec"
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Spec) | Out-Null

python -m PyInstaller --noconfirm --clean --onefile --console `
  --name byos-bench `
  --distpath $Dist `
  --workpath $Work `
  --specpath (Split-Path -Parent $Spec) `
  --add-data "$Ui\bench.py;apps\harness_vm\ui" `
  --add-data "$Ui\static;apps\harness_vm\ui\static" `
  --add-data "$X1600\nand_image.py;apps\harness_vm\x1600" `
  (Join-Path $Ui "launcher.py")
if ($LASTEXITCODE -ne 0) { throw "PyInstaller failed ($LASTEXITCODE)" }
Write-Host ""
Write-Host "Built: $Dist\byos-bench.exe"
Write-Host "Run:   & '$Dist\byos-bench.exe' check"
Write-Host "       & '$Dist\byos-bench.exe' serve --port 8790"
