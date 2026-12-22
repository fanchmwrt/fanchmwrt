// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef URLFILTER_PROTO_H
#define URLFILTER_PROTO_H
#include <linux/types.h>

#define URLFILTER_MAGIC 0x55464c54
#define URLFILTER_VERSION 2
#define URLFILTER_MAX_LANS 16
#define URLFILTER_MAX_RULES 32
#define URLFILTER_MAX_URLS 512
#define URLFILTER_MAX_MACS 64
#define URLFILTER_URL_LEN 64
#define URLFILTER_MAX_CONFIG (2 * 1024 * 1024)

struct urlfilter_header {
    __u32 magic;
    __u32 version;
    __u32 length;
    __u32 enabled;
    __u32 rule_count;
    __u32 generation;
    __u32 lan_count;
    char lan_ifnames[URLFILTER_MAX_LANS][16];
};

struct urlfilter_rule_header {
    __u32 id;
    __u32 mode;
    __u32 mac_count;
    __u32 url_count;
};
#endif
