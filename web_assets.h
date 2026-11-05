// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#ifndef MOP_WEB_ASSETS_H
#define MOP_WEB_ASSETS_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    const uint8_t* data;
    size_t length;
    const char* content_type;
} web_asset_t;

extern const web_asset_t web_asset_index;
extern const web_asset_t web_asset_dashboard;
extern const web_asset_t web_asset_devices;
extern const web_asset_t web_asset_settings;
extern const web_asset_t web_asset_sms;
extern const web_asset_t web_asset_app;

const web_asset_t* web_asset_find(const char* path);

#endif
