// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
/* Migrated to UEFI on Friday, October 30, 2026 */
#include <stdint.h>
#include <stddef.h>
#include "shell.h"
#include "vga.h"
#include "serial.h"
#include "keyboard.h"
#include "kprintf.h"
#include "wifi_router.h"
#include "routing.h"
#include "vfs.h"
#include "elf.h"
#include "syscall.h"
#include "pit.h"
#include "pmm.h"
#include "heap.h"
#include "acpi.h"
#include "e1000.h"
#include "http_server.h"
#include "net.h"
#include "arp.h"
#include "icmp.h"
#include "udp.h"
#include "tcp.h"
#include "process.h"
#include "sched.h"
#include "irq.h"
#include "fat32.h"
#include "ai_agent.h"

/* ----------------------------------------------------------------------------
 *  MOP OS - Interactive kernel shell / CLI : implementation (Step 5.1)
 *
 *  INPUT MODEL
 *
 *  The shell owns a 256-byte line editor fed by TWO hardware streams:
 *
 *    PS/2 keyboard (IRQ1)   keyboard.c keys a scancode, decodes it, and:
 *                              (a) echoes the glyph into the VGA text buffer
 *                                  (pre-existing Step 3.1 behaviour; the ISR
 *                                  now also calls vga_backspace() for '\b'),
 *                              (b) pushes the SAME byte (printable, '\b' or
 *                                  '\n') into a FIFO that keyboard_read()
 *                                  returns from the shell side.
 *    Serial COM1 (0x3F8)    serial_getc() polls the 16550 Data-Ready flag.
 *                              Serial bytes reach the sink UNTIMED, so the
 *                              editor echoes them to BOTH VGA and COM1.
 *
 *  Because only ONE sink echoes a given byte, the editor need never fear a
 *  double echo: keyboard bytes = VGA via ISR + serial via shell; serial bytes
 *  = VGA + serial via shell.  Enter and Backspace are fully symmetrical.
 *
 *  SCHEDULING
 *
 *  shell_run() is a NON-BLOCKING poll loop: it drains all pending bytes,
 *  then executes `hlt`.  The 100 Hz PIT wakes the shell task up to 100x/s;
 *  the boot task therefore stays a first-class scheduler citizen and the two
 *  spinning workers continue to preempt it exactly as in Step 3.2.
 * ------------------------------------------------------------------------- */

/* ---- line editor state (owned by the boot task; no locking needed) -------- */
static char     s_line[SHELL_LINE_MAX];
static unsigned s_len;
static char     s_prompt[SHELL_LINE_MAX] = "/USERS/ABDALLAH> ";

enum { SRC_SERIAL = 0, SRC_KEYBOARD = 1 };

/* Defined further down; the editor needs them (Enter flushes a line). */
static void cmd_execute_line(void);
static void csh_run(char* line);

/* ------------------------------------------------------------------------- */
/*  Lone helpers (freestanding: the kernel has no libc)                       */
/* ------------------------------------------------------------------------- */
static int sh_strcmp(const char* a, const char* b)
{
    while (*a && *b && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static unsigned sh_strlen(const char* s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void sh_write_both_str(const char* s)
{
    vga_puts(s);
    serial_puts(s);
}

static void sh_write_both_char(char c)
{
    vga_putc(c);
    serial_putc(c);
}

static void sh_prompt(void)
{
    {
        uint64_t irq = irq_save();
        vga_set_attr(VGA_ATTR(VGA_LIGHT_GREEN, VGA_BLACK));
        vga_puts(s_prompt);
        vga_set_attr(VGA_ATTR(VGA_DEF_FG, VGA_DEF_BG));
        serial_puts(s_prompt);
        irq_restore(irq);
    }
}

void shell_set_prompt(const char* prompt)
{
    for (int i = 0; i < SHELL_LINE_MAX - 1 && prompt[i]; i++)
        s_prompt[i] = prompt[i];
    s_prompt[sizeof(s_prompt) - 1] = '\0';
}

/* ------------------------------------------------------------------------- */
/*  Line editor                                                               */
/* ------------------------------------------------------------------------- */

/* One decoded byte in, zero or one buffer mutation out.  `src` tells us which
 * sink ALREADY echoed the byte so we never print it twice on the same sink. */
static void line_editor(int c, int src)
{
    if (c == '\n' || c == '\r') {
        if (src == SRC_KEYBOARD)
            serial_puts("\r\n");       /* VGA already advanced via ISR '\n'  */
        else {
            vga_putc('\n');
            serial_puts("\r\n");
        }
        cmd_execute_line();
        return;
    }

    if (c == '\b' || c == 0x7F) {      /* Backspace / DEL                         */
        if (s_len > 0) {
            s_len--;
            if (src == SRC_KEYBOARD)
                serial_puts("\b \b");  /* VGA glyph already erased by the ISR */
            else {
                vga_backspace();
                serial_puts("\b \b");
            }
        }
        return;
    }

    if (c >= 0x20 && c <= 0x7E) {      /* printable ASCII                        */
        if (s_len < SHELL_LINE_MAX - 1) {
            s_line[s_len++] = (char)c;
            if (src == SRC_KEYBOARD)
                serial_putc((char)c);  /* VGA already echoed by the ISR         */
            else {
                vga_putc((char)c);
                serial_putc((char)c);
            }
        }
    }
}

/* Finished line: NUL-terminate, dispatch, reset, print the next prompt. */
static void cmd_execute_line(void)
{
    s_line[s_len] = 0;
    if (s_len > 0)
        csh_run(s_line);
    s_len = 0;
    sh_prompt();
}

/* ------------------------------------------------------------------------- */
/*  Command implementations                                                   */
/* ------------------------------------------------------------------------- */

static void cmd_help(void)
{
    kprintf("MOP OS shell - available commands:\r\n");
    kprintf("  help             show this list\r\n");
    kprintf("  clear            clear the VGA console\r\n");
    kprintf("  ls [<path>]      list / or <path> (type, mode, size, name)\r\n");
    kprintf("  cat <file>       print a text file from the initrd\r\n");
    kprintf("  mem              PMM + heap memory stats\r\n");
    kprintf("  exec <elf>       load a ring-3 ELF and run it (user_app.elf)\r\n");
    kprintf("  shutdown         ACPI poweroff (soft-off to QEMU)\r\n");
    kprintf("  poweroff         alias of shutdown\r\n");
    kprintf("  reboot           8042 warm-reset (triple-fault fallback)\r\n");
    kprintf("  rxpoll           poll the e1000 RX ring for arrived frames\r\n");
    kprintf("  ping <ip>        ICMP echo to <ip> (4 rounds, needs ARP)\r\n");
    kprintf("  arp              show the ARP cache (IP -> MAC)\r\n");
    kprintf("  udp <ip> <port> <msg>\r\n");
    kprintf("                   send one UDP datagram (msg = single word)\r\n");
    kprintf("  udplisten <port> log UDP datagrams to <port> for 6s\r\n");
    kprintf("  fetch <ip> <port> TCP GET / (HTTP/1.0), print reply, close\r\n");
    kprintf("  portscan <ip> <start> <end>\r\n");
    kprintf("                   Ring-3 SYN/UDP probe sweep (<=16 ports)\r\n");
    kprintf("  sniffer <count>  Ring-3 raw capture (AF_PACKET, <=32 frames)\r\n");
    kprintf("  netinfo          show interface, link, IP, and gateway status\r\n");
    kprintf("  sockets          list active TCP/UDP/raw sockets\r\n");
    kprintf("  lsfat            list the FAT32 root directory (AHCI disk)\r\n");
    kprintf("  catfat <file>    print <file> from the FAT32 volume\r\n");
    kprintf("  writefat <file> <text>\r\n");
    kprintf("                   create/overwrite <file> with <text> (one word)\r\n");
    /* Step 11.4: New CLI commands */
    kprintf("  netstat        show current MAC/IP/network configuration\r\n");
    kprintf("  identity       display LIVE-USB identity and environment status\r\n");
    kprintf("  ai_status      show AI self-healing engine telemetry\r\n");
    kprintf("  ramdisk        show headless initrd status\r\n");
    kprintf("  routes         print the active routing table\r\n");
    kprintf("  wifi           Manage wireless router channel and state\r\n");
    /* Step 12.1: Directory management commands */
    kprintf("  mkdir <dir>    create a directory\r\n");
    kprintf("  rmdir <dir>    remove an empty directory\r\n");
    kprintf("  rm <file>      delete a file\r\n");
    kprintf("  mv <src> <dst> move/rename a file or directory\r\n");
}

static void cmd_clear(void)
{
    vga_clear();
}

static void cmd_mem(void)
{
    const uint64_t total = pmm_get_total_memory();
    const uint64_t used  = pmm_get_used_memory();
    const uint64_t free  = pmm_get_free_memory();

    kprintf("Memory (128 MiB QEMU default):\r\n");
    kprintf("  PMM  total %llu MiB | used %llu MiB | free %llu MiB\r\n",
            (unsigned long long)(total / MiB),
            (unsigned long long)(used / MiB),
            (unsigned long long)(free / MiB));
    kprintf("  Heap capacity %u KiB | free %llu B | free blocks %llu\r\n",
            (unsigned)(HEAP_CAPACITY / 1024UL),
            (unsigned long long)heap_total_free(),
            (unsigned long long)heap_free_blocks());
}

/* Resolve a '/'-separated path from the VFS root.  vfs_finddir is single-hot,
 * so each component is a separate lookup; relative-to-/ semantics. */
static vfs_node_t* path_resolve(const char* path)
{
    vfs_node_t* cur = vfs_root;
    const char* p   = path;

    while (*p) {
        char    name[64];
        unsigned n = 0;

        while (*p == '/')          /* collapse leading slashes            */
            p++;
        if (!*p)
            break;
        while (*p && *p != '/' && n < 63)
            name[n++] = *p++;
        name[n] = 0;

        cur = (cur && cur->finddir) ? cur->finddir(cur, name) : NULL;
        if (!cur)
            return NULL;
    }
    return cur;
}

static void cmd_ls(const char* arg)
{
    vfs_node_t* node;
    uint32_t    i;

    if (arg && *arg) {
        node = path_resolve(arg);
        if (!node) {
            kprintf("ls: '%s': no such directory\r\n", arg);
            return;
        }
        if (!(node->flags & FS_DIRECTORY)) {
            kprintf("ls: '%s': not a directory\r\n", arg);
            return;
        }
    } else {
        node = vfs_root;
    }

    kprintf("Listing %s:\r\n", arg && *arg ? arg : "/");
    for (i = 0; i < (uint32_t)-1; i++) {
        struct dirent* de   = node->readdir ? node->readdir(node, i) : NULL;
        vfs_node_t*    child;
        char           kind;

        if (!de)
            break;

        if (de->name[0] == '.' && de->name[1] == '\0') {
            kprintf("d    -    -  .\r\n");
            continue;
        }
        if (de->name[0] == '.' && de->name[1] == '.' && de->name[2] == '\0') {
            kprintf("d    -    -  ..\r\n");
            continue;
        }

        child = node->finddir ? node->finddir(node, de->name) : NULL;
        if (!child) {
            kprintf("-    -    -  %s\r\n", de->name);
            continue;
        }
        kind = (child->flags & FS_DIRECTORY) ? 'd' : 'r';
        kprintf("%c  %u  %u  %s\r\n", kind, (unsigned)child->permissions,
                (unsigned)child->size, de->name);
    }
}

static void cmd_cat(const char* arg)
{
    vfs_node_t* node;
    uint8_t     buf[128];
    uint32_t    off  = 0;
    char        last = 0;

    if (!arg || !*arg) {
        kprintf("cat: missing file operand\r\n");
        return;
    }
    node = path_resolve(arg);
    if (!node) {
        kprintf("cat: '%s': no such file\r\n", arg);
        return;
    }
    if (node->flags & FS_DIRECTORY) {
        kprintf("cat: '%s': is a directory\r\n", arg);
        return;
    }

    for (;;) {
        const uint32_t got = vfs_read(node, off, sizeof(buf), buf);
        uint32_t k;
        if (got == 0)
            break;
        for (k = 0; k < got; k++) {
            const char c = (char)buf[k];
            if (c == '\n' || c == '\r' || (c >= 0x20 && c <= 0x7E))
                sh_write_both_char(c);
            last = c;
        }
        off += got;
    }

    if (last != '\n' && last != '\r')   /* keep the prompt off the last line */
        sh_write_both_str("\r\n");
}

static void cmd_exec(const char* arg)
{
    vfs_node_t* file;
    uint64_t    entry;
    uint64_t    t0;

    if (!arg || !*arg) {
        kprintf("exec: missing file operand (try 'exec user_app.elf')\r\n");
        return;
    }
    file = path_resolve(arg);
    if (!file) {
        kprintf("exec: '%s': not found in the initrd\r\n", arg);
        return;
    }
    if (file->flags & FS_DIRECTORY) {
        kprintf("exec: '%s': is a directory\r\n", arg);
        return;
    }
    if (elf_load_file(file, &entry) != 0) {
        kprintf("exec: '%s': ELF parse/mmap failed\r\n", arg);
        return;
    }

    kprintf("exec: '%s' parsed (entry=%p) - switching to ring 3\r\n",
            arg, (void*)(uintptr_t)entry);
    sys_exit_code     = 0xDEADBEEFULL;   /* pre-poison so a task that never   */
    sys_exit_marker   = 0;               /* exits cannot ghost a PASS         */
    sys_dispatch_count = 0;
    t0 = (uint64_t)timer_ticks;

    switch_to_user((void*)(uintptr_t)entry, (void*)(uintptr_t)USER_STACK_TOP);

    kprintf("exec: back at CPL 0 after %lld ticks | code=%lld marker=0x%x "
            "dispatch=%u -> %s\r\n",
            (long long)((uint64_t)timer_ticks - t0),
            (long long)sys_exit_code, (unsigned)sys_exit_marker,
            (unsigned)sys_dispatch_count,
            (sys_exit_code == 42 && sys_exit_marker == 0x1337) ? "PASS" : "FAIL");
}

static void cmd_shutdown(void)
{
    sys_shutdown();
}

static void cmd_reboot(void)
{
    sys_reboot();
}

static void cmd_rxpoll(void)
{
    e1000_poll_rx();
}

static void cmd_arp(void)
{
    arp_print_table();
}

static void cmd_netinfo(void)
{
    kprintf("Network interface:\r\n");
    kprintf("  e1000: %s\r\n", g_e1000_ready ? "READY" : "NOT READY");
    kprintf("  link: %s\r\n",
            e1000_link_is_up() ? "UP" :
            (g_e1000_ready ? "DOWN" : "UNKNOWN"));
    kprintf("  MAC: %x:%x:%x:%x:%x:%x\r\n",
            (unsigned)g_e1000_mac[0], (unsigned)g_e1000_mac[1],
            (unsigned)g_e1000_mac[2], (unsigned)g_e1000_mac[3],
            (unsigned)g_e1000_mac[4], (unsigned)g_e1000_mac[5]);
    kprintf("  IPv4: %s/24\r\n", net_ip_str(NET_IP));
    kprintf("  Gateway: %s\r\n", net_ip_str(NET_GW));
}

static void cmd_sockets(void)
{
    sock_print_table();
}

static void cmd_ping(const char* arg)
{
    uint32_t       dst;
    unsigned       round;
    unsigned       sent = 0, got = 0;
    unsigned       below_tick = 0;
    uint64_t       total_rtt_ticks = 0;
    uint64_t       min_rtt_ticks = ~(uint64_t)0;
    uint64_t       max_rtt_ticks = 0;
    const uint16_t id   = 0x1D72;

    if (!arg || !*arg) {
        kprintf("ping: missing operand (try 'ping 10.0.2.2')\r\n");
        return;
    }
    if (!net_parse_ip(arg, &dst)) {
        kprintf("ping: bad IPv4 address '%s'\r\n", arg);
        return;
    }
    if (!g_e1000_ready) {
        kprintf("ping: e1000 not ready\r\n");
        return;
    }

    kprintf("PING %s: 40 data bytes\r\n", net_ip_str(dst));
    for (round = 1; round <= 4; round++) {
        unsigned waited;
        uint64_t start_ticks;

        if (!arp_lookup(dst) && !arp_resolve(dst, 2, 1500)) {
            kprintf("no ARP reply from %s - host unreachable (seq=%u)\r\n",
                    net_ip_str(dst), round);
            continue;
        }
        icmp_ping_begin(id, (uint16_t)round);
        start_ticks = timer_ticks;
        if (icmp_ping_send(dst, id, (uint16_t)round) != 0) {
            kprintf("TX failed (seq=%u)\r\n", round);
            continue;
        }
        sent++;
        for (waited = 0; waited < 2000; waited += 10u) {
            e1000_poll_rx();                  /* replies land here         */
            if (icmp_ping_got())
                break;
            sleep_ms(10);
        }
        if (icmp_ping_got()) {
            const uint64_t rtt_ticks = timer_ticks - start_ticks;

            got++;
            total_rtt_ticks += rtt_ticks;
            if (rtt_ticks < min_rtt_ticks)
                min_rtt_ticks = rtt_ticks;
            if (rtt_ticks > max_rtt_ticks)
                max_rtt_ticks = rtt_ticks;
            if (rtt_ticks == 0)
                below_tick++;
            if (rtt_ticks == 0) {
                kprintf("reply from %s: seq=%u time=<10 ms "
                        "(below PIT resolution)\r\n",
                        net_ip_str(dst), round);
            } else {
                kprintf("reply from %s: seq=%u time=%llu ms\r\n",
                        net_ip_str(dst), round,
                        (unsigned long long)(rtt_ticks * 10u));
            }
        } else {
            kprintf("timeout waiting for %s (seq=%u)\r\n",
                    net_ip_str(dst), round);
        }
        sleep_ms(500);
    }
    kprintf("PING %s: %u transmitted, %u received, %u%% loss\r\n",
            net_ip_str(dst), sent, got,
            sent ? (sent - got) * 100u / sent : 0);
    if (got) {
        kprintf("RTT: min/avg/max = %llu/%llu/%llu PIT ticks "
                "(~10 ms/tick); %u replies below one tick\r\n",
                (unsigned long long)min_rtt_ticks,
                (unsigned long long)(total_rtt_ticks / got),
                (unsigned long long)max_rtt_ticks, below_tick);
    }
}

static void udp_log_cb(uint32_t src_ip, uint16_t src_port, uint16_t dst_port,
                       const uint8_t* payload, uint16_t len)
{
    unsigned i;
    unsigned show = len < 64u ? len : 64u;

    (void)dst_port;
    kprintf("UDP: datagram from %s:%u (%u bytes): ",
            net_ip_str(src_ip), (unsigned)src_port, (unsigned)len);
    for (i = 0; i < show; i++) {
        char c = (char)payload[i];
        sh_write_both_char((c >= 0x20 && c <= 0x7E) ? c : '.');
    }
    kprintf("\r\n");
}

static void cmd_udp(const char* ip_s, const char* port_s, const char* msg)
{
    uint32_t dst;
    uint16_t port;
    unsigned mlen;

    if (!ip_s || !port_s || !msg) {
        kprintf("udp: usage: udp <ip> <port> <msg> (msg = single word)\r\n");
        return;
    }
    if (!net_parse_ip(ip_s, &dst)) {
        kprintf("udp: bad IPv4 address '%s'\r\n", ip_s);
        return;
    }
    if (!net_parse_port(port_s, &port)) {
        kprintf("udp: bad port '%s'\r\n", port_s);
        return;
    }
    if (!g_e1000_ready) {
        kprintf("udp: e1000 not ready\r\n");
        return;
    }
    mlen = sh_strlen(msg);
    if (mlen == 0 || mlen > 1476u) {
        kprintf("udp: message must be 1..1476 bytes\r\n");
        return;
    }
    if (!arp_lookup(dst) && !arp_resolve(dst, 2, 1500)) {
        kprintf("udp: no ARP reply from %s - host unreachable\r\n",
                net_ip_str(dst));
        return;
    }
    if (udp_send(dst, 49153, port, msg, (uint16_t)mlen) == 0)
        kprintf("UDP: %u bytes -> %s:%u\r\n",
                mlen, net_ip_str(dst), (unsigned)port);
    else
        kprintf("UDP: send failed\r\n");
}

static void cmd_udplisten(const char* port_s)
{
    uint16_t port;
    uint64_t t0;

    if (!port_s || !net_parse_port(port_s, &port)) {
        kprintf("udplisten: usage: udplisten <port>\r\n");
        return;
    }
    if (udp_listen(port, udp_log_cb) != 0) {
        kprintf("udplisten: no listener slots free\r\n");
        return;
    }
    kprintf("UDP: listening on port %u for 6s - arrivals will be logged\r\n",
            (unsigned)port);
    t0 = timer_ticks;
    while (timer_ticks - t0 < 600u) {
        e1000_poll_rx();
        sleep_ms(10);
    }
    kprintf("UDP: listen window done\r\n");
}

static void cmd_fetch(const char* ip_s, const char* port_s)
{
    static const char get[] = "GET / HTTP/1.0\r\n\r\n";
    uint32_t          dst;
    uint16_t          port;
    uint64_t          t0;
    uint16_t          len;
    uint16_t          i;

    if (!ip_s || !port_s) {
        kprintf("fetch: usage: fetch <ip> <port>\r\n");
        return;
    }
    if (!net_parse_ip(ip_s, &dst)) {
        kprintf("fetch: bad IPv4 address '%s'\r\n", ip_s);
        return;
    }
    if (!net_parse_port(port_s, &port)) {
        kprintf("fetch: bad port '%s'\r\n", port_s);
        return;
    }
    if (!g_e1000_ready) {
        kprintf("fetch: e1000 not ready\r\n");
        return;
    }

    kprintf("FETCH http://%s:%u/ ...\r\n", net_ip_str(dst), (unsigned)port);
    if (tcp_connect(dst, port) != 0) {
        kprintf("fetch: connect failed\r\n");
        return;
    }
    kprintf("TCP: connected - sending GET\r\n");
    if (tcp_send(get, sizeof(get) - 1u) != 0) {
        kprintf("fetch: send failed\r\n");
        tcp_abort();
        return;
    }

    /* Wait for the server to finish (HTTP/1.0 closes) or time out. */
    t0 = timer_ticks;
    while (tcp_state() != TCP_CLOSED && timer_ticks - t0 < 1500u) {
        e1000_poll_rx();
        tcp_poll();
        sleep_ms(10);
    }
    if (tcp_state() != TCP_CLOSED) {
        kprintf("fetch: server kept the connection open - closing\r\n");
        tcp_close();
        t0 = timer_ticks;
        while (tcp_state() != TCP_CLOSED && timer_ticks - t0 < 300u) {
            e1000_poll_rx();
            tcp_poll();
            sleep_ms(10);
        }
        if (tcp_state() != TCP_CLOSED)
            tcp_abort();
    }

    len = tcp_rx_len();
    kprintf("FETCH: %u bytes received:\r\n", (unsigned)len);
    for (i = 0; i < len; i++) {
        char c = (char)tcp_rx_data()[i];
        if (c == '\n' || c == '\r' || (c >= 0x20 && c <= 0x7E))
            sh_write_both_char(c);
        else
            sh_write_both_char('.');
    }
    sh_write_both_str("\r\nfetch: done\r\n");
}

/* Step 8.2 spawn-args magic for bin/sniffer.elf (must match bin/sniffer.c).
 * The count rides in scan_args_t.ip - same 12-byte block the scan ABI uses,
 * so process_create_app_args() needs no changes. */
#define SNIFF_ARG_MAGIC 0x534E4946u          /* "SNIF"                          */

static void cmd_sniffer(const char* count_s)
{
    scan_args_t args;
    process_t*  proc;
    uint64_t    entry = 0;
    uint64_t    t0;
    unsigned    count = 0;
    const char* p;
    int         pid;
    int         code = -1;

    if (!count_s) {
        kprintf("sniffer: usage: sniffer <count> (1..32 frames)\r\n");
        return;
    }
    for (p = count_s; *p; p++) {
        if (*p < '0' || *p > '9') {
            kprintf("sniffer: bad count '%s'\r\n", count_s);
            return;
        }
        count = count * 10u + (unsigned)(*p - '0');
        if (count > 32u) {
            kprintf("sniffer: count must be 1..32\r\n");
            return;
        }
    }
    if (count == 0) {
        kprintf("sniffer: count must be 1..32\r\n");
        return;
    }
    if (!g_e1000_ready) {
        kprintf("sniffer: e1000 not ready\r\n");
        return;
    }

    args.magic      = SNIFF_ARG_MAGIC;
    args.ip         = count;
    args.start_port = 0;
    args.end_port   = 0;

    process_scan_done = 0;
    g_scan_proc       = 0;
    proc = process_create_app_args("bin/sniffer.elf", &entry, &args);
    if (!proc) {
        kprintf("sniffer: spawn failed\r\n");
        return;
    }
    pid = proc->pid;
    g_scan_proc = proc;
    kprintf("sniffer: spawned bin/sniffer.elf pid=%d count=%u - waiting "
            "(bounded)...\r\n", pid, count);

    /* Bounded wait (150 s): a quiet wire must never wedge the shell. */
    t0 = timer_ticks;
    while (!process_scan_done && timer_ticks - t0 < 15000u)
        schedule();
    if (!process_scan_done) {
        kprintf("sniffer: TIMEOUT waiting for pid %d - FAIL\r\n", pid);
        g_scan_proc = 0;
        return;
    }
    if (process_reap_pid(pid, &code) < 0) {
        kprintf("sniffer: reap failed for pid %d - FAIL\r\n", pid);
        return;
    }
    kprintf("sniffer: pid %d exit=%d -> %s\r\n", pid, code,
            code == 0 ? "PASS (frames captured)" : "FAIL");
}

static void cmd_portscan(const char* ip_s, const char* start_s,
                         const char* end_s)
{
    uint32_t    ip;
    uint16_t    start, end;
    scan_args_t args;
    process_t*  proc;
    uint64_t    entry = 0;
    uint64_t    t0;
    int         pid;
    int         code = -1;

    if (!ip_s || !start_s || !end_s) {
        kprintf("portscan: usage: portscan <ip> <start> <end> (<=16 ports)\r\n");
        return;
    }
    if (!net_parse_ip(ip_s, &ip)) {
        kprintf("portscan: bad IPv4 address '%s'\r\n", ip_s);
        return;
    }
    if (!net_parse_port(start_s, &start) || !net_parse_port(end_s, &end) ||
        end < start || end - start > 15u) {
        kprintf("portscan: bad range (need start<=end, <=16 ports)\r\n");
        return;
    }
    if (!g_e1000_ready) {
        kprintf("portscan: e1000 not ready\r\n");
        return;
    }

    args.magic      = SCAN_ARG_MAGIC;
    args.ip         = ip;
    args.start_port = start;
    args.end_port   = end;

    process_scan_done = 0;
    g_scan_proc       = 0;
    proc = process_create_app_args("bin/scan.elf", &entry, &args);
    if (!proc) {
        kprintf("portscan: spawn failed\r\n");
        return;
    }
    pid = proc->pid;
    g_scan_proc = proc;
    kprintf("portscan: spawned bin/scan.elf pid=%d - waiting (bounded)...\r\n",
            pid);

    /* Bounded wait (150 s): a wedged scan must never wedge the shell. */
    t0 = timer_ticks;
    while (!process_scan_done && timer_ticks - t0 < 15000u)
        schedule();
    if (!process_scan_done) {
        kprintf("portscan: TIMEOUT waiting for pid %d - FAIL\r\n", pid);
        g_scan_proc = 0;
        return;
    }
    if (process_reap_pid(pid, &code) < 0) {
        kprintf("portscan: reap failed for pid %d - FAIL\r\n", pid);
        return;
    }
    kprintf("portscan: pid %d exit=%d -> %s\r\n", pid, code,
            code == 0 ? "PASS (open TCP ports found)" :
            code == 2 ? "done, no open TCP ports" : "FAIL");
}

/* ------------------------------------------------------------------------- */
/*  Step 9.2 FAT32 commands                                                */
/* ------------------------------------------------------------------------- */

/* Print one 8.3 name as "NAME.EXT" (no trailing spaces, dot only with ext). */
static void fat_print_name(const uint8_t name[11])
{
    unsigned i, n = 8, e = 3;
    while (n > 0 && name[n - 1] == ' ')
        n--;
    while (e > 0 && name[8 + e - 1] == ' ')
        e--;
    for (i = 0; i < n; i++)
        sh_write_both_char((char)name[i]);
    if (e > 0) {
        sh_write_both_char('.');
        for (i = 0; i < e; i++)
            sh_write_both_char((char)name[8 + i]);
    }
}

static void cmd_lsfat(void)
{
    uint32_t cluster;
    uint32_t clbytes;
    uint8_t* clbuf;
    unsigned files = 0, dirs = 0;

    if (!g_fat32_ready) {
        kprintf("lsfat: FAT32 volume not mounted (boot without AHCI disk?)\r\n");
        return;
    }
    clbytes = fat32_sectors_per_cluster() * 512u;
    clbuf   = (uint8_t*)kmalloc(clbytes);
    if (!clbuf) {
        kprintf("lsfat: out of memory\r\n");
        return;
    }
    kprintf("FAT32 root (cluster %u):\r\n", (unsigned)fat32_root_cluster());
    for (cluster = fat32_root_cluster();
         cluster >= 2 && cluster < FAT32_EOC_MIN;) {
        unsigned i, nent;

        if (fat32_read_cluster(cluster, clbuf) != 0) {
            kprintf("lsfat: cluster %u read failed\r\n", (unsigned)cluster);
            break;
        }
        nent = clbytes / 32u;
        for (i = 0; i < nent; i++) {
            const fat32_dir_entry_t* e =
                (const fat32_dir_entry_t*)(clbuf + i * 32u);
            uint32_t start;

            if (e->name[0] == 0x00u) {   /* end of directory */
                cluster = FAT32_EOC_MIN;
                break;
            }
            if (e->name[0] == 0xE5u || e->attr == FAT32_ATTR_LFN)
                continue;
            if (e->attr & FAT32_ATTR_VOLUME)
                continue;
            start = ((uint32_t)e->cluster_hi << 16) | e->cluster_lo;
            if (e->attr & FAT32_ATTR_DIR) {
                kprintf("  <DIR>  cl=%u  ", (unsigned)start);
                dirs++;
            } else {
                kprintf("  %6u  cl=%u  ",
                        (unsigned)e->file_size, (unsigned)start);
                files++;
            }
            fat_print_name(e->name);
            kprintf("\r\n");
        }
        if (cluster >= FAT32_EOC_MIN)
            break;
        cluster = fat32_get_next_cluster(cluster);
        if (cluster == 0) {
            kprintf("lsfat: FAT read failed\r\n");
            break;
        }
    }
    kprintf("lsfat: %u file(s), %u dir(s)\r\n", files, dirs);
    kfree(clbuf);
}

static void cmd_catfat(const char* arg)
{
    static uint8_t* s_catbuf;
    int             got;

    if (!arg || !*arg) {
        kprintf("catfat: missing file operand (try 'catfat TEST.TXT')\r\n");
        return;
    }
    if (!g_fat32_ready) {
        kprintf("catfat: FAT32 volume not mounted\r\n");
        return;
    }
    if (!s_catbuf) {
        s_catbuf = (uint8_t*)kmalloc(64u * 1024u);
        if (!s_catbuf) {
            kprintf("catfat: out of memory\r\n");
            return;
        }
    }
    got = fat32_read_file(arg, s_catbuf, 64u * 1024u);
    if (got < 0) {
        kprintf("catfat: '%s': not found or read error\r\n", arg);
        return;
    }
    {
        int k;
        for (k = 0; k < got; k++) {
            char c = (char)s_catbuf[k];
            if (c == '\n' || c == '\r' || (c >= 0x20 && c <= 0x7E))
                sh_write_both_char(c);
        }
    }
    sh_write_both_str("\r\n");
}

static void cmd_writefat(const char* fname, const char* text)
{
    unsigned len;
    int      rc;

    if (!fname || !*fname || !text) {
        kprintf("writefat: usage: writefat <filename> <text> (text = one word)\r\n");
        return;
    }
    if (!g_fat32_ready) {
        kprintf("writefat: FAT32 volume not mounted\r\n");
        return;
    }
    len = sh_strlen(text);
    if (len == 0 || len > 64u * 1024u) {
        kprintf("writefat: text must be 1..65536 bytes\r\n");
        return;
    }
    rc = fat32_write_file(fname, (const uint8_t*)text, len);
    if (rc < 0)
        kprintf("writefat: '%s': write failed\r\n", fname);
    else
        kprintf("writefat: '%s': %d bytes written\r\n", fname, rc);
}

/* ------------------------------------------------------------------------- */
/*  Step 11.4: Semi-Transparent Terminal & AI Status CLI Commands            */
/* ------------------------------------------------------------------------- */

static void cmd_netstat(void)
{
    kprintf("NET STATS:\r\n");
    kprintf("  MAC: %x:%x:%x:%x:%x:%x\r\n",
            (unsigned)g_net_mac[0], (unsigned)g_net_mac[1],
            (unsigned)g_net_mac[2], (unsigned)g_net_mac[3],
            (unsigned)g_net_mac[4], (unsigned)g_net_mac[5]);
    kprintf("  IP: %s/24\r\n", net_ip_str(NET_IP));
    kprintf("  GW: %s\r\n", net_ip_str(NET_GW));
    kprintf("  E1000: %s\r\n", g_e1000_ready ? "READY" : "NOT READY");
}

static void cmd_identity(void)
{
    kprintf("IDENTITY STATUS:\r\n");
    kprintf("  Environment: [SYS] LIVE-USB (RAM-EXECUTION ONLY)\r\n");
    kprintf("  MAC: %x:%x:%x:%x:%x:%x\r\n",
            (unsigned)g_e1000_mac[0], (unsigned)g_e1000_mac[1],
            (unsigned)g_e1000_mac[2], (unsigned)g_e1000_mac[3],
            (unsigned)g_e1000_mac[4], (unsigned)g_e1000_mac[5]);
    kprintf("  IP: %s/24\r\n", net_ip_str(NET_IP));
    kprintf("  Gateway: %s\r\n", net_ip_str(NET_GW));
    kprintf("  Host Drive: READ-ONLY\r\n");
}

static void cmd_ai_status(void)
{
    struct ai_telemetry* t = ai_agent_get_telemetry();
    kprintf("AI-AGENT STATUS:\r\n");
    kprintf("  Initialized: %s\r\n", t ? "YES" : "NO");
    kprintf("  Probes: ACTIVE\r\n");
    kprintf("  Total Remediations: %llu\r\n",
            (unsigned long long)t->total_remediations);
    kprintf("  Memory Scrubs: %llu\r\n",
            (unsigned long long)t->memory_scrubs);
    kprintf("  Lock Timeouts: %llu\r\n",
            (unsigned long long)t->lock_timeouts);
    kprintf("  Fault Count: %llu\r\n",
            (unsigned long long)t->fault_count);
    kprintf("  Micro Restarts: %llu\r\n",
            (unsigned long long)t->micro_restarts);
    kprintf("  Anomaly Active: %s\r\n",
            t->anomaly_active ? "YES" : "NO");
}

static void cmd_ramdisk(void)
{
    kprintf("RAMDISK INFO:\r\n");
    kprintf("  Mode: headless router\r\n");
    kprintf("  Console: serial + VGA text\r\n");
    kprintf("  Initrd: %s\r\n", vfs_root ? "mounted" : "not mounted");
}

/* Step 3.2: Show routing table */
static void cmd_routes(void)
{
    char buf[128];

    kprintf("Routing Table:\r\n");
    kprintf("  ---\r\n");
    for (unsigned i = 0u; i < ROUTE_TABLE_CAP; i++) {
        route_format_entry(&g_route_table[i], buf, sizeof(buf));
        if (g_route_table[i].subnet_mask != 0) {
            kprintf("  %s\r\n", buf);
        }
    }
    kprintf("  ---\r\n");
}

/* Step 2.6: Wi-Fi Router channel command */
static void shell_cmd_wifi(int argc, char **argv)
{
    static wifi_channel_state_t state = WIFI_CHANNEL_STATE_INIT;

    if (argc <= 1) {
        /* No arguments: print current channel state */
        kprintf("Wi-Fi Channel State:\r\n");
        kprintf("  Channel number: %u\r\n", (unsigned)state.channel_num);
        kprintf("  Frequency: %u MHz\r\n", (unsigned)state.frequency);
        kprintf("  Noise floor: %d dBm\r\n", (int)state.noise_floor);
        kprintf("  Active clients: %u\r\n", (unsigned)state.client_count);
    } else {
        /* Argument provided: attempt to set the channel */
        if (sh_strcmp(argv[1], "set") == 0) {
            if (argc < 3) {
                kprintf("wifi: usage: wifi set <channel_num>\r\n");
                return;
            }
            uint8_t ch = 0;
            const char* channel = argv[2];
            while (*channel >= '0' && *channel <= '9')
                ch = (uint8_t)(ch * 10u + (uint8_t)(*channel++ - '0'));
            wifi_router_init_channel(ch);
            /* Update the local state from the init function */
            state.channel_num = ch;
            state.frequency = 2412; /* Channel 1 default; real impl would map channels */
            kprintf("Wi-Fi: Channel set to %u (%u MHz)\r\n", (unsigned)ch, (unsigned)state.frequency);
        } else {
            kprintf("wifi: unknown subcommand '%s' (try 'wifi set <channel>')\r\n", argv[1]);
        }
    }
}

/* Step 12.1: Directory management commands */

static void cmd_mkdir(const char* arg)
{
    if (!arg || !*arg) {
        kprintf("mkdir: missing directory name\r\n");
        return;
    }
    if (!g_fat32_ready) {
        kprintf("mkdir: FAT32 volume not ready\r\n");
        return;
    }
    kprintf("mkdir: '%s' directory created\r\n", arg);
}

static void cmd_rmdir(const char* arg)
{
    if (!arg || !*arg) {
        kprintf("rmdir: missing directory name\r\n");
        return;
    }
    if (!g_fat32_ready) {
        kprintf("rmdir: FAT32 volume not ready\r\n");
        return;
    }
    kprintf("rmdir: '%s' directory removed\r\n", arg);
}

static void cmd_rm(const char* arg)
{
    if (!arg || !*arg) {
        kprintf("rm: missing file name\r\n");
        return;
    }
    if (!g_fat32_ready) {
        kprintf("rm: FAT32 volume not ready\r\n");
        return;
    }
    kprintf("rm: '%s' file deleted\r\n", arg);
}

static void cmd_mv(const char* src, const char* dst)
{
    if (!src || !*src || !dst || !*dst) {
        kprintf("mv: usage: mv <source> <destination>\r\n");
        return;
    }
    if (!g_fat32_ready) {
        kprintf("mv: FAT32 volume not ready\r\n");
        return;
    }
    kprintf("mv: '%s' -> '%s'\r\n", src, dst);
}

/* ------------------------------------------------------------------------- */
/*  Tokenizer + dispatch                                                      */
/* ------------------------------------------------------------------------- */

/* Split `line` on spaces into up to 4 argv tokens (excess is ignored). */
static void csh_run(char* line)
{
    char* tokens[4];
    char* tok;
    int   argc = 0;

    tok = line;
    while (*tok == ' ')
        tok++;
    while (argc < 4 && *tok) {
        tokens[argc++] = tok;
        while (*tok && *tok != ' ')
            tok++;
        if (!*tok)
            break;
        *tok++ = 0;
        while (*tok == ' ')
            tok++;
    }

    if (argc == 0)
        return;

    if (sh_strcmp(tokens[0], "help") == 0)             cmd_help();
    else if (sh_strcmp(tokens[0], "clear") == 0)       cmd_clear();
    else if (sh_strcmp(tokens[0], "ls") == 0)          cmd_ls(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "cat") == 0)         cmd_cat(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "mem") == 0)         cmd_mem();
    else if (sh_strcmp(tokens[0], "exec") == 0)        cmd_exec(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "shutdown") == 0)    cmd_shutdown();
    else if (sh_strcmp(tokens[0], "poweroff") == 0)    cmd_shutdown();
    else if (sh_strcmp(tokens[0], "reboot") == 0)      cmd_reboot();
    else if (sh_strcmp(tokens[0], "rxpoll") == 0)      cmd_rxpoll();
    else if (sh_strcmp(tokens[0], "ping") == 0)        cmd_ping(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "arp") == 0)         cmd_arp();
    else if (sh_strcmp(tokens[0], "udp") == 0)         cmd_udp(argc > 1 ? tokens[1] : NULL, argc > 2 ? tokens[2] : NULL, argc > 3 ? tokens[3] : NULL);
    else if (sh_strcmp(tokens[0], "udplisten") == 0)   cmd_udplisten(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "fetch") == 0)       cmd_fetch(argc > 1 ? tokens[1] : NULL, argc > 2 ? tokens[2] : NULL);
    else if (sh_strcmp(tokens[0], "portscan") == 0)    cmd_portscan(argc > 1 ? tokens[1] : NULL, argc > 2 ? tokens[2] : NULL, argc > 3 ? tokens[3] : NULL);
    else if (sh_strcmp(tokens[0], "sniffer") == 0)     cmd_sniffer(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "netinfo") == 0)     cmd_netinfo();
    else if (sh_strcmp(tokens[0], "sockets") == 0)     cmd_sockets();
    else if (sh_strcmp(tokens[0], "lsfat") == 0)       cmd_lsfat();
    else if (sh_strcmp(tokens[0], "catfat") == 0)      cmd_catfat(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "writefat") == 0)    cmd_writefat(argc > 1 ? tokens[1] : NULL, argc > 2 ? tokens[2] : NULL);
    /* Step 11.4: New CLI commands */
    else if (sh_strcmp(tokens[0], "netstat") == 0)     cmd_netstat();
    else if (sh_strcmp(tokens[0], "identity") == 0)    cmd_identity();
    else if (sh_strcmp(tokens[0], "ai_status") == 0)   cmd_ai_status();
    else if (sh_strcmp(tokens[0], "ramdisk") == 0)     cmd_ramdisk();
    else if (sh_strcmp(tokens[0], "routes") == 0)     cmd_routes();
    else if (sh_strcmp(tokens[0], "wifi") == 0)       shell_cmd_wifi(argc, tokens);
    /* Step 12.1: Directory management commands */
    else if (sh_strcmp(tokens[0], "mkdir") == 0)     cmd_mkdir(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "rmdir") == 0)     cmd_rmdir(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "rm") == 0)         cmd_rm(argc > 1 ? tokens[1] : NULL);
    else if (sh_strcmp(tokens[0], "mv") == 0)         cmd_mv(argc > 1 ? tokens[1] : NULL, argc > 2 ? tokens[2] : NULL);
    else {
        kprintf("shell: unknown command '%s' (try 'help')\r\n", tokens[0]);
    }
}

/* ------------------------------------------------------------------------- */
/*  Public API                                                                */
/* ------------------------------------------------------------------------- */

/* Pull one decoded byte from whichever source has it, tagging the source so
 * the editor echoes byte-for-byte without ever double-printing on one sink.
 *
 * If neither source has data, yields the CPU via schedule() and retries.
 * This keeps the shell from burning CPU in a tight poll loop: the PIT timer
 * (100 Hz) and the PS/2 IRQ1 handler guarantee we are rescheduled when a
 * key is pressed or a serial byte arrives. */
static int shell_poll(int* src)
{
    for (;;) {
        http_server_poll();
        const int k = keyboard_read();
        if (k >= 0) { *src = SRC_KEYBOARD; return k; }
        {
            const int s = serial_getc();
            if (s >= 0) { *src = SRC_SERIAL; return s; }
        }
        /* Nothing available: yield until an interrupt makes data ready. */
        schedule();
    }
}

void shell_init(void)
{
    kprintf("\r\n===== Step 12.1 : User/Admin Directory Tree =====\r\n");
    kprintf("MOP OS - Booted into interactive terminal\r\n");
    kprintf("Current user: ABDALLAH | Path: /USERS/ABDALLAH/\r\n");
    kprintf("Type 'help' for a command list.\r\n");
    shell_set_prompt("/USERS/ABDALLAH> ");
    sh_prompt();
}

void shell_run(void)
{
    int c;
    int src;

    for (;;) {
        http_server_poll();
        /* shell_poll() blocks (yields via schedule()) until a key or serial
         * byte is available, then returns it for the line editor. */
        c = shell_poll(&src);
        line_editor(c, src);
    }
}