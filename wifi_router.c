// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include <stdint.h>
#include "wifi_router.h"
#include "kprintf.h"

/* ============================================================================
 *  MOP OS - Wi-Fi Router Channel Initialization Stub
 * ============================================================================
 *
 *  wifi_router_init_channel() - Stub function called during early boot to
 *  declare the selected Wi-Fi channel.  In the minimal viable implementation
 *  it merely logs a boot marker via kprintf(); a production build would
 *  programme the radio hardware, adjust the PIT/AP timing, and populate
 *  the global wifi_channel_state_t.
 * -------------------------------------------------------------------------- */

int wifi_router_init_channel(uint8_t channel_num)
{
    /* Boot marker: confirm channel selection during early initialization. */
    kprintf("WIFI_ROUTER: Channel %u initialized successfully\n", channel_num);

    /* TODO: programme actual radio hardware, validate channel, etc. */

    return 0;
}

/* ============================================================================
 *  End of wifi_router.c
 * ============================================================================ */