// SPDX-License-Identifier: GPL-2.0-or-later
#include <arpa/inet.h>
#include <net/if.h>
#include <stdint.h>
#include <libubox/uloop.h>
#include "fwx.h"
#include "fwx_network.h"
#include "network_internal.h"

#define SAMPLE_INTERVAL_MS 2000

/* Only the network status timer and its ubus handler access this snapshot. */
static struct uloop_timeout status_timer;
static json *samples;
static int64_t sampled_at;

static int64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void put_counter(json *obj, const char *key, int64_t value)
{
    json_object_object_add(obj, key, json_object_new_int64(value));
}

static void sample_line(json *next, char *line, int64_t elapsed)
{
    char *name = line + strspn(line, " \t"), *colon = strrchr(name, ':');
    if (!colon || colon == name || colon - name >= IFNAMSIZ)
        return;
    *colon = '\0';
    unsigned long long rx, tx, rx_packets, tx_packets;
    if (sscanf(colon + 1, "%llu %llu %*s %*s %*s %*s %*s %*s %llu %llu",
               &rx, &rx_packets, &tx, &tx_packets) != 4)
        return;

    unsigned int index = if_nametoindex(name);
    if (!index)
        return;
    json *old = field(samples, name);
    json *entry = json_object_new_object(), *stats = json_object_new_object();
    put_counter(entry, "index", index);
    json_object_object_add(entry, "stats", stats);
    json_object_object_add(next, name, entry);
    put_counter(stats, "rx_bytes", rx);
    put_counter(stats, "tx_bytes", tx);
    put_counter(stats, "rx_packets", rx_packets);
    put_counter(stats, "tx_packets", tx_packets);

    if (!old || json_object_get_int64(field(old, "index")) != index ||
        elapsed <= 0 || elapsed > 3 * SAMPLE_INTERVAL_MS)
        return;
    json *prev = field(old, "stats");
    unsigned long long last_rx = json_object_get_int64(field(prev, "rx_bytes"));
    unsigned long long last_tx = json_object_get_int64(field(prev, "tx_bytes"));
    if (rx < last_rx || tx < last_tx)
        return;
    put_counter(stats, "rx_speed", (rx - last_rx) * 1000 / elapsed);
    put_counter(stats, "tx_speed", (tx - last_tx) * 1000 / elapsed);
}

static void sample_interfaces(struct uloop_timeout *timer)
{
    int64_t now = monotonic_ms();
    json *next = json_object_new_object();
    FILE *fp = fopen("/proc/net/dev", "r");
    if (fp) {
        char line[512];
        while (fgets(line, sizeof(line), fp))
            sample_line(next, line, now - sampled_at);
        fclose(fp);
    }
    json_object_put(samples);
    samples = next;
    sampled_at = now;
    uloop_timeout_set(timer, SAMPLE_INTERVAL_MS);
}

void interface_status_init(void)
{
    status_timer.cb = sample_interfaces;
    sample_interfaces(&status_timer);
}

void interface_status_cleanup(void)
{
    uloop_timeout_cancel(&status_timer);
    json_object_put(samples);
    samples = NULL;
}

static void append_unique(json *list, const char *text)
{
    if (!text || !*text)
        return;
    for (int i = 0; i < count(list); i++)
        if (eq(item(list, i), text))
            return;
    append(list, text);
}

static void append_address(json *list, json *entry)
{
    const char *address = strval(entry, "address");
    if (!*address)
        return;
    char cidr[INET6_ADDRSTRLEN + 8];
    snprintf(cidr, sizeof(cidr), "%s/%d", address, json_object_get_int(field(entry, "mask")));
    append_unique(list, cidr);
}

void append_interface_ipv6(json *list, json *state, const struct ifaddrs *devices)
{
    json *entries = field(state, "ipv6-address");
    for (int i = 0; i < count(entries); i++)
        append_address(list, json_object_array_get_idx(entries, i));
    json *assigned = field(state, "ipv6-prefix-assignment");
    for (int i = 0; i < count(assigned); i++) {
        json *entry = json_object_array_get_idx(assigned, i);
        append_address(list, field(entry, "local-address"));
    }

    /* netifd omits kernel link-local addresses. Other addresses on a shared
     * L3 device may belong to another logical interface (e.g. wan and wan6). */
    const char *name = strval(state, "l3_device");
    if (!*name || !json_object_get_boolean(field(state, "up")))
        return;
    for (const struct ifaddrs *ifa = devices; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || !ifa->ifa_netmask || ifa->ifa_addr->sa_family != AF_INET6 ||
            !eq(ifa->ifa_name, name))
            continue;
        const struct in6_addr *addr = &((const struct sockaddr_in6 *)ifa->ifa_addr)->sin6_addr;
        const struct in6_addr *mask = &((const struct sockaddr_in6 *)ifa->ifa_netmask)->sin6_addr;
        char text[INET6_ADDRSTRLEN], cidr[INET6_ADDRSTRLEN + 4];
        if (!IN6_IS_ADDR_LINKLOCAL(addr) || !inet_ntop(AF_INET6, addr, text, sizeof(text)))
            continue;
        unsigned int bits = 0;
        for (size_t i = 0; i < sizeof(mask->s6_addr); i++)
            bits += __builtin_popcount(mask->s6_addr[i]);
        snprintf(cidr, sizeof(cidr), "%s/%u", text, bits);
        append_unique(list, cidr);
    }
}

static void add_addresses(json *row, json *state, const struct ifaddrs *devices)
{
    json *ipv4 = array_field(row, "ipv4"), *entries = field(state, "ipv4-address");
    for (int i = 0; i < count(entries); i++)
        append_address(ipv4, json_object_array_get_idx(entries, i));
    append_interface_ipv6(array_field(row, "ipv6"), state, devices);
    json *pd = array_field(row, "ipv6_pd"), *prefixes = field(state, "ipv6-prefix");
    for (int i = 0; i < count(prefixes); i++)
        append_address(pd, json_object_array_get_idx(prefixes, i));

    json *routes = field(state, "route"), *gateways = array_field(row, "gateways");
    for (int i = 0; i < count(routes); i++) {
        json *route = json_object_array_get_idx(routes, i);
        const char *target = strval(route, "target");
        if ((eq(target, "0.0.0.0") || eq(target, "::")) && !json_object_get_int(field(route, "mask")))
            append_unique(gateways, strval(route, "nexthop"));
    }
    json *dns = field(state, "dns-server"), *servers = array_field(row, "dns");
    for (int i = 0; i < count(dns); i++)
        append_unique(servers, item(dns, i));
}

static void add_traffic(json *row, section *s, json *state)
{
    json *devices = values(s, "device");
    const char *last = count(devices) ? item(devices, count(devices) - 1) : "";
    bool alias = last[0] == '@' && last[1];
    if (alias)
        put_text(row, "alias_of", last + 1);
    json_object_put(devices);
    bool dynamic = json_object_get_boolean(field(state, "dynamic"));
    json_object_object_add(row, "dynamic", json_object_new_boolean(dynamic));
    if (alias || dynamic || !state)
        return;

    const char *name = strval(state, "l3_device");
    if (!*name) {
        if (eq(opt(s, "proto"), "pppoe"))
            return;
        name = strval(state, "device");
        if (!*name && !legacy_bridge(s))
            name = device_of(s);
    }
    json *sample = field(samples, name);
    if (!sample || monotonic_ms() - sampled_at > 3 * SAMPLE_INTERVAL_MS ||
        json_object_get_int64(field(sample, "index")) != if_nametoindex(name))
        return;
    json_object_object_add(row, "traffic", json_object_get(field(sample, "stats")));
}

static json *status_row(section *s, json *state, const struct ifaddrs *devices)
{
    json *row = json_object_new_object();
    const char *proto = strval(state, "proto");
    put_text(row, "name", s->e.name);
    put_text(row, "proto", *proto ? proto : opt(s, "proto"));
    put_text(row, "state", interface_state_name(state));
    put_text(row, "l3_device", strval(state, "l3_device"));
    if (field(state, "uptime"))
        put_counter(row, "uptime", json_object_get_int64(field(state, "uptime")));
    add_addresses(row, state, devices);
    add_traffic(row, s, state);
    json *errors = field(state, "errors"), *codes = array_field(row, "errors");
    for (int i = 0; i < count(errors); i++)
        append_unique(codes, strval(json_object_array_get_idx(errors, i), "code"));
    return row;
}

static const char *read_status(struct interface_config *cfg, const char *name, json **result)
{
    if (load_network_config(cfg))
        return "load_failed";
    struct uci_package *network = cfg->pkg[NETWORK];
    section *one = name ? uci_lookup_section(cfg->ctx, network, name) : NULL;
    if (name && (!one || !visible(one)))
        return "not_found";

    json *reply = netifd_interfaces(name);
    json *items = field(reply, "interface");
    if (!reply || (!name && !json_object_is_type(items, json_type_array))) {
        json_object_put(reply);
        return "load_failed";
    }
    *result = json_object_new_object();
    json *rows = array_field(*result, "list");
    struct ifaddrs *devices = NULL;
    if (getifaddrs(&devices))
        devices = NULL;
    if (one) {
        json_object_array_add(rows, status_row(one, field(reply, "up") ? reply : NULL, devices));
    } else {
        json *by_name = json_object_new_object();
        for (int i = 0; i < count(items); i++) {
            json *state = json_object_array_get_idx(items, i);
            json_object_object_add(by_name, strval(state, "interface"), json_object_get(state));
        }
        struct uci_element *e;
        uci_foreach_element(&network->sections, e) {
            section *s = uci_to_section(e);
            if (visible(s))
                json_object_array_add(rows, status_row(s, field(by_name, e->name), devices));
        }
        json_object_put(by_name);
    }
    if (devices)
        freeifaddrs(devices);
    json_object_put(reply);
    return NULL;
}

json *fwx_api_get_interface_status(json *req)
{
    struct interface_config cfg = {0};
    json *data = NULL, *name = NULL;
    const char *error = NULL;
    if (req && !json_object_is_type(req, json_type_object) &&
        !(json_object_is_type(req, json_type_array) && !count(req)))
        error = "bad_request";
    else if (req && json_object_is_type(req, json_type_object) &&
             json_object_object_get_ex(req, "name", &name) &&
             (!valid_string(name, 256) || !json_object_get_string_len(name)))
        error = "bad_name";
    else
        error = read_status(&cfg, name ? json_object_get_string(name) : NULL, &data);
    if (cfg.ctx)
        uci_free_context(cfg.ctx);
    json *reply = fwx_gen_api_response_data(error ? API_CODE_ERROR : API_CODE_SUCCESS, data);
    if (error)
        put_text(reply, "message", error);
    return reply;
}
