// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include "kernel_events.h"
#include "event_queue.h"
#include "kprintf.h"

volatile uint8_t g_gui_mode = 0;

static event_queue_t g_event_queue;

void kernel_events_init(void)
{
    g_gui_mode = 0;
    kprintf("EV: universal input queue initialized (gui_mode=0=text)\r\n");
}

void kernel_events_set_gui_mode(uint8_t mode)
{
    g_gui_mode = mode ? 1u : 0u;
    kprintf("EV: gui_mode = %u (%s)\r\n", g_gui_mode,
            g_gui_mode ? "GUI (Ring-3 event queue)" : "text (Ring-0 shell FIFO)");
}

uint8_t kernel_events_gui_mode(void)
{
    return g_gui_mode;
}

void kernel_events_key_event(uint8_t scancode, uint8_t modifiers, int is_press)
{
    event_t ev;
    ev.type = is_press ? EV_KEY_PRESS : EV_KEY_RELEASE;
    ev.timestamp = 0;
    ev.data.key.scancode = scancode;
    ev.data.key.modifiers = modifiers;
    ev.data.key.pad = 0;

    if (g_gui_mode)
        event_queue_push(&g_event_queue, &ev);
}

void kernel_events_mouse_event(uint8_t type, int16_t dx, int16_t dy,
                               uint8_t buttons)
{
    event_t ev;
    ev.type = type;
    ev.timestamp = 0;
    ev.data.mouse.dx = dx;
    ev.data.mouse.dy = dy;
    ev.data.mouse.buttons = buttons;
    ev.data.mouse.pad = 0;

    event_queue_push(&g_event_queue, &ev);
}

int kernel_events_pop_event(event_t* ev)
{
    if (!ev)
        return -1;
    return event_queue_pop(&g_event_queue, ev);
}
