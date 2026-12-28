# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
param(
    [string]$XilinxRoot = "F:\Xilinx\2026.2"
)
$ErrorActionPreference = "Stop"
$PkgDir  = Split-Path -Parent $MyInvocation.MyCommand.Path
$DistDir = Join-Path $PkgDir "dist"
$Bootgen = Join-Path $XilinxRoot "Vitis\bin\bootgen.bat"
$BitFile = Join-Path $PkgDir "..\build\vivado\k26c_arch_bench.bit"
$LtxFile = Join-Path $PkgDir "..\build\vivado\k26c_arch_bench.ltx"

if (-not (Test-Path $Bootgen)) { throw "bootgen.bat not found: $Bootgen" }
if (-not (Test-Path $BitFile)) { throw "Bitstream not found: $BitFile" }

New-Item -ItemType Directory -Force $DistDir | Out-Null
Push-Location $PkgDir
try {
    & $Bootgen -arch zynqmp -image k26c_bit.bif -process_bitstream bin -w
    if ($LASTEXITCODE -ne 0) { throw "bootgen failed ($LASTEXITCODE)" }
} finally {
    Pop-Location
}
Copy-Item -Force (Join-Path $PkgDir "..\build\vivado\k26c_arch_bench.bit.bin") (Join-Path $DistDir "k26c-arch-bench.bit.bin")
if (Test-Path $LtxFile) { Copy-Item -Force $LtxFile (Join-Path $DistDir "k26c_arch_bench.ltx") }
Copy-Item -Force (Join-Path $PkgDir "k26c-arch-bench.dtsi") (Join-Path $DistDir "k26c-arch-bench.dtsi")
Copy-Item -Force (Join-Path $PkgDir "k26c-r5f.dtsi") (Join-Path $DistDir "k26c-r5f.dtsi")
Copy-Item -Force (Join-Path $PkgDir "shell.json") (Join-Path $DistDir "shell.json")
Write-Host "DONE: Package ready in $DistDir"
