// SPDX-License-Identifier: GPL-2.0-or-later
#include <arpa/inet.h>
#include <ctype.h>
#include <net/if.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <libubox/blobmsg_json.h>
#include <libubus.h>
#include "fwx.h"
#include "fwx_network.h"
#include "network_internal.h"

static bool supported(const char *proto)
{
    return eq(proto, "dhcp") || eq(proto, "static") || eq(proto, "pppoe");
}

static void receive_dump(struct ubus_request *req, int type, struct blob_attr *msg)
{
    char *buf = blobmsg_format_json(msg, true);
    if (buf) {
        json **result = req->priv;
        json_object_put(*result);
        *result = json_tokener_parse(buf);
        free(buf);
    }
}

json *netifd_interfaces(const char *name)
{
    struct ubus_context *ctx = ubus_connect(NULL);
    struct blob_buf args = {0};
    uint32_t id;
    json *data = NULL;
    if (!ctx)
        return NULL;
    if (!ubus_lookup_id(ctx, "network.interface", &id)) {
        if (name) {
            blob_buf_init(&args, 0);
            blobmsg_add_string(&args, "interface", name);
        }
        int rc = ubus_invoke(ctx, id, name ? "status" : "dump", args.head, receive_dump, &data, 2000);
        blob_buf_free(&args);
        if (rc) {
            json_object_put(data);
            data = name && rc == UBUS_STATUS_NOT_FOUND ? json_object_new_object() : NULL;
        }
    }
    ubus_free(ctx);
    return data;
}

static int prefix_length(const char *mask)
{
    struct in_addr addr;
    if (!mask || !*mask)
        return -1;
    if (!mask[strspn(mask, "0123456789")] && strlen(mask) <= 2)
        return atoi(mask) <= 32 ? atoi(mask) : -1;
    if (inet_pton(AF_INET, mask, &addr) != 1)
        return -1;
    uint32_t inverse = ~ntohl(addr.s_addr);
    return (inverse & (inverse + 1)) ? -1 : __builtin_popcount(~inverse);
}

static void address_info(section *s, json *row)
{
    json *addresses = values(s, "ipaddr");
    const char *mask = opt(s, "netmask");
    char addr[64] = "", dotted[INET_ADDRSTRLEN];
    if (count(addresses))
        snprintf(addr, sizeof(addr), "%s", item(addresses, 0));
    char *slash = strchr(addr, '/');
    if (slash) {
        *slash = 0;
        mask = slash + 1;
    }
    int bits = prefix_length(mask);
    if (bits >= 0) {
        struct in_addr m = { .s_addr = htonl(bits ? UINT32_MAX << (32 - bits) : 0) };
        mask = inet_ntop(AF_INET, &m, dotted, sizeof(dotted));
    }
    json_object_object_add(row, "addresses", addresses);
    put_text(row, "ipaddr", addr);
    put_text(row, "netmask", mask);
    put_text(row, "gateway", opt(s, "gateway"));
    json_object_object_add(row, "dns", values(s, "dns"));
}

static void describe_interface(section *s, json *row, json *state, json *zones,
                               const struct ifaddrs *devices)
{
    const char *name = s->e.name, *proto = opt(s, "proto");
    put_text(row, "name", name);
    put_text(row, "proto", proto);
    put_text(row, "device", device_of(s));
    json_object_object_add(row, "device_locked", json_object_new_boolean(legacy_bridge(s)));
    put_text(row, "l3_device", strval(state, "l3_device"));
    put_text(row, "status", interface_state_name(state));
    json_object_object_add(row, "editable", json_object_new_boolean(supported(proto) && !s->anonymous));
    if (eq(proto, "pppoe"))
        put_text(row, "username", opt(s, "username"));
    if (eq(proto, "static"))
        address_info(s, row);
    json *live = array_field(row, "live_addresses");
    json *addresses = field(state, "ipv4-address");
    for (int i = 0; i < count(addresses); i++) {
        json *a = json_object_array_get_idx(addresses, i);
        char buf[96];
        snprintf(buf, sizeof(buf), "%s/%d", strval(a, "address"), json_object_get_int(field(a, "mask")));
        append(live, buf);
    }
    append_interface_ipv6(live, state, devices);
    json *memberships = array_field(row, "zones");
    for (int i = 0; i < count(zones); i++) {
        json *zone = json_object_array_get_idx(zones, i), *members = field(zone, "networks");
        for (int j = 0; j < count(members); j++)
            if (eq(name, item(members, j)))
                append(memberships, strval(zone, "name"));
    }
}

static json *zone_list(struct uci_package *fw)
{
    json *zones = json_object_new_array();
    struct uci_element *e;
    uci_foreach_element(&fw->sections, e) {
        section *s = uci_to_section(e);
        if (!eq(s->type, "zone") || !*opt(s, "name"))
            continue;
        json *row = json_object_new_object();
        put_text(row, "name", opt(s, "name"));
        json_object_object_add(row, "networks", values(s, "network"));
        json_object_array_add(zones, row);
    }
    return zones;
}

json *configured_static_interfaces(struct interface_config *cfg)
{
    json *list = json_object_new_array(), *zones = zone_list(cfg->pkg[FIREWALL]);
    struct uci_element *e;
    uci_foreach_element(&cfg->pkg[NETWORK]->sections, e) {
        section *s = uci_to_section(e);
        if (!visible(s) || s->anonymous || !eq(opt(s, "proto"), "static"))
            continue;
        json *row = json_object_new_object();
        describe_interface(s, row, NULL, zones, NULL);
        json_object_array_add(list, row);
    }
    json_object_put(zones);
    return list;
}

static json *read_interfaces(struct interface_config *cfg, section *one)
{
    json *data = json_object_new_object(), *zones = zone_list(cfg->pkg[FIREWALL]);
    json *dump = netifd_interfaces(NULL), *items = field(dump, "interface");
    struct ifaddrs *devices = NULL;
    if (dump && getifaddrs(&devices))
        devices = NULL;
    if (one) {
        describe_interface(one, data, find_by(items, "interface", one->e.name), zones, devices);
        json_object_put(zones);
    } else {
        struct uci_element *e;
        json *list = array_field(data, "list"), *templates = array_field(data, "templates");
        append(templates, "lan");
        append(templates, "wan");
        json_object_object_add(data, "zones", zones);
        json_object_object_add(data, "devices", network_device_list(cfg->pkg[NETWORK], false));
        uci_foreach_element(&cfg->pkg[NETWORK]->sections, e) {
            section *s = uci_to_section(e);
            if (!visible(s))
                continue;
            json *row = json_object_new_object();
            describe_interface(s, row, find_by(items, "interface", e->name), zones, devices);
            json_object_array_add(list, row);
        }
    }
    if (devices)
        freeifaddrs(devices);
    json_object_put(dump);
    return data;
}

static int zones_named(struct uci_package *fw, const char *name, section **match)
{
    int n = 0;
    struct uci_element *e;
    uci_foreach_element(&fw->sections, e) {
        section *s = uci_to_section(e);
        if (eq(s->type, "zone") && eq(opt(s, "name"), name)) {
            if (match)
                *match = s;
            n++;
        }
    }
    return n;
}

static int wan_rules(struct uci_package *fw, const char *name)
{
    static const char *const labels[] = {"DHCP-Renew", "Ping", "IGMP"};
    static const char *const protocols[] = {"udp", "icmp", "igmp"};
    for (int i = 0; i < 3; i++) {
        char label[64];
        section *rule;
        snprintf(label, sizeof(label), "Allow-%s-%s", labels[i], name);
        if (uci_add_section(fw->ctx, fw, "rule", &rule) ||
            set_opt(rule, "name", label) || set_opt(rule, "src", name) ||
            set_opt(rule, "target", "ACCEPT") || set_opt(rule, "family", "ipv4") ||
            set_opt(rule, "proto", protocols[i]) ||
            (!i && set_opt(rule, "dest_port", "68")) ||
            (i == 1 && set_opt(rule, "icmp_type", "echo-request")))
            return -1;
    }
    return 0;
}

static int add_forward(struct uci_package *fw, const char *src, const char *dest)
{
    section *s;
    struct uci_element *e;
    uci_foreach_element(&fw->sections, e) {
        s = uci_to_section(e);
        if (eq(s->type, "forwarding") && eq(opt(s, "src"), src) && eq(opt(s, "dest"), dest))
            return 0;
    }
    return uci_add_section(fw->ctx, fw, "forwarding", &s) ||
           set_opt(s, "src", src) || set_opt(s, "dest", dest);
}

static int link_zone_network(section *zone, const char *name)
{
    json *members = values(zone, "network");
    for (int i = 0; i < count(members); i++) {
        if (eq(item(members, i), name)) {
            json_object_put(members);
            return 0;
        }
    }

    /* Older configurations store multiple networks in one space-separated option. */
    struct uci_option *option = uci_lookup_option(zone->package->ctx, zone, "network");
    int rc = 0;
    if (option && option->type == UCI_TYPE_STRING) {
        if (*option->v.string && !count(members)) {
            json_object_put(members);
            return -1;
        }
        rc = set_opt(zone, "network", NULL);
        for (int i = 0; !rc && i < count(members); i++)
            rc = iface_add_list_value(zone, "network", item(members, i));
    }
    json_object_put(members);
    if (rc || iface_add_list_value(zone, "network", name))
        return -1;
    return 1;
}

static const char *configure_zone(struct interface_config *cfg, json *req, const char *name)
{
    struct uci_package *fw = cfg->pkg[FIREWALL];
    const char *type = strval(req, "template");
    bool wan = eq(type, "wan");
    json *zones = field(req, "forward_zones"), *masq = field(req, "masq");
    if (!wan && !eq(type, "lan"))
        return "bad_request";
    if (masq && (!json_object_is_type(masq, json_type_int) ||
        (json_object_get_int64(masq) != 0 && json_object_get_int64(masq) != 1)))
        return "bad_request";

    section *zone = NULL;
    if (zones_named(fw, name, &zone) > 1)
        return "duplicate_zone";
    bool reuse = zone != NULL;
    if (!reuse) {
        if (zones && !empty_table(zones) && !json_object_is_type(zones, json_type_array))
            return "bad_zone";
        for (int i = 0; i < count(zones); i++) {
            if (!valid_string(json_object_array_get_idx(zones, i), 64) || !*item(zones, i) ||
                eq(item(zones, i), name) || zones_named(fw, item(zones, i), NULL) != 1)
                return "bad_zone";
        }
        if (uci_add_section(fw->ctx, fw, "zone", &zone) || set_opt(zone, "name", name))
            return "save_failed";
    }

    int linked = link_zone_network(zone, name);
    if (linked < 0)
        return "save_failed";
    if (linked)
        cfg->changed[FIREWALL] = true;
    const char *policy = wan ? "REJECT" : "ACCEPT";
    const struct { const char *key, *value; } defaults[] = {
        {"input", policy}, {"output", "ACCEPT"}, {"forward", policy},
        {"masq", wan && (!masq || json_object_get_int(masq)) ? "1" : "0"},
        {"mtu_fix", wan ? "1" : NULL}
    };
    for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]); i++) {
        if (!defaults[i].value || *opt(zone, defaults[i].key))
            continue;
        if (set_opt(zone, defaults[i].key, defaults[i].value))
            return "save_failed";
        cfg->changed[FIREWALL] = true;
    }
    if (reuse)
        return NULL;
    if (wan && wan_rules(fw, name))
        return "save_failed";
    for (int i = 0; i < count(zones); i++) {
        const char *other = item(zones, i);
        if (add_forward(fw, wan ? other : name, wan ? name : other))
            return "save_failed";
    }
    return NULL;
}

static const char *set_address(section *s, json *req)
{
    json *current = json_object_new_object();
    address_info(s, current);
    json *addresses = field(current, "addresses");
    const char *ip = strval(field(req, "ipaddr") ? req : current, "ipaddr");
    const char *mask = strval(field(req, "netmask") ? req : current, "netmask");
    struct in_addr addr;
    int prefix = prefix_length(mask);
    const char *error = NULL;
    struct uci_option *o = uci_lookup_option(s->package->ctx, s, "ipaddr");
    if (inet_pton(AF_INET, ip, &addr) != 1 || prefix < 0) {
        error = "bad_address";
    } else if ((o && o->type == UCI_TYPE_LIST) || count(addresses) > 1) {
        char cidr[32];
        snprintf(cidr, sizeof(cidr), "%s/%d", ip, prefix);
        if (set_opt(s, "ipaddr", NULL) || iface_add_list_value(s, "ipaddr", cidr))
            error = "save_failed";
        for (int i = 1; !error && i < count(addresses); i++)
            if (iface_add_list_value(s, "ipaddr", item(addresses, i)))
                error = "save_failed";
    } else {
        struct in_addr m = { .s_addr = htonl(prefix ? UINT32_MAX << (32 - prefix) : 0) };
        char dotted[INET_ADDRSTRLEN];
        if (set_opt(s, "ipaddr", ip) || set_opt(s, "netmask", inet_ntop(AF_INET, &m, dotted, sizeof(dotted))))
            error = "save_failed";
    }
    json_object_put(current);
    return error;
}

static const char *set_static(section *s, json *req, bool entering)
{
    if (entering || field(req, "ipaddr") || field(req, "netmask")) {
        const char *error = set_address(s, req);
        if (error)
            return error;
    }
    struct in_addr addr;
    if (field(req, "gateway")) {
        const char *gateway = strval(req, "gateway");
        if (*gateway && inet_pton(AF_INET, gateway, &addr) != 1)
            return "bad_gateway";
        if (set_opt(s, "gateway", gateway))
            return "save_failed";
    }
    json *dns = field(req, "dns");
    if (dns) {
        if (!json_object_is_type(dns, json_type_array) && !empty_table(dns))
            return "bad_dns";
        if (set_opt(s, "dns", NULL))
            return "save_failed";
        for (int i = 0; i < count(dns); i++) {
            if (!valid_string(json_object_array_get_idx(dns, i), INET_ADDRSTRLEN) ||
                inet_pton(AF_INET, item(dns, i), &addr) != 1)
                return "bad_dns";
            if (iface_add_list_value(s, "dns", item(dns, i)))
                return "save_failed";
        }
    }
    return NULL;
}

static const char *set_protocol(section *s, json *req)
{
    const char *old = opt(s, "proto");
    const char *proto = field(req, "proto") ? strval(req, "proto") : old;
    bool changing = !eq(old, proto);
    if (!supported(proto))
        return "bad_protocol";
    if (changing && eq(old, "static")) {
        json *addresses = values(s, "ipaddr");
        int n = count(addresses);
        json_object_put(addresses);
        if (n > 1)
            return "multi_address";
        if (set_opt(s, "ipaddr", NULL) || set_opt(s, "netmask", NULL) ||
            set_opt(s, "gateway", NULL))
            return "save_failed";
    }
    if (changing && eq(old, "pppoe") &&
        (set_opt(s, "username", NULL) || set_opt(s, "password", NULL)))
        return "save_failed";

    if (eq(proto, "static")) {
        const char *error = set_static(s, req, changing);
        if (error)
            return error;
    } else if (eq(proto, "pppoe")) {
        const char *user = strval(req, "username"), *pass = strval(req, "password");
        if ((changing && (!*user || !*pass)) || (field(req, "username") && !*user))
            return "bad_credentials";
        if ((*user && set_opt(s, "username", user)) || (*pass && set_opt(s, "password", pass)))
            return "save_failed";
    }
    return changing && set_opt(s, "proto", proto) ? "save_failed" : NULL;
}

static bool valid_name(const char *name)
{
    if (!*name || strlen(name) > 15 || eq(name, "loopback"))
        return false;
    for (; *name; name++)
        if (!isalnum((unsigned char)*name) && *name != '_')
            return false;
    return true;
}

static const char *write_interface(struct interface_config *cfg, json *req, section *s)
{
    const char *name = strval(req, "name"), *dev = strval(req, "device");
    struct uci_package *network = cfg->pkg[NETWORK];
    bool create = !s;
    if (create && !valid_name(name))
        return "bad_name";
    bool set_device = create || (field(req, "device") && !eq(device_of(s), dev));
    if (set_device && !create && legacy_bridge(s))
        return "bad_device";
    if (set_device) {
        json *devices = network_device_list(network, false);
        json *selected = find_by(devices, "name", dev);
        bool usable = selected && !*strval(selected, "master");
        json_object_put(devices);
        if (!usable)
            return "bad_device";
    }
    if (create) {
        const char *error = configure_zone(cfg, req, name);
        if (error)
            return error;
        struct uci_ptr ptr = { .p = network, .section = name, .value = "interface" };
        if (uci_set(cfg->ctx, &ptr) || !ptr.s)
            return "save_failed";
        s = ptr.s;
    }
    if (set_device && (set_opt(s, "device", dev) || set_opt(s, "ifname", NULL)))
        return "save_failed";
    cfg->changed[NETWORK] = true;
    return set_protocol(s, req);
}

static int unlink_network(section *s, const char *name)
{
    json *members = values(s, "network");
    bool found = false;
    size_t capacity = 1;
    for (int i = 0; i < count(members); i++) {
        if (eq(item(members, i), name))
            found = true;
        else
            capacity += strlen(item(members, i)) + 1;
    }
    int result = 0;
    if (found) {
        bool wireless = eq(s->type, "wifi-iface");
        char *joined = wireless ? calloc(capacity, 1) : NULL;
        if ((wireless && !joined) || set_opt(s, "network", NULL))
            result = -1;
        for (int i = 0; !result && i < count(members); i++) {
            const char *member = item(members, i);
            if (eq(member, name))
                continue;
            if (wireless) {
                if (*joined)
                    strcat(joined, " ");
                strcat(joined, member);
            } else if (iface_add_list_value(s, "network", member)) {
                result = -1;
            }
        }
        if (!result && wireless && *joined && set_opt(s, "network", joined))
            result = -1;
        free(joined);
    }
    json_object_put(members);
    return result ? -1 : found;
}

static bool remove_section(int pkg, section *s, const char *name)
{
    if (pkg == NETWORK) {
        if (eq(s->type, "interface"))
            return eq(s->e.name, name);
        if (eq(s->type, "rule") || eq(s->type, "rule6"))
            return eq(opt(s, "in"), name) || eq(opt(s, "out"), name);
        if (eq(s->type, "route") || eq(s->type, "route6") || eq(s->type, "alias"))
            return eq(opt(s, "interface"), name);
    }
    if ((pkg == DHCP && eq(s->type, "dhcp")) || (pkg == LUCI && eq(s->type, "ifstate")))
        return eq(opt(s, "interface"), name);
    return false;
}

static const char *delete_interface(struct interface_config *cfg, const char *name)
{
    for (int i = 0; i < CONFIG_COUNT; i++) {
        struct uci_package *pkg = cfg->pkg[i];
        struct uci_element *e, *tmp;
        if (!pkg)
            continue;
        uci_foreach_element_safe(&pkg->sections, tmp, e) {
            section *s = uci_to_section(e);
            if (remove_section(i, s, name)) {
                struct uci_ptr ptr = { .p = pkg, .s = s };
                if (uci_delete(cfg->ctx, &ptr))
                    return "save_failed";
                cfg->changed[i] = true;
            } else if ((i == FIREWALL && eq(s->type, "zone")) ||
                       (i == WIRELESS && eq(s->type, "wifi-iface"))) {
                int ret = unlink_network(s, name);
                if (ret < 0)
                    return "save_failed";
                if (ret)
                    cfg->changed[i] = true;
            }
        }
    }
    return NULL;
}

enum operation { LIST_IFACES, GET_IFACE, ADD_IFACE, MOD_IFACE, DEL_IFACE };

static const char *process_request(struct interface_config *cfg, enum operation op,
                                   json *req, json **data)
{
    const char *keys[] = {"name", "template", "proto", "device", "ipaddr", "netmask",
                          "gateway", "username", "password", NULL};
    if (op == LIST_IFACES) {
        *data = read_interfaces(cfg, NULL);
        return NULL;
    }
    if (!json_object_is_type(req, json_type_object))
        return "bad_request";
    json *v;
    for (int i = 0; keys[i]; i++)
        if (json_object_object_get_ex(req, keys[i], &v) && !valid_string(v, 256))
            return "bad_request";

    const char *name = strval(req, "name");
    if (!*name)
        return "bad_name";
    if (json_object_object_get_ex(req, "masq", &v) && !v)
        return "bad_request";
    section *s = uci_lookup_section(cfg->ctx, cfg->pkg[NETWORK], name);
    if (op == ADD_IFACE) {
        if (s)
            return "interface_exists";
    } else {
        if (!s || !visible(s))
            return "not_found";
        if (op == GET_IFACE) {
            *data = read_interfaces(cfg, s);
            return NULL;
        }
        if (!supported(opt(s, "proto")) || s->anonymous)
            return "read_only";
    }
    const char *error = op == DEL_IFACE ? delete_interface(cfg, name) : write_interface(cfg, req, s);
    return error ? error : apply_interface_config(cfg);
}

static json *interface_request(enum operation op, json *req)
{
    struct interface_config cfg = {0};
    json *data = NULL;
    const char *error = load_interface_config(&cfg, op == DEL_IFACE) ?
                        "load_failed" : process_request(&cfg, op, req, &data);
    if (cfg.ctx)
        uci_free_context(cfg.ctx);
    json *reply = fwx_gen_api_response_data(error ? API_CODE_ERROR : API_CODE_SUCCESS, data);
    if (error)
        put_text(reply, "message", error);
    return reply;
}

json *fwx_api_get_interface_list(json *req)
{
    return interface_request(LIST_IFACES, req);
}

json *fwx_api_get_interface_info(json *req)
{
    return interface_request(GET_IFACE, req);
}

json *fwx_api_add_interface(json *req)
{
    return interface_request(ADD_IFACE, req);
}

json *fwx_api_mod_interface(json *req)
{
    return interface_request(MOD_IFACE, req);
}

json *fwx_api_del_interface(json *req)
{
    return interface_request(DEL_IFACE, req);
}
