# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# One-click Host Build: Vitis HLS -> Vivado (with ILA & VIO) -> Bootgen (.bit.bin) -> R5F TCM ELF
param(
    [string]$XilinxRoot = "F:\Xilinx\2026.2",
    [int]$PlMhz = 200
)

$ErrorActionPreference = "Stop"
$HwDir     = Split-Path -Parent $MyInvocation.MyCommand.Path
$RootDir   = Split-Path -Parent $HwDir
$VitisRun  = Join-Path $XilinxRoot "Vitis\bin\vitis-run.bat"
$VivadoBat = Join-Path $XilinxRoot "Vivado\bin\vivado.bat"
$IpZip     = Join-Path $HwDir "build\ip\k26c_hls_kernels_ip.zip"
$IpRepo    = Join-Path $HwDir "build\ip\repo_k26c\k26c_hls_kernels"
$VivBuild  = Join-Path $HwDir "build\vivado"

if (-not (Test-Path $VitisRun))  { throw "vitis-run.bat not found: $VitisRun" }
if (-not (Test-Path $VivadoBat)) { throw "vivado.bat not found: $VivadoBat" }

Write-Host "=== [1/4] Vitis HLS C-Sim + Synthesis + IP Export ==="
Push-Location (Join-Path $HwDir "hls")
try {
    & $VitisRun --mode hls --tcl run_hls.tcl
    if ($LASTEXITCODE -ne 0) { throw "Vitis HLS failed ($LASTEXITCODE)" }
} finally {
    Pop-Location
}

Write-Host "=== [2/4] Unpacking HLS IP Archive ==="
if (Test-Path $IpRepo) { Remove-Item -Recurse -Force $IpRepo }
New-Item -ItemType Directory -Force $IpRepo | Out-Null
Expand-Archive -Path $IpZip -DestinationPath $IpRepo -Force

Write-Host "=== [3/4] Vivado Block Design, System ILA/VIO, Impl & Bitstream (${PlMhz} MHz) ==="
New-Item -ItemType Directory -Force $VivBuild | Out-Null
$env:K26C_PL_MHZ = "$PlMhz"
Push-Location (Join-Path $HwDir "vivado")
try {
    & $VivadoBat -mode batch -nojournal -log (Join-Path $VivBuild "vivado.log") -source build_k26c_bench.tcl
    if ($LASTEXITCODE -ne 0) { throw "Vivado failed ($LASTEXITCODE)" }
} finally {
    Pop-Location
}

Write-Host "=== [4/4] Packaging .bit.bin + Building Cortex-R5F_0 TCM Firmware ==="
& (Join-Path $HwDir "package\build_pkg.ps1") -XilinxRoot $XilinxRoot
if ($LASTEXITCODE -ne 0) { throw "Bootgen packaging failed ($LASTEXITCODE)" }

& (Join-Path $RootDir "firmware\r5f\build_r5f.ps1") -XilinxRoot $XilinxRoot
if ($LASTEXITCODE -ne 0) { throw "R5F firmware build failed ($LASTEXITCODE)" }

Write-Host "DONE: Bitstream (.bit/.bit.bin/.ltx/.xsa) and R5F ELF ready!"
