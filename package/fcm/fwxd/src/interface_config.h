// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef INTERFACE_CONFIG_H
#define INTERFACE_CONFIG_H

#include <stdbool.h>
#include <sys/stat.h>
#include <uci.h>

enum config_index { FIREWALL, DHCP, WIRELESS, LUCI, NETWORK, CONFIG_COUNT };

struct interface_config {
    struct uci_context *ctx;
    struct uci_package *pkg[CONFIG_COUNT];
    struct stat original[CONFIG_COUNT];
    bool changed[CONFIG_COUNT];
};

int load_network_config(struct interface_config *cfg);
int load_interface_config(struct interface_config *cfg, bool deleting);
const char *apply_interface_config(struct interface_config *cfg);
const char *apply_dhcp_config(struct interface_config *cfg);
const char *apply_wireless_config(struct interface_config *cfg);

#endif
