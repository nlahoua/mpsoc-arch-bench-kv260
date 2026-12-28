# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
param(
    [string]$XilinxRoot = "F:\Xilinx\2026.2"
)
$ErrorActionPreference = "Stop"
$Dir      = Split-Path -Parent $MyInvocation.MyCommand.Path
$Root     = Join-Path $XilinxRoot "gnu\armr5\nt\gcc-arm-none-eabi"
$ToolBin  = Join-Path $Root "x86_64-w64-mingw32\usr\bin\arm-xilinx-eabi"
$Sysroot  = Join-Path $Root "armv7r-xilinx-eabi"
$BuildDir = Join-Path $Dir "build"

$env:PATH = "$ToolBin;$(Join-Path $Root 'x86_64-w64-mingw32\usr\bin');$env:PATH"
New-Item -ItemType Directory -Force $BuildDir | Out-Null

$Gcc  = Join-Path $ToolBin "arm-xilinx-eabi-gcc.exe"
$Size = Join-Path $ToolBin "arm-xilinx-eabi-size.exe"

$BaseFlags = @(
    "-B", "$ToolBin\arm-xilinx-eabi-",
    "--sysroot=$Sysroot",
    "-mcpu=cortex-r5", "-mfpu=vfpv3-d16", "-mfloat-abi=softfp",
    "-fno-pie", "-no-pie", "-O3", "-std=c99",
    "-Wall", "-Wextra",
    "-ffreestanding", "-nostdlib", "-nostartfiles",
    "-Wl,--no-warn-rwx-segments", "-Wl,--build-id=none",
    "-I", (Join-Path $Dir "..\..\hardware\common"),
    "-I", $Dir
)

& $Gcc @BaseFlags "-marm"   "-c" (Join-Path $Dir "r5f_kern_arm.c")   "-o" (Join-Path $BuildDir "kern_arm.o")
if ($LASTEXITCODE -ne 0) { throw "kern_arm.o build failed" }
& $Gcc @BaseFlags "-mthumb" "-c" (Join-Path $Dir "r5f_kern_thumb.c") "-o" (Join-Path $BuildDir "kern_thumb.o")
if ($LASTEXITCODE -ne 0) { throw "kern_thumb.o build failed" }

$Elf0 = Join-Path $BuildDir "k26c_r5f0_deep.elf"
& $Gcc @BaseFlags "-marm" "-T" (Join-Path $Dir "k26c_r5f_split.ld") `
    (Join-Path $Dir "r5f_deep_startup.S") (Join-Path $Dir "r5f0_deep_main.c") `
    (Join-Path $BuildDir "kern_arm.o") (Join-Path $BuildDir "kern_thumb.o") "-lgcc" "-o" $Elf0
if ($LASTEXITCODE -ne 0) { throw "k26c_r5f0_deep.elf build failed" }
& $Size $Elf0

$Elf1 = Join-Path $BuildDir "k26c_r5f1_stress.elf"
& $Gcc @BaseFlags "-marm" "-T" (Join-Path $Dir "k26c_r5f_split.ld") `
    (Join-Path $Dir "r5f_deep_startup.S") (Join-Path $Dir "r5f1_stress_main.c") "-lgcc" "-o" $Elf1
if ($LASTEXITCODE -ne 0) { throw "k26c_r5f1_stress.elf build failed" }
& $Size $Elf1

$ElfL = Join-Path $BuildDir "k26c_r5f_lockstep.elf"
& $Gcc @BaseFlags "-marm" "-T" (Join-Path $Dir "k26c_r5f_lockstep.ld") `
    (Join-Path $Dir "r5f_deep_startup.S") (Join-Path $Dir "r5f_lockstep_main.c") "-lgcc" "-o" $ElfL
if ($LASTEXITCODE -ne 0) { throw "k26c_r5f_lockstep.elf build failed" }
& $Size $ElfL

$ElfR = Join-Path $BuildDir "k26c_r5f_freertos.elf"
$RtosInc = @("-I", (Join-Path $Dir "freertos"), "-I", (Join-Path $Dir "freertos\include"), "-I", (Join-Path $Dir "freertos\portable"))
$RtosSrc = @(
    (Join-Path $Dir "freertos\tasks.c"),
    (Join-Path $Dir "freertos\queue.c"),
    (Join-Path $Dir "freertos\list.c"),
    (Join-Path $Dir "freertos\portable\heap_4.c"),
    (Join-Path $Dir "freertos\portable\portASM.S"),
    (Join-Path $Dir "freertos\port_r5_gic.c"),
    (Join-Path $Dir "r5f_freertos_startup.S"),
    (Join-Path $Dir "r5f_freertos_main.c")
)
& $Gcc @BaseFlags @RtosInc "-marm" "-Wno-unused-parameter" "-T" (Join-Path $Dir "k26c_r5f_freertos.ld") @RtosSrc "-lgcc" "-o" $ElfR
if ($LASTEXITCODE -ne 0) { throw "k26c_r5f_freertos.elf build failed" }
& $Size $ElfR

Write-Host "DONE: All 4 R5F deep-dive ELFs (incl. FreeRTOS V10.6.1!) built cleanly!"
