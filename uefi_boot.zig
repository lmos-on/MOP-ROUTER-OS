// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
// /* Migrated to UEFI on Friday, October 30, 2026 */
// ============================================================================
//  MOP OS - native 64-bit UEFI boot loader (BOOTX64.EFI)
//
//  This file permanently replaces the legacy 16-bit real-mode boot chain
//  (boot.asm + MBR + INT 13h + VBE/INT 10h).  It is a UEFI application built
//  for the x86_64-uefi target and is started directly by OVMF.
//
//  Responsibilities:
//    1. Open the EFI System Partition through EFI_SIMPLE_FILE_SYSTEM_PROTOCOL.
//    2. Load \EFI\MOPOS\KERNEL.BIN and \EFI\MOPOS\INITRD.IMG into memory.
//    3. Publish a headless BOOT_INFO block for the C kernel.
//    4. Exit UEFI boot services.
//    5. Build the kernel's bootstrap page tables (PML4/PDPT/PD at
//       0x1000/0x2000/0x3000, low 1 GiB identity mapped with 2 MiB pages),
//       a 256-entry IDT at 0x5000, a halt stub at 0x8000 and a boot GDT at
//       0x9000 (same selector layout the kernel expects: 0x08/0x10/0x18).
//    6. Copy KERNEL.BIN to 0x100000 and INITRD.IMG to 0x20000, then far-jump
//       into kernel_main at 0x100000.
//
//  Build:
//    zig build-exe -target x86_64-uefi -O ReleaseSmall \
//        -femit-bin=build/BOOTX64 uefi_boot.zig
//    (the PE/COFF output is renamed to EFI/BOOT/BOOTX64.EFI by mkuefi.py)
// ============================================================================

const std = @import("std");
const uefi = std.os.uefi;

const BootServices = uefi.tables.BootServices;
const MemoryType = uefi.tables.MemoryType;
const SimpleFileSystem = uefi.protocol.SimpleFileSystem;
const LoadedImage = uefi.protocol.LoadedImage;

const KERNEL_DEST: u64 = 0x100000;
const INITRD_DEST: u64 = 0x20000;
const KERNEL_WINDOW: usize = 0x100000; // 1 MiB, matches PMM's low reservation
const INITRD_WINDOW: usize = 0x60000; // 384 KiB, historical initrd window

const PML4_ADDR: u64 = 0x1000;
const PDPT_ADDR: u64 = 0x2000;
const PD_ADDR: u64 = 0x3000;
const IDT_ADDR: u64 = 0x5000;
const HALT_STUB: u64 = 0x8000;
const GDT_ADDR: u64 = 0x9000;

const BOOT_INFO: u64 = 0x500;

const KERNEL_PATH = "\\EFI\\MOPOS\\KERNEL.BIN";
const INITRD_PATH = "\\EFI\\MOPOS\\INITRD.IMG";

const GdtPointer = packed struct {
    limit: u16,
    base: u64,
};

var gdtr: GdtPointer = .{ .limit = 4 * 8 - 1, .base = GDT_ADDR };
var idtr: GdtPointer = .{ .limit = 256 * 16 - 1, .base = IDT_ADDR };
var memory_map: [64 * 1024]u8 align(8) = undefined;

fn print(comptime msg: []const u8) void {
    const out = uefi.system_table.con_out orelse return;
    _ = out.outputString(std.unicode.utf8ToUtf16LeStringLiteral(msg)) catch {};
}

/// Runtime UTF-8 -> UTF-16 console output (used for error diagnostics).
fn printRuntime(msg: []const u8) void {
    const out = uefi.system_table.con_out orelse return;
    var buf: [512]u16 = undefined;
    var len: usize = 0;
    for (msg) |ch| {
        if (len + 1 >= buf.len) break;
        buf[len] = ch; // ASCII-only diagnostics
        len += 1;
    }
    buf[len] = 0;
    _ = out.outputString(buf[0..len :0]) catch {};
}

fn halt() noreturn {
    while (true) {
        asm volatile ("cli; hlt");
    }
}

pub fn main() void {
    run() catch |err| {
        print("\r\nMOP OS: UEFI loader failed: ");
        printRuntime(@errorName(err));
        print("\r\n");
        halt();
    };
}

fn run() !void {
    print("\r\nMOP OS - 64-bit UEFI loader\r\n");
    print("Migrated to UEFI on Friday, October 30, 2026\r\n");

    const bs = uefi.system_table.boot_services orelse return error.NoBootServices;

    // ---- 1. Reserve the fixed physical destinations before any pool use ----
    // KERNEL.BIN must live at 0x100000 (linker base) and INITRD.IMG at
    // 0x20000 (BOOT_INFO contract).  Reserving them up-front stops UEFI pool
    // allocations from landing on top of the future kernel image.
    _ = try bs.allocatePages(
        .{ .address = @as([*]align(4096) uefi.Page, @ptrFromInt(KERNEL_DEST)) },
        .loader_data,
        KERNEL_WINDOW / 4096,
    );
    _ = try bs.allocatePages(
        .{ .address = @as([*]align(4096) uefi.Page, @ptrFromInt(INITRD_DEST)) },
        .loader_data,
        INITRD_WINDOW / 4096,
    );

    // ---- 2. Locate the ESP that contains this image -----------------------
    const li = (try bs.handleProtocol(LoadedImage, uefi.handle)) orelse
        return error.NoLoadedImage;
    const device_handle = li.device_handle orelse return error.NoDeviceHandle;
    const sfs = (try bs.handleProtocol(SimpleFileSystem, device_handle)) orelse
        return error.NoFileSystem;
    const root = try sfs.openVolume();

    const kernel_size = try fileSize(root, KERNEL_PATH);
    const initrd_size = try fileSize(root, INITRD_PATH);
    if (kernel_size == 0 or kernel_size > KERNEL_WINDOW) return error.KernelTooLarge;
    if (initrd_size > INITRD_WINDOW) return error.InitrdTooLarge;

    print("MOP OS: loading KERNEL.BIN and INITRD.IMG from ESP\r\n");

    const kernel_buf = try bs.allocatePool(.loader_data, kernel_size);
    const initrd_buf = try bs.allocatePool(.loader_data, if (initrd_size == 0) 1 else initrd_size);
    try readFile(root, KERNEL_PATH, kernel_buf);
    if (initrd_size != 0) try readFile(root, INITRD_PATH, initrd_buf);

    // ---- 4. Copy the payloads to their fixed physical addresses ----------
    copyToPhys(KERNEL_DEST, kernel_buf);
    if (initrd_size != 0) copyToPhys(INITRD_DEST, initrd_buf);

    // ---- 5. Leave UEFI boot services -------------------------------------
    print("MOP OS: exiting UEFI boot services\r\n");
    var tries: u32 = 0;
    while (tries < 4) : (tries += 1) {
        const map = try bs.getMemoryMap(&memory_map);
        bs.exitBootServices(uefi.handle, map.info.key) catch |err| {
            if (err == error.InvalidParameter) continue;
            return err;
        };
        break;
    } else {
        return error.ExitBootServicesFailed;
    }

    // From this point on no firmware call is allowed.
    const rsdp_addr = findRsdp();
    buildBootEnvironment(initrd_size, rsdp_addr);
    jumpToKernel();
}

// ---------------------------------------------------------------------------
//  ACPI RSDP detection from UEFI Configuration Table
// ---------------------------------------------------------------------------
/// The ACPI 2.0+ Root System Description Pointer GUID.
const Acpi20Guid = uefi.Guid{
    .time_low = 0x8868e871,
    .time_mid = 0xe4f1,
    .time_high_and_version = 0x11d3,
    .clock_seq_high_and_reserved = 0xbc,
    .clock_seq_low = 0x22,
    .node = .{ 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 },
};

/// Scan the UEFI Configuration Table for the ACPI 2.0 RSDP pointer.
/// Returns 0 if not found (kernel will stay uniprocessor).
fn findRsdp() u64 {
    const st = uefi.system_table;
    const entries = st.configuration_table;
    var i: usize = 0;
    while (i < st.number_of_table_entries) : (i += 1) {
        const entry = entries[i];
        const g = entry.vendor_guid;
        var node_match: bool = true;
        var ni: usize = 0;
        while (ni < 6) : (ni += 1) {
            if (g.node[ni] != Acpi20Guid.node[ni]) node_match = false;
        }
        if (g.time_low == Acpi20Guid.time_low and
            g.time_mid == Acpi20Guid.time_mid and
            g.time_high_and_version == Acpi20Guid.time_high_and_version and
            g.clock_seq_high_and_reserved == Acpi20Guid.clock_seq_high_and_reserved and
            g.clock_seq_low == Acpi20Guid.clock_seq_low and
            node_match)
        {
            return @intFromPtr(entry.vendor_table);
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
//  FAT / file helpers
// ---------------------------------------------------------------------------
fn fileSize(root: *uefi.protocol.File, comptime path: []const u8) !usize {
    const file = try root.open(std.unicode.utf8ToUtf16LeStringLiteral(path), .read, .{});
    defer file.close() catch {};
    var info_buf: [512]u8 align(8) = undefined;
    const info = try file.getInfo(.file, &info_buf);
    return @intCast(info.file_size);
}

fn readFile(root: *uefi.protocol.File, comptime path: []const u8, buffer: []u8) !void {
    const file = try root.open(std.unicode.utf8ToUtf16LeStringLiteral(path), .read, .{});
    defer file.close() catch {};

    var total: usize = 0;
    while (total < buffer.len) {
        const got = try file.read(buffer[total..]);
        if (got == 0) break;
        total += got;
    }
    if (total != buffer.len) return error.ShortRead;
}

fn copyToPhys(dest: u64, src: []const u8) void {
    const dst: [*]u8 = @ptrFromInt(dest);
    @memcpy(dst[0..src.len], src);
}

// ---------------------------------------------------------------------------
//  Post-ExitBootServices bootstrap environment
// ---------------------------------------------------------------------------
fn putU64(addr: u64, value: u64) void {
    const p: *volatile u64 = @ptrFromInt(addr);
    p.* = value;
}

fn buildBootEnvironment(initrd_size: usize, rsdp_addr: u64) void {
    // ---- Headless BOOT_INFO contract consumed by kernel.c -----------------
    putU64(BOOT_INFO + 0, INITRD_DEST);
    putU64(BOOT_INFO + 8, @intCast(initrd_size));
    putU64(BOOT_INFO + 16, 0); // CORE-LOCK gate word (kernel stamps it)
    @memset(@as([*]u8, @ptrFromInt(BOOT_INFO + 24))[0..32], 0);
    putU64(BOOT_INFO + 56, rsdp_addr); // ACPI RSDP physical address (0 = none)

    // ---- Page tables: PML4[0] -> PDPT[0] -> PD (512 x 2 MiB = 1 GiB) -----
    const pml4: [*]u64 = @ptrFromInt(PML4_ADDR);
    const pdpt: [*]u64 = @ptrFromInt(PDPT_ADDR);
    const pd: [*]u64 = @ptrFromInt(PD_ADDR);

    @memset(@as([*]u8, @ptrFromInt(PML4_ADDR))[0..0x3000], 0);

    pml4[0] = PDPT_ADDR | 0x3;
    pdpt[0] = PD_ADDR | 0x3;
    var i: u64 = 0;
    while (i < 512) : (i += 1) {
        pd[i] = (i * 0x200000) | 0x83;
    }

    // ---- 256-entry IDT, every gate pointing at the halt stub -------------
    const idt: [*]u8 = @ptrFromInt(IDT_ADDR);
    @memset(idt[0..4096], 0);
    i = 0;
    while (i < 256) : (i += 1) {
        const gate = idt + i * 16;
        gate[0] = @truncate(HALT_STUB);
        gate[1] = @truncate(HALT_STUB >> 8);
        gate[2] = 0x18; // boot GDT code64 selector (same as legacy layout)
        gate[3] = 0x00;
        gate[4] = 0;
        gate[5] = 0x8E;
        gate[6] = @truncate(HALT_STUB >> 16);
        gate[7] = @truncate(HALT_STUB >> 24);
        gate[8] = @truncate(HALT_STUB >> 32);
        gate[9] = @truncate(HALT_STUB >> 40);
        gate[10] = @truncate(HALT_STUB >> 48);
        gate[11] = @truncate(HALT_STUB >> 56);
        gate[12] = 0;
        gate[13] = 0;
        gate[14] = 0;
        gate[15] = 0;
    }

    // ---- Halt stub: cli; hlt; jmp $ --------------------------------------
    const stub: [*]u8 = @ptrFromInt(HALT_STUB);
    stub[0] = 0xFA; // cli
    stub[1] = 0xF4; // hlt
    stub[2] = 0xEB; // jmp rel8
    stub[3] = 0xFD; // -> hlt

    // ---- Boot GDT: null, code64, data, code64 ----------------------------
    // Selector layout preserved from the legacy bootstrap:
    //   0x08 = code64 (also what gdt_install() installs later)
    //   0x10 = data
    //   0x18 = code64 (irq_init() stamps this before gdt_install runs)
    const gdt: [*]u64 = @ptrFromInt(GDT_ADDR);
    gdt[0] = 0;
    gdt[1] = 0x00AF9A000000FFFF; // kernel code64, DPL0
    gdt[2] = 0x00CF92000000FFFF; // kernel data
    gdt[3] = 0x00AF9A000000FFFF; // kernel code64, DPL0 (boot-era selector 0x18)

}

fn jumpToKernel() noreturn {
    asm volatile (
        \\cli
        \\cld
        \\lgdt (%[gdt])
        \\lidt (%[idt])
        \\mov %[cr3], %%cr3
        \\movw $0x10, %%ax
        \\movw %%ax, %%ds
        \\movw %%ax, %%es
        \\movw %%ax, %%fs
        \\movw %%ax, %%gs
        \\movw %%ax, %%ss
        \\movq $0x90000, %%rsp
        \\movq %%rsp, %%rbp
        \\pushq $0x8000
        \\pushq $0x18
        \\pushq $0x100000
        \\lretq
        :
        : [gdt] "r" (&gdtr),
          [idt] "r" (&idtr),
          [cr3] "r" (@as(u64, PML4_ADDR)),
        : .{ .rax = true, .memory = true }
    );
    unreachable;
}
