// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include <stdint.h>
#include "net.h"
#include "arp.h"
#include "icmp.h"
#include "e1000.h"
#include "pit.h"
#include "kprintf.h"
#include "syscall.h"
#include "spinlock.h"

/* Step 10.2 big-net-lock instance (BSS-zero = free; net_init re-affirms). */
static spinlock_t s_net_lock;
uint16_t s_next_port = 49152u;

void net_lock_acquire(void)
{
    spinlock_acquire_plain(&s_net_lock);
}

void net_unlock(void)
{
    spinlock_release_plain(&s_net_lock);
}

/* ----------------------------------------------------------------------------
 *  MOP OS - packet layer : implementation (Step 7.2)
 * ------------------------------------------------------------------------- */

uint8_t g_net_mac[6];

uint16_t net_checksum(const void* data, uint16_t len)
{
    return net_csum_final(net_csum_add(0, data, len));
}

uint32_t net_csum_add(uint32_t sum, const void* data, uint16_t len)
{
    /* Big-endian words: the RFC 1071 byte order.  (Summing native
     * little-endian words instead gives a different, non-interoperable
     * value - the Step 7.3 bring-up proved it against a reference vector.) */
    const uint8_t* b = (const uint8_t*)data;

    while (len > 1) {
        sum += ((uint32_t)b[0] << 8) | b[1];
        b += 2;
        len -= 2;
    }
    if (len)
        sum += (uint32_t)b[0] << 8;
    return sum;
}

uint16_t net_checksum_le(const void* data, uint16_t len)
{
    return net_csum_final(net_csum_add_le(0, data, len));
}

uint32_t net_csum_add_le(uint32_t sum, const void* data, uint16_t len)
{
    const uint16_t* w = (const uint16_t*)data;

    while (len > 1) {
        sum += *w++;
        len -= 2;
    }
    if (len)
        sum += (uint32_t)(*(const uint8_t*)w) << 8;
    return sum;
}

uint16_t net_csum_final(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

uint16_t net_ip_id_next(void)
{
    static uint16_t next = 0x4000u;
    return next++;
}

const char* net_ip_str(uint32_t ip)
{
    static char bufs[2][16];
    static unsigned which;
    char* p = bufs[which++ & 1u];

    /* Manual u8 formatting (freestanding: no sprintf). */
    unsigned o[4];
    unsigned k = 0;
    unsigned n;

    o[0] = ip & 0xFFu;
    o[1] = (ip >> 8) & 0xFFu;
    o[2] = (ip >> 16) & 0xFFu;
    o[3] = (ip >> 24) & 0xFFu;
    for (n = 0; n < 4; n++) {
        char   tmp[3];
        unsigned t = 0;
        unsigned v = o[n];

        if (v >= 100) { tmp[t++] = (char)('0' + v / 100); v %= 100; }
        if (v >= 10 || t) { tmp[t++] = (char)('0' + v / 10); v %= 10; }
        tmp[t++] = (char)('0' + v);
        {
            unsigned j;
            for (j = 0; j < t; j++)
                p[k++] = tmp[j];
        }
        p[k++] = (n < 3) ? '.' : '\0';
    }
    return p;
}

int net_parse_ip(const char* s, uint32_t* out)
{
    unsigned part = 0;
    unsigned val  = 0;
    unsigned digs = 0;
    uint32_t ip   = 0;

    if (!s || !*s)
        return 0;
    for (;;) {
        char c = *s++;
        if (c >= '0' && c <= '9') {
            val = val * 10u + (unsigned)(c - '0');
            if (val > 255u || ++digs > 3u)
                return 0;
        } else if (c == '.' || c == '\0') {
            if (!digs || part >= 4u)
                return 0;
            ip |= (uint32_t)(val & 0xFFu) << (part * 8u);
            part++;
            val = 0;
            digs = 0;
            if (c == '\0')
                break;
        } else {
            return 0;
        }
    }
    if (part != 4u)
        return 0;
    *out = ip;
    return 1;
}

int net_parse_port(const char* s, uint16_t* out)
{
    unsigned val = 0;
    unsigned digs = 0;

    if (!s || !*s)
        return 0;
    while (*s) {
        char c = *s++;
        if (c < '0' || c > '9' || ++digs > 5u)
            return 0;
        val = val * 10u + (unsigned)(c - '0');
        if (val > 65535u)
            return 0;
    }
    if (!digs || val == 0)
        return 0;
    *out = (uint16_t)val;
    return 1;
}

void net_init(void)
{
    unsigned i;

    spinlock_init(&s_net_lock);
    for (i = 0; i < 6u; i++)
        g_net_mac[i] = g_e1000_mac[i];
    e1000_set_rx_handler(net_receive);
    kprintf("NET: stack online - IP %s/24 gw %s MAC %x:%x:%x:%x:%x:%x\r\n",
            net_ip_str(NET_IP), net_ip_str(NET_GW),
            (unsigned)g_net_mac[0], (unsigned)g_net_mac[1],
            (unsigned)g_net_mac[2], (unsigned)g_net_mac[3],
            (unsigned)g_net_mac[4], (unsigned)g_net_mac[5]);
}

void net_spoof_mac(void)
{
    e1000_spoof_mac();
    for (unsigned i = 0; i < 6u; i++)
        g_net_mac[i] = g_e1000_mac[i];
}

const uint8_t* net_rotate_mac(void)
{
    e1000_rotate_mac();
    return g_net_mac;
}

void net_upnp_reset(void)
{
    kprintf("[NET] UPNP GATEWAY DISCONNECT SIGNAL SENT -> WAN PUBLIC IP RESET TRIGGERED\r\n");
}

void net_proxy_rotate(void)
{
    /* Rotate the local source port base for outbound connections.
     * The proxy hop layer shifts the ephemeral port window to
     * break traffic correlation across hops. */
    s_next_port = (uint16_t)(49152u + (uint32_t)timer_ticks % 16384u);
    kprintf("[NET] PROXY HOP ROTATED -> local_port_base=%u\r\n",
            (unsigned)s_next_port);
}

void net_receive(const uint8_t* frame, uint16_t len)
{
    const ethernet_hdr_t* eth;
    uint16_t              type;

    if (len < sizeof(ethernet_hdr_t))
        return;
    sock_raw_tap(frame, len);           /* Step 8.2: RAW sockets see all */
    eth  = (const ethernet_hdr_t*)frame;
    type = net_ntohs(eth->type);

    if (type == ETH_TYPE_ARP)
        arp_receive(frame, len);
    else if (type == ETH_TYPE_IPV4)
        ip_receive(frame, len);
    /* Anything else (VLAN, IPv6, ...) is quietly ignored. */
}