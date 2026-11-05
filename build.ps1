// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
$ErrorActionPreference = "Stop"

$ZIG = "C:\zig\zig\zig.exe"
$PY = "python"
$nasmCommand = Get-Command "nasm" -ErrorAction SilentlyContinue
if ($nasmCommand) {
    $NASM = $nasmCommand.Source
} elseif (Test-Path -LiteralPath "C:\Program Files\NASM\nasm.exe") {
    $NASM = "C:\Program Files\NASM\nasm.exe"
} else {
    throw "NASM not found. Install NASM or add it to PATH."
}
if (-not (Test-Path -LiteralPath $ZIG -PathType Leaf)) {
    throw "Zig compiler not found: $ZIG"
}
if (-not (Get-Command $PY -ErrorAction SilentlyContinue)) {
    throw "Python was not found on PATH."
}

$ROOT = $PSScriptRoot
Set-Location -LiteralPath $ROOT
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $ROOT ".zig-cache"
if (Test-Path -LiteralPath $env:ZIG_GLOBAL_CACHE_DIR) {
    Remove-Item -LiteralPath $env:ZIG_GLOBAL_CACHE_DIR -Recurse -Force
}

$CFLAGS = @(
    "-target", "x86_64-freestanding",
    "-ffreestanding", "-mno-red-zone", "-m64", "-O2",
    "-fno-pic", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
    "-fno-builtin", "-mno-sse", "-mno-sse2", "-mno-sse3", "-mno-ssse3",
    "-mno-sse4", "-mno-avx", "-mno-avx2", "-mno-fma", "-mno-mmx",
    "-Wall", "-Wextra",
    "-I", ".", "-I", "kernel/memory", "-I", "kernel/scheduling",
    "-I", "kernel/resource", "-I", "kernel/events"
)

function Invoke-Checked([string]$Label, [scriptblock]$Action) {
    Write-Host "[*] $Label"
    & $Action
    if ($LASTEXITCODE -ne 0) {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
}

$C_SOURCES = @(
    "kernel.c",
    "vga.c", "kernel_events.c", "pmm.c", "vmm.c", "heap.c", "task.c",
    "sched.c", "pic.c", "irq.c", "pit.c", "keyboard.c", "serial.c",
    "kprintf.c", "logs.c", "vfs.c", "initrd.c", "ata.c", "gdt.c",
    "syscall.c", "elf.c", "shell.c", "process.c", "acpi.c", "pci.c",
    "e1000.c", "net.c", "arp.c", "upnp.c", "ai_agent.c", "icmp.c",
    "udp.c", "tcp.c", "routing.c", "ahci.c", "fat32.c", "apic.c", "spinlock.c",
    "panic.c",
    "wifi_router.c",
    "web_assets.c", "http_server.c",
    "kernel/memory/pmm_enhanced.c", "kernel/memory/vmm_enhanced.c",
    "kernel/scheduling/sched_preempt.c", "kernel/resource/resource.c",
    "kernel/events/event_queue.c", "kernel/events/syscall_dispatch_ext.c"
)

$ASM_SOURCES = @(
    "switch.asm", "ap_tramp.asm", "irq_stubs.asm", "exc_stubs.asm",
    "syscall_entry.asm", "kernel/scheduling/switch_task.asm"
)

Invoke-Checked "Generate minimal headless initrd" {
    & $PY (Join-Path $ROOT "gen_initrd.py")
}
Invoke-Checked "Embed Web UI assets" {
    & $PY (Join-Path $ROOT "gen_web_assets.py")
}

$OBJECTS = @()
foreach ($source in $C_SOURCES) {
    $object = [System.IO.Path]::ChangeExtension($source, ".o")
    Invoke-Checked "Compile $source" {
        & $ZIG cc @CFLAGS -c $source -o $object
    }
    $OBJECTS += $object
}

foreach ($source in $ASM_SOURCES) {
    $object = [System.IO.Path]::ChangeExtension($source, ".o")
    Invoke-Checked "Assemble $source" {
        & $NASM -f elf64 $source -o $object
    }
    $OBJECTS += $object
}

Invoke-Checked "Link kernel.elf" {
    & $ZIG cc -target x86_64-freestanding -fno-pic -nostdlib `
        "-Wl,-T,linker.ld" "-Wl,-e,kernel_main" "-Wl,--build-id=none" `
        -o kernel.elf @OBJECTS
}

Invoke-Checked "Flatten kernel.bin" {
    & $PY (Join-Path $ROOT "flatbin.py") `
        (Join-Path $ROOT "kernel.elf") (Join-Path $ROOT "kernel.bin")
}

$kernelSize = (Get-Item -LiteralPath "kernel.bin").Length
$initrdSize = (Get-Item -LiteralPath "initrd.img").Length
if ($kernelSize -gt 0x100000) {
    throw "kernel.bin exceeds the UEFI loader's 1 MiB window."
}
if ($initrdSize -gt 0x60000) {
    throw "initrd.img exceeds the UEFI loader's 384 KiB window."
}
Write-Host "[*] kernel.bin = $kernelSize bytes"
Write-Host "[*] initrd.img = $initrdSize bytes"

$buildDir = Join-Path $ROOT "build"
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$uefiOut = Join-Path $buildDir "BOOTX64"
Invoke-Checked "Build UEFI loader" {
    & $ZIG build-exe -target x86_64-uefi -O ReleaseSmall `
        "-femit-bin=$uefiOut" (Join-Path $ROOT "uefi_boot.zig")
}
if (Test-Path -LiteralPath (Join-Path $buildDir "BOOTX64.EFI")) {
    Remove-Item -LiteralPath (Join-Path $buildDir "BOOTX64.EFI") -Force
}
Rename-Item -LiteralPath $uefiOut -NewName "BOOTX64.EFI"

Copy-Item -LiteralPath (Join-Path $ROOT "kernel.bin") `
    -Destination (Join-Path $buildDir "kernel.bin") -Force
Copy-Item -LiteralPath (Join-Path $ROOT "initrd.img") `
    -Destination (Join-Path $buildDir "initrd.img") -Force
Invoke-Checked "Build headless UEFI disk image" {
    & $PY (Join-Path $ROOT "mkuefi.py") (Join-Path $buildDir "mopos.img")
}

foreach ($object in $OBJECTS) {
    Remove-Item -LiteralPath (Join-Path $ROOT $object) `
        -Force -ErrorAction SilentlyContinue
}

Write-Host "[+] MOP Router build complete: $buildDir\mopos.img"
