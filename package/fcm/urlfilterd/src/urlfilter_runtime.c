// SPDX-License-Identifier: GPL-2.0-or-later
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <uci.h>
#include "urlfilter.h"

char urlfilter_error[URLFILTER_ERROR_LEN];
int urlfilter_applied;
static unsigned char *last_config;
static size_t last_length;
static int last_generation = -1;

int urlfilter_rule_active(struct json_object *rule)
{
    struct json_object *times = urlfilter_get(rule, "time_rules");
    struct tm now;
    time_t timestamp = time(NULL);
    int minute;
    unsigned int i, j;
    if (!urlfilter_int(rule, "enabled", 1) || !localtime_r(&timestamp, &now)) return 0;
    minute = now.tm_hour * 60 + now.tm_min;
    for (i = 0; i < json_object_array_length(times); i++) {
        struct json_object *item = json_object_array_get_idx(times, i), *days = urlfilter_get(item, "weekdays");
        int start = urlfilter_time(json_object_get_string(urlfilter_get(item, "start_time")));
        int end = urlfilter_time(json_object_get_string(urlfilter_get(item, "end_time")));
        unsigned int mask = 0;
        for (j = 0; j < json_object_array_length(days); j++) mask |= 1U << json_object_get_int(json_object_array_get_idx(days, j));
        if ((start == end || (start == 0 && end == 1439)) && (mask & (1U << now.tm_wday))) return 1;
        if (start < end && (mask & (1U << now.tm_wday)) && minute >= start && minute < end) return 1;
        if (start > end && (((mask & (1U << now.tm_wday)) && minute >= start) ||
                           ((mask & (1U << ((now.tm_wday + 6) % 7))) && minute < end))) return 1;
    }
    return 0;
}

static void pack_mac(unsigned char *output, const char *mac)
{
    unsigned int i, values[6] = {0};
    sscanf(mac, "%2x:%2x:%2x:%2x:%2x:%2x", &values[0], &values[1], &values[2], &values[3], &values[4], &values[5]);
    for (i = 0; i < 6; i++) output[i] = values[i];
}

static void add_interface(struct urlfilter_header *header, const char *name)
{
    unsigned int i;

    if (!name || !name[0] || strlen(name) >= sizeof(header->lan_ifnames[0]) ||
        !strcmp(name, ".") || !strcmp(name, "..") || !strcmp(name, "lo") ||
        strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:-") != strlen(name))
        return;
    for (i = 0; i < header->lan_count; i++)
        if (!strcmp(name, header->lan_ifnames[i]))
            return;
    if (header->lan_count < URLFILTER_MAX_LANS)
        strcpy(header->lan_ifnames[header->lan_count++], name);
}

static void load_interfaces(struct urlfilter_header *header)
{
    struct uci_context *ctx = uci_alloc_context();
    struct uci_package *pkg = NULL;
    struct uci_section *global;
    struct uci_option *list;
    struct uci_element *entry;

    if (ctx && uci_load(ctx, "fwx", &pkg) == UCI_OK &&
        (global = uci_lookup_section(ctx, pkg, "global"))) {
        list = uci_lookup_option(ctx, global, "lan_ifname_list");
        if (list && list->type == UCI_TYPE_LIST) {
            uci_foreach_element(&list->v.list, entry)
                add_interface(header, entry->name);
        }
        if (!header->lan_count)
            add_interface(header, uci_lookup_option_string(ctx, global, "lan_ifname"));
    }
    if (ctx) uci_free_context(ctx);
    if (!header->lan_count)
        add_interface(header, "br-lan");
}

void urlfilter_export_interfaces(struct json_object *result)
{
    struct urlfilter_header header = {0};
    struct json_object *array = json_object_new_array();
    unsigned int i;

    load_interfaces(&header);
    for (i = 0; i < header.lan_count; i++)
        json_object_array_add(array, json_object_new_string(header.lan_ifnames[i]));
    urlfilter_set_string(result, "lan_ifname", header.lan_ifnames[0]);
    json_object_object_add(result, "lan_ifname_list", array);
}

static unsigned char *build_config(size_t *length, int disabled)
{
    struct json_object *rules = urlfilter_get(urlfilter_config, "rules");
    unsigned char *buffer, active[URLFILTER_MAX_RULES] = {0};
    struct urlfilter_header *header;
    unsigned int i, j;
    size_t offset = sizeof(struct urlfilter_header), capacity = offset;
    int enabled = !disabled && urlfilter_int(urlfilter_config, "enabled", 0);
    for (i = 0; enabled && i < json_object_array_length(rules); i++) {
        struct json_object *rule = json_object_array_get_idx(rules, i);
        size_t macs;
        if (!urlfilter_rule_active(rule)) continue;
        active[i] = 1;
        macs = urlfilter_int(rule, "mode", 1) == 1 ? 0 : json_object_array_length(urlfilter_get(rule, "mac_list"));
        if (!macs && urlfilter_int(rule, "mode", 1) == 2) macs = 1;
        capacity += sizeof(struct urlfilter_rule_header) + macs * 6 +
            json_object_array_length(urlfilter_get(rule, "urls")) * (URLFILTER_URL_LEN + 1);
    }
    if (capacity > URLFILTER_MAX_CONFIG) return NULL;
    buffer = calloc(1, capacity);
    if (!buffer) return NULL;
    header = (struct urlfilter_header *)buffer;
    header->magic = URLFILTER_MAGIC;
    header->version = URLFILTER_VERSION;
    header->enabled = enabled;
    load_interfaces(header);
    for (i = 0; header->enabled && i < json_object_array_length(rules); i++) {
        struct json_object *rule = json_object_array_get_idx(rules, i);
        struct json_object *macs = urlfilter_get(rule, "mac_list"), *urls = urlfilter_get(rule, "urls");
        struct urlfilter_rule_header entry = {0};
        size_t needed;
        if (!active[i]) continue;
        entry.id = urlfilter_int(rule, "id", 0);
        entry.mode = urlfilter_int(rule, "mode", 1);
        entry.mac_count = entry.mode == 1 ? 0 : json_object_array_length(macs);
        if (entry.mode == 2 && !entry.mac_count) entry.mac_count = 1;
        entry.url_count = json_object_array_length(urls);
        needed = sizeof(entry) + entry.mac_count * 6 + entry.url_count * (URLFILTER_URL_LEN + 1);
        if (needed > capacity - offset) { free(buffer); return NULL; }
        memcpy(buffer + offset, &entry, sizeof(entry));
        offset += sizeof(entry);
        for (j = 0; j < entry.mac_count; j++) {
            const char *mac = json_object_array_length(macs) ? json_object_get_string(json_object_array_get_idx(macs, j)) :
                json_object_get_string(urlfilter_get(rule, "user_mac"));
            pack_mac(buffer + offset, mac);
            offset += 6;
        }
        for (j = 0; j < entry.url_count; j++) {
            const char *domain = json_object_get_string(json_object_array_get_idx(urls, j));
            memcpy(buffer + offset, domain, strlen(domain));
            offset += URLFILTER_URL_LEN + 1;
        }
        header->rule_count++;
    }
    if (!header->rule_count) header->enabled = 0;
    header->length = offset;
    *length = offset;
    return buffer;
}

static int kernel_generation(void)
{
    FILE *file = fopen("/proc/net/fwx_urlfilter", "r");
    char key[64], value[256];
    int result = -1;
    if (!file) return -1;
    while (fscanf(file, "%63s %255s", key, value) == 2)
        if (!strcmp(key, "generation")) result = atoi(value);
    fclose(file);
    return result;
}

int urlfilter_apply(int force)
{
    unsigned char *buffer;
    size_t length;
    ssize_t written;
    int fd, current = kernel_generation();
    if (!urlfilter_config) return -1;
    buffer = build_config(&length, 0);
    if (!buffer) {
        snprintf(urlfilter_error, sizeof(urlfilter_error), "cannot allocate or encode kernel configuration");
        urlfilter_applied = 0;
        return -1;
    }
    if (!force && current > 0 && current == last_generation && length == last_length &&
        last_config && !memcmp(buffer, last_config, length)) {
        free(buffer); urlfilter_applied = 1; urlfilter_error[0] = 0; return 0;
    }
    fd = open("/dev/fwx_urlfilter", O_WRONLY | O_CLOEXEC);
    if (fd < 0) written = -1;
    else {
        do { written = write(fd, buffer, length); } while (written < 0 && errno == EINTR);
        close(fd);
    }
    if (written != (ssize_t)length) {
        snprintf(urlfilter_error, sizeof(urlfilter_error), "kernel configuration not applied: %s", strerror(errno));
        free(buffer);
        urlfilter_applied = 0;
        return -1;
    }
    free(last_config);
    last_config = buffer;
    last_length = length;
    last_generation = kernel_generation();
    urlfilter_applied = 1;
    urlfilter_error[0] = 0;
    return 0;
}

void urlfilter_disable(void)
{
    unsigned char *buffer;
    size_t length;
    int fd;
    buffer = build_config(&length, 1);
    if (buffer) {
        fd = open("/dev/fwx_urlfilter", O_WRONLY | O_CLOEXEC);
        if (fd >= 0) { ssize_t result = write(fd, buffer, length); (void)result; close(fd); }
        free(buffer);
    }
    free(last_config);
    last_config = NULL;
}

static int acceleration_enabled(void)
{
    struct uci_context *ctx = uci_alloc_context();
    struct uci_package *package = NULL;
    struct uci_element *element;
    FILE *file;
    int sfe = 0, enabled = 0;
    file = fopen("/sys/sfe_cm/enabled", "r");
    if (file) { if (fscanf(file, "%d", &sfe) == 1 && sfe) enabled = 1; fclose(file); }
    if (ctx && uci_load(ctx, "firewall", &package) == UCI_OK) {
        uci_foreach_element(&package->sections, element) {
            struct uci_section *section = uci_to_section(element);
            const char *software, *hardware;
            if (strcmp(section->type, "defaults")) continue;
            software = uci_lookup_option_string(ctx, section, "flow_offloading");
            hardware = uci_lookup_option_string(ctx, section, "flow_offloading_hw");
            if ((software && atoi(software)) || (hardware && atoi(hardware))) enabled = 1;
        }
    }
    if (ctx) uci_free_context(ctx);
    return enabled;
}

struct json_object *urlfilter_status(void)
{
    struct json_object *status = json_object_new_object(), *kernel = json_object_new_object();
    FILE *file = fopen("/proc/net/fwx_urlfilter", "r");
    char key[64], value[256];
    if (file) {
        while (fscanf(file, "%63s %255s", key, value) == 2) {
            if (!strcmp(key, "lan_ifname")) urlfilter_set_string(kernel, key, value);
            else if (!strcmp(key, "lan_ifname_list")) {
                struct json_object *list = json_object_new_array();
                char *next = value, *name;
                while ((name = strsep(&next, ",")) != NULL)
                    json_object_array_add(list, json_object_new_string(name));
                json_object_object_add(kernel, key, list);
            } else json_object_object_add(kernel, key, json_object_new_int64(strtoll(value, NULL, 10)));
        }
        fclose(file);
    }
    urlfilter_export_interfaces(status);
    urlfilter_set_int(status, "kernel_loaded", access("/sys/module/fwx_urlfilter", F_OK) == 0);
    urlfilter_set_int(status, "applied", urlfilter_applied);
    urlfilter_set_int(status, "enabled", urlfilter_int(urlfilter_config, "enabled", 0));
    urlfilter_set_int(status, "acceleration_warning", acceleration_enabled());
    urlfilter_set_string(status, "message", urlfilter_error);
    json_object_object_add(status, "kernel", kernel);
    return status;
}
