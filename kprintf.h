// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#ifndef MOP_KPRINTF_H
#define MOP_KPRINTF_H

/* ----------------------------------------------------------------------------
 *  MOP OS - Unified kernel logger (Step 3.2)
 *
 *  kprintf(fmt, ...) is the kernel-wide diagnostic writer.  It formats the
 *  variadic argument list into the same stream on BOTH sinks the kernel owns:
 *
 *      * the VGA text buffer (vga_putc)  -  for the boot console, and
 *      * COM1 serial      (serial_putc)  -  for a host-side log (QEMU -serial).
 *
 *  The call is INTERRUPT-SAFE: the whole format+emit is bracketed by a
 *  cli/sti pair that preserves the caller's IF state.  That makes output lines
 *  atomic against the preemptive PIT scheduler - a worker thread can never be
 *  sliced away halfway through a line, which is exactly what keeps the serial
 *  log (and the VGA console) readable under preemption.
 *
 *  Supported conversions: %s %c %d %u %x %p  plus %ld %lu %lx %lld %llu %llx
 *  and %% ; an optional zero-padded width like %08x works too.
 * ------------------------------------------------------------------------- */

int kprintf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* MOP_KPRINTF_H */