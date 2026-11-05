// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include <stdint.h>
#include <stddef.h>
#include "routing.h"
#include "kprintf.h"
#include "spinlock.h"
#include "net.h"

/* ----------------------------------------------------------------------------
 *  Global routing table and lock (defined here so definitions are visible;
 *  the array is emitted in the BSS via the extern in routing.h).
 * -------------------------------------------------------------------------- */
route_entry_t g_route_table[ROUTE_TABLE_CAP];
spinlock_t    s_routing_lock;

/* ============================================================================
 *  Helper: route_prefix_length
 *  Returns the number of leading 1-bits in the netmask (0..32).
 * -------------------------------------------------------------------------- */
static uint8_t route_prefix_length(uint32_t mask)
{
    uint8_t  plen = 0;
    uint32_t m  = mask;

    while (m) {
        m <<= 1;
        plen++;
    }
    return plen;
}

/* ============================================================================
 *  route_init - initialise with loopback + default gateway
 * ============================================================================ */
void route_init(void)
{
    uint32_t mask_24 = IPV4(255, 255, 255, 0);

    /* Clear the table */
    for (unsigned i = 0u; i < ROUTE_TABLE_CAP; i++) {
        g_route_table[i].dest_ip    = 0;
        g_route_table[i].subnet_mask = 0;
        g_route_table[i].gateway_ip  = 0;
        g_route_table[i].iface_id   = 0;
        g_route_table[i].metric     = 0xFFFF;
    }

    /* Loopback: 127.0.0.0/8 -> direct delivery, interface 0 */
    route_add_entry(IPV4(127, 0, 0, 0), mask_24, 0, 0, 0);

    /* Default gateway: 0.0.0.0/0 -> via NET_GW, interface 0 */
    route_add_entry(0, 0, NET_GW, 0, 1);
}

/* ============================================================================
 *  route_add_entry - add or update a route
 * ============================================================================ */
int route_add_entry(uint32_t dest, uint32_t mask, uint32_t gw, uint8_t iface,
                    uint16_t metric)
{
    if (mask == 0 && dest != 0)
        return -1;                      /* malformed */

    spinlock_acquire_plain(&s_routing_lock);

    /* Find an empty slot or exact-match update */
    for (unsigned i = 0u; i < ROUTE_TABLE_CAP; i++) {
        /* Exact match: update in-place */
        if (g_route_table[i].subnet_mask == mask &&
            g_route_table[i].dest_ip    == dest) {
            g_route_table[i].gateway_ip = gw;
            g_route_table[i].iface_id   = iface;
            g_route_table[i].metric     = metric;
            spinlock_release_plain(&s_routing_lock);
            return 0;
        }
        /* Empty slot */
        if (g_route_table[i].subnet_mask == 0) {
            g_route_table[i].dest_ip    = dest;
            g_route_table[i].subnet_mask = mask;
            g_route_table[i].gateway_ip  = gw;
            g_route_table[i].iface_id   = iface;
            g_route_table[i].metric     = metric;
            spinlock_release_plain(&s_routing_lock);
            return 0;
        }
    }

    /* Table full – try to replace the lowest-metric entry */
    unsigned worst = 0;
    for (unsigned i = 1u; i < ROUTE_TABLE_CAP; i++) {
        if (g_route_table[i].metric < g_route_table[worst].metric)
            worst = i;
    }
    if (g_route_table[worst].metric < metric) {
        /* New route is worse than the worst existing one – keep the old one. */
        spinlock_release_plain(&s_routing_lock);
        return 0;   /* silently kept; caller may query */
    }
    g_route_table[worst].dest_ip    = dest;
    g_route_table[worst].subnet_mask = mask;
    g_route_table[worst].gateway_ip  = gw;
    g_route_table[worst].iface_id   = iface;
    g_route_table[worst].metric     = metric;
    spinlock_release_plain(&s_routing_lock);
    return 0;
}

/* ============================================================================
 *  route_lookup - longest-prefix match
 * ============================================================================ */
route_entry_t* route_lookup(uint32_t target_ip)
{
    route_entry_t* best = NULL;
    uint8_t        best_plen = 0u;

    spinlock_acquire_plain(&s_routing_lock);

    for (unsigned i = 0u; i < ROUTE_TABLE_CAP; i++) {
        if (g_route_table[i].subnet_mask == 0)
            continue;

        /* Check: (target_ip & mask) == (dest_ip & mask) */
        if ((target_ip & g_route_table[i].subnet_mask) !=
            (g_route_table[i].dest_ip & g_route_table[i].subnet_mask))
            continue;

        uint8_t plen = route_prefix_length(g_route_table[i].subnet_mask);
        if (plen > best_plen) {
            best_plen = plen;
            best      = &g_route_table[i];
        }
    }

    spinlock_release_plain(&s_routing_lock);
    return best;
}

/* ============================================================================
 *  packet_forward - inspect packet, lookup, hand off to transmitter
 * ============================================================================ */
int packet_forward(const uint8_t* packet_data, uint32_t length, uint32_t dest_ip)
{
    /* Minimal sanity: must have at least an Ethernet header + IPv4 header */
    if (length < (sizeof(((const ethernet_hdr_t*)0)->dst) +
                  sizeof(((const ipv4_hdr_t*)0)->ver_ihl))) {
        return -1;   /* packet too short */
    }

    /* Pull IP header – the Ethernet type byte pair is at offset 12..13. */
    const ipv4_hdr_t* iph = (const ipv4_hdr_t*)(packet_data + 14); /* 14 B Ethernet */

    /* Verify it is an IPv4 packet (Ethertype 0x0800 already stripped by
     * net_receive, but we double-check the version byte). */
    if ((iph->ver_ihl & 0xF0) != 0x40) {
        return -1;   /* not IPv4 */
    }

    /* Look up the destination in the routing table */
    route_entry_t* route = route_lookup(dest_ip);
    if (!route) {
        kprintf("route: no route to %s\r\n", net_ip_str(dest_ip));
        return -1;
    }

    /* TODO: hand off to the interface transmitter (e1000 TX queue, etc.)
     * for now just log the forward decision */
    kprintf("forward: dst=%s -> via %s iface=%u metric=%u\r\n",
            net_ip_str(dest_ip),
            route->gateway_ip ? net_ip_str(route->gateway_ip) : "direct",
            (unsigned)route->iface_id, (unsigned)route->metric);

    return 0;
}

/* ============================================================================
 *  route_format_entry - format a route entry for shell display
 * ============================================================================ */
void route_format_entry(const route_entry_t* entry, char* buf, uint32_t buflen)
{
    unsigned n = 0;

    n += kprintf(buf + n, buflen - n,
                  "dest=%s mask=%s gw=%s iface=%u metric=%u",
                  net_ip_str(entry->dest_ip),
                  net_ip_str(entry->subnet_mask),
                  net_ip_str(entry->gateway_ip),
                  (unsigned)entry->iface_id, (unsigned)entry->metric);
}