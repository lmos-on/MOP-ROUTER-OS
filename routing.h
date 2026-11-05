// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#ifndef MOP_ROUTING_H
#define MOP_ROUTING_H

#include <stdint.h>
#include "spinlock.h"

/* ============================================================================
 *  MOP OS - IPv4 Routing Table
 * ============================================================================
 *
 *  Wire-level convention: all multi-byte IP addresses are big-endian (network
 *  byte order).  The kernel stores them in host little-endian format and uses
 *  ntohl()/htonl() when parsing dotted-quad strings or feeding the wire.
 * -------------------------------------------------------------------------- */

/* Single routing-table entry.  Longest-prefix match selects the best next-hop. */
typedef struct route_entry_s {
    uint32_t dest_ip;       /* Destination IP (host-byte order; masked to compare)     */
    uint32_t subnet_mask;   /* Subnet mask (host-byte order)                           */
    uint32_t gateway_ip;    /* Gateway IP (host-byte order; 0 = direct deliver)       */
    uint8_t  iface_id;      /* Interface identifier (index into interface array)       */
    uint16_t metric;        /* Route cost / metric (lower = preferred)                 */
} route_entry_t;

/* Fixed-capacity routing table (compile-time bound). */
#define ROUTE_TABLE_CAP  16u

/* Global routing table locked by s_routing_lock (plain spinlock, IRQ-safe). */
extern route_entry_t  g_route_table[ROUTE_TABLE_CAP];
extern spinlock_t     s_routing_lock;

/* ----------------------------------------------------------------------------
 *  Routine: route_init
 *  Purpose:  Initialise the routing table with default kernel routes
 *            (loopback + gateway).  Must be called early (kernel_main).
 * -------------------------------------------------------------------------- */
void route_init(void);

/* ----------------------------------------------------------------------------
 *  Routine: route_add_entry
 *  Purpose:  Add or update a routing-table entry.
 *  Locks:    Acquires s_routing_lock (plain, IRQ-safe; no sleep).
 *  Returns:  0 on success, -1 if the table is full.
 * -------------------------------------------------------------------------- */
int route_add_entry(uint32_t dest, uint32_t mask, uint32_t gw, uint8_t iface,
                    uint16_t metric);

/* ----------------------------------------------------------------------------
 *  Routine: route_lookup
 *  Purpose:  Perform longest-prefix match for @target_ip.
 *  Locks:    Acquires s_routing_lock (plain, IRQ-safe; no sleep).
 *  Returns:  Pointer to the best route_entry_t, or NULL if no match.
 * -------------------------------------------------------------------------- */
route_entry_t* route_lookup(uint32_t target_ip);

/* ----------------------------------------------------------------------------
 *  Routine: packet_forward
 *  Purpose:  Inspect an incoming packet, look up its destination, and hand
 *            it off to the appropriate interface transmitter.
 *  Locks:    Must be called while s_routing_lock is held (or IRQs disabled).
 *  Returns:  0 if the packet was forwarded, -1 if no route found.
 * -------------------------------------------------------------------------- */
int packet_forward(const uint8_t* packet_data, uint32_t length, uint32_t dest_ip);

/* ----------------------------------------------------------------------------
 *  Routine: route_format_entry
 *  Purpose:  Human-readable formatting for shell output.
 * -------------------------------------------------------------------------- */
void route_format_entry(const route_entry_t* entry, char* buf, uint32_t buflen);

#endif /* MOP_ROUTING_H */