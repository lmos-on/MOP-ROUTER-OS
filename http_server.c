// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include <stdint.h>
#include <stddef.h>
#include "e1000.h"
#include "http_server.h"
#include "tcp.h"
#include "pit.h"
#include "kprintf.h"
#include "web_assets.h"

static uint8_t s_header[512];

static uint16_t c_strlen(const char* s)
{
    uint16_t n = 0;
    while (*s++ && n != 0xffffu) n++;
    return n;
}

static void wait_for_ack(void)
{
    uint64_t start = timer_ticks;
    while (tcp_bytes_unacked() && timer_ticks - start < 300u) {
        e1000_poll_rx();
        tcp_poll();
        sleep_ms(10);
    }
}

static int send_all(const uint8_t* data, uint16_t length)
{
    while (length) {
        uint16_t chunk = length > TCP_MAX_SEG ? TCP_MAX_SEG : length;
        if (tcp_send(data, chunk) != 0) return -1;
        data += chunk;
        length -= chunk;
        wait_for_ack();
        if (tcp_bytes_unacked()) return -1;
    }
    return 0;
}

static void send_response(const web_asset_t* asset)
{
    char* p = (char*)s_header;
    uint16_t pos = 0;
    const char* status = asset ? "HTTP/1.1 200 OK\r\n"
                               : "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n";

    while (status[pos]) { s_header[pos] = (uint8_t)status[pos]; pos++; }
    if (!asset) {
        s_header[pos++] = '\r'; s_header[pos++] = '\n';
        (void)p;
        send_all(s_header, pos);
        return;
    }

    {
        char number[16];
        unsigned n = (unsigned)asset->length;
        int i = 0;
        const char* prefix = "Content-Type: ";
        while (prefix[i]) s_header[pos++] = (uint8_t)prefix[i++];
        i = 0;
        while (asset->content_type[i]) s_header[pos++] = (uint8_t)asset->content_type[i++];
        s_header[pos++] = '\r'; s_header[pos++] = '\n';

        number[15] = '\0';
        i = 14;
        do { number[i--] = (char)('0' + n % 10u); n /= 10u; } while (n);
        {
            const char* cl = "Content-Length: ";
            while (*cl) s_header[pos++] = (uint8_t)*cl++;
            i++;
            while (number[i]) s_header[pos++] = (uint8_t)number[i++];
        }
        s_header[pos++] = '\r'; s_header[pos++] = '\n';
        s_header[pos++] = 'C'; s_header[pos++] = 'o'; s_header[pos++] = 'n';
        s_header[pos++] = 'n'; s_header[pos++] = 'e'; s_header[pos++] = 'c';
        s_header[pos++] = 't'; s_header[pos++] = 'i'; s_header[pos++] = 'o';
        s_header[pos++] = 'n'; s_header[pos++] = ':';
        s_header[pos++] = ' '; s_header[pos++] = 'c'; s_header[pos++] = 'l';
        s_header[pos++] = 'o'; s_header[pos++] = 's'; s_header[pos++] = 'e';
        s_header[pos++] = '\r'; s_header[pos++] = '\n';
        s_header[pos++] = '\r'; s_header[pos++] = '\n';
        (void)p; (void)c_strlen;
        send_all(s_header, pos);
    }
    send_all(asset->data, (uint16_t)asset->length);
}

static void handle_request(const uint8_t* request, uint16_t length)
{
    char path[128];
    uint16_t i, j;
    if (length < 14 || request[0] != 'G' || request[1] != 'E' ||
        request[2] != 'T' || request[3] != ' ') return;

    i = 4;
    j = 0;
    while (i < length && request[i] != ' ' && j + 1u < sizeof(path)) {
        if (request[i] == '?' ) break;
        path[j++] = (char)request[i++];
    }
    path[j] = '\0';
    kprintf("HTTP: GET %s\r\n", path);
    send_response(web_asset_find(path));
}

void http_server_poll(void)
{
    if (tcp_state() != TCP_ESTABLISHED && tcp_state() != TCP_SYN_RECEIVED) return;
    e1000_poll_rx();
    tcp_poll();
    if (tcp_state() == TCP_ESTABLISHED && tcp_rx_len()) {
        handle_request(tcp_rx_data(), tcp_rx_len());
        tcp_close();
    }
}
