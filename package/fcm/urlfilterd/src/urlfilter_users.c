// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <uci.h>
#include "urlfilter.h"

static void add_user(struct json_object *users, const char *mac, const char *ip, const char *hostname, int online)
{
    struct json_object *user;
    unsigned int i;
    char normalized[18];
    if (urlfilter_mac(mac, normalized)) return;
    for (i = 0; i < json_object_array_length(users); i++) {
        user = json_object_array_get_idx(users, i);
        if (!strcmp(normalized, json_object_get_string(urlfilter_get(user, "mac")))) return;
    }
    if (json_object_array_length(users) >= 1024) return;
    user = json_object_new_object();
    urlfilter_set_string(user, "mac", normalized);
    urlfilter_set_string(user, "ip", ip && strcmp(ip, "*") ? ip : "");
    urlfilter_set_string(user, "hostname", hostname && strcmp(hostname, "*") ? hostname : "");
    urlfilter_set_string(user, "nickname", "");
    urlfilter_set_int(user, "online", online);
    json_object_array_add(users, user);
}

static void add_nicknames(struct json_object *users)
{
    struct uci_context *ctx = uci_alloc_context();
    struct uci_package *package = NULL;
    struct uci_element *element;
    if (!ctx || uci_load(ctx, "user_info", &package) != UCI_OK) goto done;
    uci_foreach_element(&package->sections, element) {
        struct uci_section *section = uci_to_section(element);
        const char *mac = uci_lookup_option_string(ctx, section, "mac");
        const char *name = uci_lookup_option_string(ctx, section, "nickname");
        unsigned int i;
        if (!mac || !name) continue;
        for (i = 0; i < json_object_array_length(users); i++) {
            struct json_object *user = json_object_array_get_idx(users, i);
            if (!strcasecmp(mac, json_object_get_string(urlfilter_get(user, "mac"))))
                urlfilter_set_string(user, "nickname", name);
        }
    }
done:
    if (ctx) uci_free_context(ctx);
}

struct json_object *urlfilter_users(void)
{
    struct json_object *result = json_object_new_object(), *users = json_object_new_array();
    FILE *file = fopen("/tmp/dev_list", "r");
    char line[512], mac[32], ip[64], hostname[128];
    const char *source = file ? "fwxd_export" : "dhcp_leases";
    if (file) {
        while (fgets(line, sizeof(line), file)) {
            unsigned int id, online;
            unsigned long long started, ended;
            if (sscanf(line, "%u %31s %63s %127s %u %llu %llu", &id, mac, ip, hostname, &online, &started, &ended) == 7)
                add_user(users, mac, ip, hostname, online != 0);
        }
        fclose(file);
    }
    file = fopen("/tmp/dhcp.leases", "r");
    if (file) {
        while (fgets(line, sizeof(line), file)) {
            unsigned long long expiry;
            if (sscanf(line, "%llu %31s %63s %127s", &expiry, mac, ip, hostname) == 4 &&
                (!expiry || expiry >= (unsigned long long)time(NULL))) add_user(users, mac, ip, hostname, 1);
        }
        fclose(file);
    }
    add_nicknames(users);
    json_object_object_add(result, "list", users);
    urlfilter_set_string(result, "source", source);
    return result;
}
