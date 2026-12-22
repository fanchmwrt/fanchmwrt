// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdint.h>
#include <string.h>

#include "fwx_oui.h"
#include "fwx_oui_data.h"

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

const char *lookup_oui_brand(const char *mac)
{
    uint32_t prefix = 0;
    size_t low = 0, high = sizeof(oui_entries) / sizeof(oui_entries[0]);
    int i;

    if (!mac || strlen(mac) != 17 || !strcmp(mac, "00:00:00:00:00:00"))
        return NULL;

    for (i = 0; i < 6; i++) {
        int hi = hex_value(mac[3 * i]);
        int lo = hex_value(mac[3 * i + 1]);

        if (hi < 0 || lo < 0 || (i < 5 && mac[3 * i + 2] != ':'))
            return NULL;
        /* A group or locally administered address has no reliable vendor OUI. */
        if (i == 0 && (lo & 3))
            return NULL;
        if (i < 3)
            prefix = (prefix << 8) | (hi << 4) | lo;
    }

    while (low < high) {
        size_t mid = low + (high - low) / 2;
        uint32_t entry = oui_entries[mid];
        uint32_t key = entry >> 8;

        if (key < prefix)
            low = mid + 1;
        else if (key > prefix)
            high = mid;
        else
            return oui_brands[entry & 0xffu];
    }
    return NULL;
}
