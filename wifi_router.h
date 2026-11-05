// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#ifndef MOP_WIFI_ROUTER_H
#define MOP_WIFI_ROUTER_H

#include <stdint.h>

/* ============================================================================
 *  MOP OS - Wi-Fi Router Channel State
 * ============================================================================
 *
 *  Struct tracking the current operating channel and associated statistics
 *  for the embedded wireless station interface.
 * -------------------------------------------------------------------------- */

typedef struct wifi_channel_state_t {
    uint32_t  frequency;     /* Channel frequency in MHz (e.g. 2412, 5180)         */
    uint8_t   channel_num;   /* Channel number (1-14 for 2.4 GHz, 36-165 for 5 GHz) */
    int8_t    noise_floor;   /* Noise floor RSSI in dBm                               */
    uint16_t  client_count;  /* Number of active associated clients                   */
} wifi_channel_state_t;

/* ----------------------------------------------------------------------------
 *  Default channel state initializer.
 *  Sets all fields to safe default/unset values.
 * -------------------------------------------------------------------------- */
#define WIFI_CHANNEL_STATE_INIT {                                     \
    .frequency   = 0,                                                 \
    .channel_num = 0,                                                 \
    .noise_floor = 0,                                                 \
    .client_count = 0                                                 \
}

int wifi_router_init_channel(uint8_t channel_num);

#endif /* MOP_WIFI_ROUTER_H */