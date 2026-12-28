# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
param(
    [string]$XilinxRoot = "F:\Xilinx\2026.2"
)
$ErrorActionPreference = "Stop"
$R5Dir    = Split-Path -Parent $MyInvocation.MyCommand.Path
$Root     = Join-Path $XilinxRoot "gnu\armr5\nt\gcc-arm-none-eabi"
$ToolBin  = Join-Path $Root "x86_64-w64-mingw32\usr\bin\arm-xilinx-eabi"
$Sysroot  = Join-Path $Root "armv7r-xilinx-eabi"
$BuildDir = Join-Path $R5Dir "build"

$env:PATH = "$ToolBin;$(Join-Path $Root 'x86_64-w64-mingw32\usr\bin');$env:PATH"
New-Item -ItemType Directory -Force $BuildDir | Out-Null

$Gcc  = Join-Path $ToolBin "arm-xilinx-eabi-gcc.exe"
$Size = Join-Path $ToolBin "arm-xilinx-eabi-size.exe"

$Flags = @(
    "-B", "$ToolBin\arm-xilinx-eabi-",
    "--sysroot=$Sysroot",
    "-mcpu=cortex-r5", "-mfpu=vfpv3-d16", "-mfloat-abi=softfp",
    "-fno-pie", "-no-pie", "-O3", "-std=c99",
    "-Wall", "-Wextra", "-Werror",
    "-ffreestanding", "-nostdlib", "-nostartfiles",
    "-Wl,--no-warn-rwx-segments", "-Wl,--build-id=none",
    "-I", (Join-Path $R5Dir "..\..\hardware\common"),
    "-T", (Join-Path $R5Dir "k26c_r5f_tcm.ld")
)

$Sources = @(
    (Join-Path $R5Dir "r5f_startup.S"),
    (Join-Path $R5Dir "r5f_hw.c"),
    (Join-Path $R5Dir "r5f_bench_main.c")
)

$OutElf = Join-Path $BuildDir "k26c_r5f_bench.elf"
& $Gcc @Flags @Sources "-lgcc" -o $OutElf
if ($LASTEXITCODE -ne 0) { throw "R5F build failed ($LASTEXITCODE)" }
& $Size $OutElf
Write-Host "DONE: Built $OutElf"
