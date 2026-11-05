# Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
# Proprietary Software: MOP® Router OS.
# Contact: abdelhabibabatiou6@gmail.com | +212 712 72 60 81
from pathlib import Path


ROOT = Path(__file__).resolve().parent
SOURCE = ROOT / "wbe routre mop"
OUTPUT = ROOT / "web_assets.c"
HEADER = ROOT / "web_assets.h"

FILES = [
    ("index", "index.html", "text/html; charset=utf-8"),
    ("dashboard", "dashboard.html", "text/html; charset=utf-8"),
    ("devices", "devices.html", "text/html; charset=utf-8"),
    ("settings", "settings.html", "text/html; charset=utf-8"),
    ("sms", "sms.html", "text/html; charset=utf-8"),
    ("app", "app.js", "application/javascript; charset=utf-8"),
]


def c_literal(data):
    return ", ".join("0x%02x" % value for value in data)


source_lines = ['#include <stddef.h>', '#include "web_assets.h"', ""]
header_lines = [
    "#ifndef MOP_WEB_ASSETS_H",
    "#define MOP_WEB_ASSETS_H",
    "",
    "#include <stdint.h>",
    "#include <stddef.h>",
    "",
    "typedef struct {",
    "    const uint8_t* data;",
    "    size_t length;",
    "    const char* content_type;",
    "} web_asset_t;",
    "",
]

for symbol, filename, content_type in FILES:
    data = (SOURCE / filename).read_bytes()
    source_lines.append("static const uint8_t web_%s_data[] = {" % symbol)
    for offset in range(0, len(data), 12):
        source_lines.append("    " + c_literal(data[offset:offset + 12]) + ",")
    source_lines.append("};")
    source_lines.append("")
    header_lines.append("extern const web_asset_t web_asset_%s;" % symbol)

header_lines += [
    "",
    "const web_asset_t* web_asset_find(const char* path);",
    "",
    "#endif",
    "",
]

source_lines += [
    "const web_asset_t web_asset_index = { web_index_data, sizeof(web_index_data), \"text/html; charset=utf-8\" };",
    "const web_asset_t web_asset_dashboard = { web_dashboard_data, sizeof(web_dashboard_data), \"text/html; charset=utf-8\" };",
    "const web_asset_t web_asset_devices = { web_devices_data, sizeof(web_devices_data), \"text/html; charset=utf-8\" };",
    "const web_asset_t web_asset_settings = { web_settings_data, sizeof(web_settings_data), \"text/html; charset=utf-8\" };",
    "const web_asset_t web_asset_sms = { web_sms_data, sizeof(web_sms_data), \"text/html; charset=utf-8\" };",
    "const web_asset_t web_asset_app = { web_app_data, sizeof(web_app_data), \"application/javascript; charset=utf-8\" };",
    "",
    "const web_asset_t* web_asset_find(const char* path)",
    "{",
    "    if (!path) return &web_asset_index;",
    "    if (path[0] == '/' && path[1] == '\\0') return &web_asset_index;",
    "    if (path[0] == '/' && path[1] == 'i' && path[2] == 'n' && path[3] == 'd' && path[4] == 'e' && path[5] == 'x' && path[6] == '.' && path[7] == 'h' && path[8] == 't' && path[9] == 'm' && path[10] == 'l' && path[11] == '\\0') return &web_asset_index;",
    "    static const char* names[] = { \"/dashboard.html\", \"/devices.html\", \"/settings.html\", \"/sms.html\", \"/app.js\" };",
    "    const web_asset_t* assets[] = { &web_asset_dashboard, &web_asset_devices, &web_asset_settings, &web_asset_sms, &web_asset_app };",
    "    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {",
    "        unsigned j = 0;",
    "        while (path[j] && names[i][j] && path[j] == names[i][j]) ++j;",
    "        if (path[j] == '\\0' && names[i][j] == '\\0') return assets[i];",
    "    }",
    "    return NULL;",
    "}",
]

HEADER.write_text("\n".join(header_lines), encoding="ascii")
OUTPUT.write_text("\n".join(source_lines), encoding="ascii")
print("Generated %d embedded Web UI files" % len(FILES))
