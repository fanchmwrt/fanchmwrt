// SPDX-License-Identifier: GPL-2.0-or-later
#include <arpa/inet.h>
#include <stdint.h>
#include <strings.h>
#include <unistd.h>
#include <libubox/blobmsg_json.h>
#include <libubus.h>
#include "fwx.h"
#include "fwx_dhcp.h"
#include "network_internal.h"

struct dhcp_config {
    struct interface_config cfg;
    json *networks;
    bool dnsmasq_ipv6;
};

struct subnet {
    uint32_t ip, network, broadcast;
};

static json *reply(const char *error, json *data)
{
    json *result = fwx_gen_api_response_data(error ? API_CODE_ERROR : API_CODE_SUCCESS, data);
    if (error)
        put_text(result, "message", error);
    return result;
}

static bool flag(section *s, const char *key)
{
    const char *v = opt(s, key);
    return eq(v, "1") || eq(v, "true") || eq(v, "yes") || eq(v, "on");
}

static const char *backend_error(struct dhcp_config *d)
{
    struct uci_element *e;
    bool dnsmasq = false, main = false;
    uci_foreach_element(&d->cfg.pkg[DHCP]->sections, e) {
        section *s = uci_to_section(e);
        if (eq(s->type, "dnsmasq") && !flag(s, "disabled"))
            dnsmasq = true;
        if (eq(s->type, "odhcpd") && flag(s, "maindhcp"))
            main = true;
    }
    if (!access("/usr/sbin/dhcpd", X_OK) && !access("/etc/init.d/dhcpd", X_OK) &&
        !system("/etc/init.d/dhcpd enabled >/dev/null 2>&1"))
        return "other_backend";
    bool odhcpd = !access("/usr/sbin/odhcpd", X_OK) && !access("/etc/init.d/odhcpd", X_OK) &&
                  !system("/etc/init.d/odhcpd enabled >/dev/null 2>&1");
    if (main && odhcpd)
        return "other_backend";
    d->dnsmasq_ipv6 = !odhcpd;
    if (!dnsmasq || access("/usr/sbin/dnsmasq", X_OK) || access("/etc/init.d/dnsmasq", X_OK))
        return "no_dnsmasq";
    return NULL;
}

static bool ipv4(const char *text, uint32_t *ip)
{
    struct in_addr addr;
    if (inet_pton(AF_INET, text, &addr) != 1)
        return false;
    *ip = ntohl(addr.s_addr);
    return true;
}

static void put_ip(json *row, const char *key, uint32_t ip)
{
    struct in_addr addr = { .s_addr = htonl(ip) };
    char buf[INET_ADDRSTRLEN];
    put_text(row, key, inet_ntop(AF_INET, &addr, buf, sizeof(buf)));
}

static bool unicast(uint32_t ip)
{
    return (ip >> 24) && (ip >> 24) != 127 && (ip >> 24) < 224;
}

static bool usable(const struct subnet *net, uint32_t addr)
{
    return addr > net->network && addr < net->broadcast && unicast(addr);
}

static bool eligible(json *iface, struct subnet *net)
{
    const char *name = strval(iface, "name");
    uint32_t mask;
    if (!*name || eq(name, "wan") || eq(name, "loopback") || eq(strval(iface, "device"), "lo") ||
        !ipv4(strval(iface, "ipaddr"), &net->ip) || !ipv4(strval(iface, "netmask"), &mask) ||
        !mask || (~mask & (~mask + 1)))
        return false;
    json *zones = field(iface, "zones");
    for (int i = 0; i < count(zones); i++)
        if (eq(item(zones, i), "wan"))
            return false;
    net->network = net->ip & mask;
    net->broadcast = net->network | ~mask;
    return usable(net, net->ip);
}

static bool contains_local_ip(json *networks, uint32_t start, uint32_t end)
{
    for (int i = 0; i < count(networks); i++) {
        json *addresses = field(json_object_array_get_idx(networks, i), "addresses");
        for (int j = 0; j < count(addresses); j++) {
            const char *addr = item(addresses, j);
            size_t len = strcspn(addr, "/");
            char ip[INET_ADDRSTRLEN];
            uint32_t value;
            if (len >= sizeof(ip))
                continue;
            memcpy(ip, addr, len);
            ip[len] = 0;
            if (ipv4(ip, &value) && value >= start && value <= end)
                return true;
        }
    }
    return false;
}

static section *lookup_service(struct dhcp_config *d, const char *name, bool *duplicate)
{
    section *found = NULL;
    struct uci_element *e;
    *duplicate = false;
    uci_foreach_element(&d->cfg.pkg[DHCP]->sections, e) {
        section *s = uci_to_section(e);
        if (!eq(s->type, "dhcp") || !eq(opt(s, "interface"), name))
            continue;
        if (found)
            *duplicate = true;
        found = s;
    }
    return found;
}

static bool enabled(section *s)
{
    return !flag(s, "ignore") && !eq(opt(s, "dhcpv4"), "disabled");
}

static bool has_service(section *s)
{
    return s && (enabled(s) || *opt(s, "start") || *opt(s, "limit"));
}

static bool valid_lease(const char *v)
{
    if (eq(v, "infinite"))
        return true;
    size_t n = strspn(v, "0123456789");
    int unit = tolower((unsigned char)v[n]);
    if (!n || n > 10 || (unit && (v[n + 1] || !strchr("smhdw", unit))))
        return false;
    unsigned long long seconds = strtoull(v, NULL, 10);
    switch (unit) {
    case 'w': seconds *= 7 * 86400; break;
    case 'd': seconds *= 86400; break;
    case 'h': seconds *= 3600; break;
    case 'm': seconds *= 60; break;
    }
    return seconds >= 120 && seconds <= UINT32_MAX;
}

static bool read_number(const char *text, uint32_t *result)
{
    if (!*text || strlen(text) > 10 || text[strspn(text, "0123456789")])
        return false;
    unsigned long long n = strtoull(text, NULL, 10);
    if (n > UINT32_MAX)
        return false;
    *result = n;
    return true;
}

static void read_range(section *s, const struct subnet *net, json *row)
{
    const char *start = opt(s, "start"), *limit = opt(s, "limit");
    uint32_t offset = 100, size = 150;
    if ((*start && !read_number(start, &offset) && !ipv4(start, &offset)) ||
        (*limit && !read_number(limit, &size)) || !size)
        return;
    uint32_t first = net->network | (offset & (net->broadcast - net->network));
    if (first == net->network)
        first++;
    if (first == net->ip)
        first++;
    uint32_t last = size >= net->broadcast - first ? net->broadcast - 1 : first + size - 1;
    if (last == net->ip)
        last--;
    if (first <= last) {
        put_ip(row, "start_ip", first);
        put_ip(row, "end_ip", last);
    }
}

static int option_type(const char *value)
{
    size_t len = strcspn(value, ",");
    if ((len == 1 && *value == '3') || (len == 13 && !strncmp(value, "option:router", len)))
        return 3;
    if ((len == 1 && *value == '6') || (len == 17 && !strncmp(value, "option:dns-server", len)))
        return 6;
    return 0;
}

static bool valid_dns(const char *dns)
{
    if (!*dns)
        return true;
    const char *p = dns;
    while (*p) {
        char buf[INET_ADDRSTRLEN];
        uint32_t ip;
        size_t n = strcspn(p, ",");
        if (!n || n >= sizeof(buf) || (p[n] && !p[n + 1]))
            return false;
        memcpy(buf, p, n);
        buf[n] = 0;
        if (!ipv4(buf, &ip) || !unicast(ip))
            return false;
        p += n + (p[n] == ',');
    }
    return true;
}

static bool read_options(section *s, json *row)
{
    const char *keys[] = { "dhcp_option", "dhcp_option_force" };
    bool simple = true;
    for (int k = 0; k < 2; k++) {
        json *opts = values(s, keys[k]);
        for (int i = 0; i < count(opts); i++) {
            const char *v = item(opts, i);
            int type = option_type(v);
            if (!type)
                continue;
            const char *key = type == 3 ? "gateway" : "dns";
            const char *comma = strchr(v, ',');
            uint32_t ip;
            if (k || !comma || !comma[1] || field(row, key) ||
                (type == 3 ? (!ipv4(comma + 1, &ip) || !unicast(ip)) : !valid_dns(comma + 1)))
                simple = false;
            if (comma)
                put_text(row, key, comma + 1);
        }
        json_object_put(opts);
    }
    return simple;
}

static int write_options(section *s, const char *gateway, const char *dns)
{
    json *opts = values(s, "dhcp_option");
    int rc = set_opt(s, "dhcp_option", NULL);
    for (int i = 0; !rc && i < count(opts); i++) {
        const char *v = item(opts, i);
        if (!option_type(v))
            rc = iface_add_list_value(s, "dhcp_option", v);
    }
    json_object_put(opts);
    char buf[260];
    if (!rc && *gateway) {
        snprintf(buf, sizeof(buf), "3,%s", gateway);
        rc = iface_add_list_value(s, "dhcp_option", buf);
    }
    if (!rc && *dns) {
        snprintf(buf, sizeof(buf), "6,%s", dns);
        rc = iface_add_list_value(s, "dhcp_option", buf);
    }
    return rc;
}

static bool shared_lease(section *s)
{
    const char *mode = opt(s, "dhcpv6");
    return eq(mode, "server") || eq(mode, "hybrid");
}

static bool service_details(section *s, json *iface, const struct subnet *net, json *row)
{
    const char *lease = opt(s, "leasetime"), *mask = opt(s, "netmask");
    put_text(row, "interface", strval(iface, "name"));
    put_text(row, "leasetime", *lease ? lease : "12h");
    json_object_object_add(row, "enabled", json_object_new_boolean(enabled(s)));
    if (*mask && !eq(mask, strval(iface, "netmask")))
        return false;
    read_range(s, net, row);
    const char *v4 = opt(s, "dhcpv4");
    const char *dynamic = *opt(s, "dynamicdhcpv4") ? "dynamicdhcpv4" : "dynamicdhcp";
    return read_options(s, row) && (!*lease || valid_lease(lease)) &&
           (!*opt(s, dynamic) || flag(s, dynamic)) &&
           (!*v4 || eq(v4, "server") || eq(v4, "disabled")) &&
           strlen(strval(row, "dns")) <= 255;
}

static void describe_services(struct dhcp_config *d, json *data)
{
    json *interfaces = array_field(data, "interfaces");
    json *services = array_field(data, "services");
    for (int i = 0; i < count(d->networks); i++) {
        json *iface = json_object_array_get_idx(d->networks, i);
        struct subnet net;
        if (!eligible(iface, &net))
            continue;
        bool duplicate;
        const char *name = strval(iface, "name");
        section *s = lookup_service(d, name, &duplicate);
        json *entry = json_object_new_object();
        put_text(entry, "name", name);
        put_text(entry, "ipaddr", strval(iface, "ipaddr"));
        put_text(entry, "netmask", strval(iface, "netmask"));
        if (s && *opt(s, "leasetime"))
            put_text(entry, "leasetime", opt(s, "leasetime"));
        json_object_object_add(entry, "shared_lease", json_object_new_boolean(s && shared_lease(s)));
        json *row = json_object_new_object();
        bool simple = !s || service_details(s, iface, &net, row);
        bool available = simple && !duplicate && !has_service(s);
        json_object_object_add(entry, "available", json_object_new_boolean(available));
        json_object_array_add(interfaces, entry);
        if (available) {
            put_text(entry, "gateway", strval(row, "gateway"));
            put_text(entry, "dns", strval(row, "dns"));
            json_object_put(row);
            continue;
        }
        if (duplicate || !simple)
            put_text(row, "readonly", duplicate ? "duplicate_service" : "custom_service");
        json_object_array_add(services, row);
    }
}

static section *create_service(struct uci_package *pkg, const char *name)
{
    section *s;
    if (uci_lookup_section(pkg->ctx, pkg, name)) {
        if (uci_add_section(pkg->ctx, pkg, "dhcp", &s))
            return NULL;
    } else {
        struct uci_ptr ptr = { .p = pkg, .section = name, .value = "dhcp" };
        if (uci_set(pkg->ctx, &ptr))
            return NULL;
        s = ptr.s;
    }
    if (!s || set_opt(s, "interface", name))
        return NULL;
    return s;
}

static int set_enabled(struct dhcp_config *d, section *s, bool active)
{
    /* ignore also disables IPv6 when dnsmasq provides both families. */
    if (active && set_opt(s, "ignore", NULL))
        return -1;
    if (!active && !d->dnsmasq_ipv6 && set_opt(s, "ignore", "1"))
        return -1;
    return set_opt(s, "dhcpv4", active ? "server" : "disabled");
}

static int remove_service(struct dhcp_config *d, section *s)
{
    if (set_enabled(d, s, false) || set_opt(s, "start", NULL) || set_opt(s, "limit", NULL) ||
        write_options(s, "", ""))
        return -1;
    struct uci_element *e;
    bool shared = false;
    uci_foreach_element(&s->options, e) {
        if (!eq(e->name, "interface") && !eq(e->name, "ignore") &&
            !eq(e->name, "dhcpv4") && !eq(e->name, "leasetime"))
            shared = true;
    }
    if (shared)
        return shared_lease(s) ? 0 : set_opt(s, "leasetime", NULL);
    struct uci_ptr ptr = { .p = s->package, .s = s };
    return uci_delete(s->package->ctx, &ptr);
}

static const char *save_service(struct dhcp_config *d, section *s, const struct subnet *net, json *req)
{
    const char *gateway = strval(req, "gateway"), *dns = strval(req, "dns");
    const char *lease = strval(req, "leasetime");
    json *active = field(req, "enabled");
    if ((!json_object_is_type(active, json_type_boolean) &&
         (!json_object_is_type(active, json_type_int) ||
          (json_object_get_int64(active) != 0 && json_object_get_int64(active) != 1))) ||
        !valid_string(field(req, "gateway"), 15) || !valid_string(field(req, "dns"), 255))
        return "bad_request";
    uint32_t first, last, router;
    if (!valid_string(field(req, "start_ip"), 15) || !valid_string(field(req, "end_ip"), 15) ||
        !ipv4(strval(req, "start_ip"), &first) || !ipv4(strval(req, "end_ip"), &last) ||
        !usable(net, first) || !usable(net, last) || first > last)
        return "invalid_range";
    if (contains_local_ip(d->networks, first, last))
        return "local_ip";
    if (*gateway && (!ipv4(gateway, &router) || !usable(net, router) ||
        (first <= router && router <= last)))
        return "invalid_gateway";
    if (!valid_dns(dns))
        return "invalid_dns";
    if (!valid_string(field(req, "leasetime"), 16) || !valid_lease(lease))
        return "invalid_lease";
    if (!s)
        s = create_service(d->cfg.pkg[DHCP], strval(req, "interface"));
    char start[16], limit[16];
    snprintf(start, sizeof(start), "%u", (unsigned)(first - net->network));
    snprintf(limit, sizeof(limit), "%u", (unsigned)(last - first + 1));
    if (!s || set_enabled(d, s, json_object_get_boolean(active)) || set_opt(s, "start", start) ||
        set_opt(s, "limit", limit) || set_opt(s, "leasetime", lease) || write_options(s, gateway, dns))
        return "save_failed";
    return NULL;
}

static const char *change_service(struct dhcp_config *d, json *req)
{
    const char *name = strval(req, "interface"), *action = strval(req, "action");
    json *iface = find_by(d->networks, "name", name);
    struct subnet net;
    if (!valid_string(field(req, "interface"), 255) || !eligible(iface, &net))
        return "invalid_interface";

    bool duplicate;
    section *s = lookup_service(d, name, &duplicate);
    if (duplicate)
        return "duplicate_service";
    bool adding = eq(action, "add");
    if ((adding && has_service(s)) || (!adding && !has_service(s)))
        return "stale_config";
    if (s) {
        json *row = json_object_new_object();
        bool simple = service_details(s, iface, &net, row);
        json_object_put(row);
        if (!simple)
            return "custom_service";
    }
    if (eq(action, "delete"))
        return remove_service(d, s) ? "save_failed" : NULL;
    return save_service(d, s, &net, req);
}

static bool valid_mac(const char *mac)
{
    if (strlen(mac) != 17 || eq(mac, "00:00:00:00:00:00"))
        return false;
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2 ? mac[i] != ':' : !isxdigit((unsigned char)mac[i]))
            return false;
    }
    return !(strtoul(mac, NULL, 16) & 1);
}

static bool valid_hostname(const char *name)
{
    if (!*name)
        return true;
    size_t len = strlen(name);
    if (len > 63 || name[0] == '-' || name[len - 1] == '-')
        return false;
    for (size_t i = 0; i < len; i++)
        if (!isalnum((unsigned char)name[i]) && name[i] != '-' && name[i] != '_')
            return false;
    return true;
}

static bool simple_host(section *s, json *macs)
{
    uint32_t addr;
    const char *lease = opt(s, "leasetime");
    if (count(macs) != 1 || !valid_mac(item(macs, 0)) || !ipv4(opt(s, "ip"), &addr) ||
        (*lease && !valid_lease(lease)))
        return false;
    struct uci_element *e;
    uci_foreach_element(&s->options, e) {
        if (!eq(e->name, "name") && !eq(e->name, "mac") && !eq(e->name, "ip") &&
            !eq(e->name, "leasetime"))
            return false;
    }
    return true;
}

static void describe_hosts(struct uci_package *pkg, json *data)
{
    json *hosts = array_field(data, "hosts");
    struct uci_element *e;
    uci_foreach_element(&pkg->sections, e) {
        section *s = uci_to_section(e);
        uint32_t addr;
        if (!eq(s->type, "host") || !ipv4(opt(s, "ip"), &addr))
            continue;
        json *row = json_object_new_object(), *macs = values(s, "mac");
        put_text(row, "id", s->e.name);
        put_text(row, "name", opt(s, "name"));
        put_text(row, "ip", opt(s, "ip"));
        put_text(row, "leasetime", opt(s, "leasetime"));
        json_object_object_add(row, "macs", macs);
        if (!simple_host(s, macs))
            put_text(row, "readonly", "custom_host");
        json_object_array_add(hosts, row);
    }
}

static const char *host_conflict(struct uci_package *pkg, section *current, const char *mac, const char *ip)
{
    struct uci_element *e;
    uci_foreach_element(&pkg->sections, e) {
        section *s = uci_to_section(e);
        if (s == current || !eq(s->type, "host"))
            continue;
        if (eq(ip, opt(s, "ip")))
            return "duplicate_ip";
        json *macs = values(s, "mac");
        bool found = false;
        for (int i = 0; i < count(macs); i++)
            if (!strcasecmp(mac, item(macs, i)))
                found = true;
        json_object_put(macs);
        if (found)
            return "duplicate_mac";
    }
    return NULL;
}

static bool valid_static_ip(json *networks, const char *ip)
{
    uint32_t addr;
    if (!ipv4(ip, &addr) || contains_local_ip(networks, addr, addr))
        return false;
    for (int i = 0; i < count(networks); i++) {
        struct subnet net;
        if (eligible(json_object_array_get_idx(networks, i), &net) && usable(&net, addr))
            return true;
    }
    return false;
}

static const char *change_host(struct dhcp_config *d, json *req)
{
    struct uci_package *pkg = d->cfg.pkg[DHCP];
    const char *action = strval(req, "action");
    section *s = NULL;
    if (!eq(action, "add")) {
        if (!valid_string(field(req, "id"), 255))
            return "bad_request";
        s = uci_lookup_section(pkg->ctx, pkg, strval(req, "id"));
        if (!s || !eq(s->type, "host"))
            return "stale_config";
        json *macs = values(s, "mac");
        bool simple = simple_host(s, macs);
        bool same = simple && eq(item(macs, 0), strval(req, "original_mac")) &&
                    eq(opt(s, "ip"), strval(req, "original_ip"));
        json_object_put(macs);
        if (!simple)
            return "custom_host";
        if (!same)
            return "stale_config";
        if (eq(action, "delete")) {
            struct uci_ptr ptr = { .p = pkg, .s = s };
            return uci_delete(pkg->ctx, &ptr) ? "save_failed" : NULL;
        }
    }
    const char *name = strval(req, "name"), *mac = strval(req, "mac"), *ip = strval(req, "ip");
    const char *lease = strval(req, "leasetime");
    if (!valid_string(field(req, "name"), 63) || !valid_hostname(name))
        return "invalid_hostname";
    if (!valid_string(field(req, "mac"), 17) || !valid_mac(mac))
        return "invalid_mac";
    if (!valid_string(field(req, "ip"), 15) || !valid_static_ip(d->networks, ip))
        return "invalid_ip";
    if (!valid_string(field(req, "leasetime"), 16) || (*lease && !valid_lease(lease)))
        return "invalid_lease";
    const char *error = host_conflict(pkg, s, mac, ip);
    if (error)
        return error;
    if ((!s && uci_add_section(pkg->ctx, pkg, "host", &s)) || set_opt(s, "name", name) ||
        set_opt(s, "ip", ip) || set_opt(s, "mac", NULL) || iface_add_list_value(s, "mac", mac) ||
        set_opt(s, "leasetime", lease))
        return "save_failed";
    return NULL;
}

enum dhcp_operation { READ_CONFIG, WRITE_SERVICE, WRITE_HOST };

static json *dhcp_request(json *req, enum dhcp_operation op)
{
    struct dhcp_config d = {0};
    struct interface_config *cfg = &d.cfg;
    json *data = NULL;
    const char *error = "load_failed";
    if (load_interface_config(cfg, false) || stat("/etc/config/dhcp", &cfg->original[DHCP]) ||
        uci_load(cfg->ctx, "/etc/config/dhcp", &cfg->pkg[DHCP]))
        goto done;
    const char *blocked = backend_error(&d);
    d.networks = configured_static_interfaces(cfg);
    if (op == READ_CONFIG) {
        data = json_object_new_object();
        if (blocked)
            put_text(data, "blocked", blocked);
        describe_services(&d, data);
        describe_hosts(cfg->pkg[DHCP], data);
        error = NULL;
    } else if (blocked) {
        error = blocked;
    } else if (!json_object_is_type(req, json_type_object)) {
        error = "bad_request";
    } else {
        const char *action = strval(req, "action");
        if (!valid_string(field(req, "action"), 6) ||
            (!eq(action, "add") && !eq(action, "edit") && !eq(action, "delete"))) {
            error = "bad_request";
            goto done;
        }
        error = op == WRITE_SERVICE ? change_service(&d, req) : change_host(&d, req);
        if (!error)
            error = apply_dhcp_config(cfg);
    }
done:
    json_object_put(d.networks);
    if (cfg->ctx)
        uci_free_context(cfg->ctx);
    return reply(error, data);
}

json *fwx_api_get_dhcp_config(json *req)
{
    return dhcp_request(req, READ_CONFIG);
}

json *fwx_api_set_dhcp_service(json *req)
{
    return dhcp_request(req, WRITE_SERVICE);
}

json *fwx_api_set_dhcp_host(json *req)
{
    return dhcp_request(req, WRITE_HOST);
}

static void receive_leases(struct ubus_request *req, int type, struct blob_attr *msg)
{
    char *text = blobmsg_format_json(msg, true);
    if (!text)
        return;
    json **data = req->priv;
    json_object_put(*data);
    *data = json_tokener_parse(text);
    free(text);
}

json *fwx_api_get_dhcp_leases(json *req)
{
    struct ubus_context *ctx = ubus_connect(NULL);
    struct blob_buf args = {0};
    json *data = NULL;
    uint32_t id;
    int rc = -1;
    if (ctx) {
        if (!ubus_lookup_id(ctx, "luci-rpc", &id)) {
            blob_buf_init(&args, 0);
            blobmsg_add_u32(&args, "family", 4);
            rc = ubus_invoke(ctx, id, "getDHCPLeases", args.head, receive_leases, &data, 2000);
            blob_buf_free(&args);
        }
        ubus_free(ctx);
    }
    if (rc || !json_object_is_type(field(data, "dhcp_leases"), json_type_array)) {
        json_object_put(data);
        return reply("leases_failed", NULL);
    }
    return reply(NULL, data);
}
