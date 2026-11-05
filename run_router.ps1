// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
[CmdletBinding()]
param(
    [switch]$Headless,
    [ValidateRange(1, 600)]
    [int]$BootSeconds = 120
)

$ErrorActionPreference = "Stop"

$QEMU = "C:\Program Files\qemu\qemu-system-x86_64.exe"
$IMG = Join-Path $PSScriptRoot "build\mopos.img"
$BUILD = Join-Path $PSScriptRoot "build"

if (-not (Test-Path -LiteralPath $QEMU -PathType Leaf)) {
    throw "QEMU executable not found: $QEMU"
}
if (-not (Test-Path -LiteralPath $IMG -PathType Leaf)) {
    throw "build\mopos.img not found - run build.ps1 first"
}

$codeCandidates = @(
    "C:\Program Files\qemu\share\OVMF.fd",
    "C:\Program Files\qemu\share\edk2-x86_64-code.fd"
)
$OVMF_CODE = $null
foreach ($candidate in $codeCandidates) {
    if (Test-Path -LiteralPath $candidate -PathType Leaf) {
        $OVMF_CODE = $candidate
        break
    }
}
if (-not $OVMF_CODE) {
    throw "No x86_64 OVMF code firmware found in C:\Program Files\qemu\share"
}

$OVMF_VARS = Join-Path $BUILD "router_ovmf_vars.fd"
if (-not (Test-Path -LiteralPath $OVMF_VARS -PathType Leaf)) {
    $varsCandidates = @(
        "C:\MOPS_UFI\build\ovmf_vars.fd",
        "C:\Program Files\qemu\share\edk2-i386-vars.fd"
    )
    $varsSource = $null
    foreach ($candidate in $varsCandidates) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            $varsSource = $candidate
            break
        }
    }
    if (-not $varsSource) {
        throw "No OVMF variables file found; checked C:\MOPS_UFI\build and QEMU share"
    }
    Copy-Item -LiteralPath $varsSource -Destination $OVMF_VARS
}

$qemuArgs = @(
    "-machine", "q35",
    "-smp", "1",
    "-m", "256M",
    "-vga", "std",
    "-no-reboot",
    "-boot", "order=c",
    "-drive", "if=pflash,format=raw,readonly=on,file=$OVMF_CODE",
    "-drive", "if=pflash,format=raw,file=$OVMF_VARS",
    "-drive", "format=raw,file=$IMG,if=none,id=esp",
    "-device", "ide-hd,drive=esp,bus=ide.0",
    "-netdev", "user,id=net0,net=10.0.2.0/24,host=10.0.2.2,dhcpstart=10.0.2.16,hostfwd=tcp:127.0.0.1:8080-10.0.2.15:80",
    "-device", "e1000,netdev=net0",
    "-monitor", "null"
)

Write-Host "[*] QEMU: $QEMU"
Write-Host "[*] OVMF code: $OVMF_CODE"
Write-Host "[*] OVMF vars: $OVMF_VARS"
Write-Host "[*] Image: $IMG"
Write-Host "[*] Profile: 1 vCPU, 256 MiB RAM, e1000 user networking"

if (-not $Headless) {
    & $QEMU @qemuArgs -serial stdio
    if ($LASTEXITCODE -ne 0) {
        throw "QEMU exited with code $LASTEXITCODE"
    }
    exit 0
}

$serialLog = Join-Path $BUILD "router-serial.log"
$qemuArgs += @("-display", "none", "-serial", "file:$serialLog")
$quotedArgs = $qemuArgs | ForEach-Object {
    '"' + ($_ -replace '"', '\"') + '"'
}
$argumentLine = $quotedArgs -join " "

Remove-Item -LiteralPath $serialLog -Force -ErrorAction SilentlyContinue
$process = Start-Process -FilePath $QEMU -ArgumentList $argumentLine -PassThru
Write-Host "[*] Headless serial check running for up to $BootSeconds seconds..."

if (-not $process.WaitForExit($BootSeconds * 1000)) {
    Stop-Process -Id $process.Id -Force
    $process.WaitForExit()
}

$serialText = ""
if (Test-Path -LiteralPath $serialLog -PathType Leaf) {
    $serialText = Get-Content -LiteralPath $serialLog -Raw
    Write-Output $serialText
} else {
    throw "QEMU produced no serial log at $serialLog"
}

$checks = @(
    @{ Name = "UEFI kernel entry"; Pattern = "BOOTMARK: kernel_main entered" },
    @{ Name = "PMM/heap initialization"; Pattern = "HEAP: initialized 16 MiB" },
    @{ Name = "PIT/interrupt initialization"; Pattern = "PIT divisor=11931" },
    @{ Name = "e1000 network initialization"; Pattern = "E1000: link UP" },
    @{ Name = "Interactive shell prompt"; Pattern = "/USERS/ABDALLAH> " }
)

$failed = $false
foreach ($check in $checks) {
    if ($serialText -match $check.Pattern) {
        Write-Host "[PASS] $($check.Name)"
    } else {
        Write-Host "[FAIL] $($check.Name)"
        $failed = $true
    }
}

Write-Host "[*] Serial log: $serialLog"
if ($failed) {
    throw "Headless boot verification incomplete; inspect the serial log above."
}
