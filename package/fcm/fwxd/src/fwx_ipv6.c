// SPDX-License-Identifier: GPL-2.0-or-later
#include <arpa/inet.h>
#include <unistd.h>
#include "fwx.h"
#include "fwx_ipv6.h"
#include "network_internal.h"

enum ipv6_mode { MODE_OFF, MODE_ROUTER, MODE_RELAY, MODE_CUSTOM };

struct ipv6_config {
    struct interface_config cfg;
    section *wan, *lan, *wan6;
    section *upstream, *downstream, *alternate;
    bool ppp, automatic;
    const char *blocked;
    json *dump, *wan_state, *v6_state, *lan_state;
};

static const char *option(section *s, const char *key)
{
    return s ? opt(s, key) : "";
}

static bool flag(section *s, const char *key, bool fallback)
{
    const char *v = option(s, key);
    if (!*v)
        return fallback;
    return eq(v, "1") || eq(v, "true") || eq(v, "yes") || eq(v, "on");
}

static const char *service(section *s, const char *key)
{
    const char *v = option(s, key);
    return *v ? v : "disabled";
}

static bool service_mode(section *s, const char *mode, const char *ndp)
{
    return eq(service(s, "ra"), mode) && eq(service(s, "dhcpv6"), mode) &&
           eq(service(s, "ndp"), ndp);
}

static bool inactive(section *s)
{
    return !flag(s, "master", false) && service_mode(s, "disabled", "disabled");
}

static bool valid_assignment(const char *v)
{
    return strlen(v) == 2 && strspn(v, "0123456789") == 2 && atoi(v) >= 48 && atoi(v) <= 64;
}

static const char *dhcp_network(section *s)
{
    const char *name = opt(s, "interface");
    return *name ? name : s->e.name;
}

static bool belongs_to_wan(section *wan, section *wan6)
{
    if (!wan || !wan6 || !visible(wan6) || !eq(opt(wan6, "proto"), "dhcpv6"))
        return false;
    const char *device = device_of(wan6);
    return eq(device, "@wan") ||
           (*device && eq(device, device_of(wan))) ||
           (legacy_bridge(wan) && eq(device, "br-wan"));
}

static const char *lookup_services(struct ipv6_config *v)
{
    struct uci_element *e;
    uci_foreach_element(&v->cfg.pkg[DHCP]->sections, e) {
        section *s = uci_to_section(e);
        if (!eq(s->type, "dhcp"))
            continue;
        const char *name = dhcp_network(s);
        section **target = NULL;
        if (eq(name, "lan"))
            target = &v->downstream;
        else if (eq(name, "wan"))
            target = &v->upstream;
        else if ((v->wan6 && eq(name, "wan6")) || (v->automatic && eq(name, "wan_6")))
            target = &v->alternate;
        if (target) {
            if (*target)
                return "duplicate_service";
            *target = s;
        }
    }
    /* A default dhcp.wan section often exists solely to suppress DHCPv4. */
    if (v->alternate && (!v->upstream || (inactive(v->upstream) && !inactive(v->alternate)))) {
        section *tmp = v->upstream;
        v->upstream = v->alternate;
        v->alternate = tmp;
    }
    return NULL;
}

static const char *load_ipv6(struct ipv6_config *v)
{
    struct interface_config *cfg = &v->cfg;
    if (load_network_config(cfg) || stat("/etc/config/dhcp", &cfg->original[DHCP]) ||
        uci_load(cfg->ctx, "/etc/config/dhcp", &cfg->pkg[DHCP]))
        return "load_failed";

    struct uci_package *net = cfg->pkg[NETWORK];
    v->wan = uci_lookup_section(cfg->ctx, net, "wan");
    v->lan = uci_lookup_section(cfg->ctx, net, "lan");
    section *wan6 = uci_lookup_section(cfg->ctx, net, "wan6");
    const char *proto = option(v->wan, "proto");
    v->ppp = eq(proto, "pppoe");
    if (belongs_to_wan(v->wan, wan6))
        v->wan6 = wan6;
    const char *ipv6 = option(v->wan, "ipv6");
    v->automatic = v->ppp && (!*ipv6 || eq(ipv6, "auto"));

    int work_mode = fwx_uci_get_int_value(cfg->ctx, "fwx.network.work_mode");
    v->blocked = lookup_services(v);
    if (work_mode == 1)
        v->blocked = "bypass";
    else if (work_mode != 0)
        v->blocked = "work_mode_unknown";
    else if (!v->wan || !visible(v->wan))
        v->blocked = "no_wan";
    else if (!v->lan || !visible(v->lan))
        v->blocked = "no_lan";
    else if (wan6 && !v->wan6)
        v->blocked = "wan6_conflict";
    else if (v->ppp && (v->automatic || !v->wan6) &&
             uci_lookup_section(cfg->ctx, net, "wan_6"))
        v->blocked = "wan_6_conflict";
    else if (!v->ppp && !eq(proto, "dhcp") && !eq(proto, "static"))
        v->blocked = "unsupported_wan";

    v->dump = netifd_interfaces(NULL);
    json *items = field(v->dump, "interface");
    if (!json_object_is_type(items, json_type_array))
        return v->blocked ? NULL : "load_failed";
    v->wan_state = find_by(items, "interface", "wan");
    v->lan_state = find_by(items, "interface", "lan");
    if (v->automatic) {
        json *child = find_by(items, "interface", "wan_6");
        if (json_object_get_boolean(field(child, "dynamic")) && eq(strval(child, "proto"), "dhcpv6"))
            v->v6_state = child;
    }
    if (!v->v6_state && v->wan6)
        v->v6_state = find_by(items, "interface", "wan6");
    return NULL;
}

static bool client_enabled(struct ipv6_config *v)
{
    return v->automatic || (v->wan6 && !flag(v->wan6, "disabled", false) &&
           flag(v->wan6, "auto", true) && (!v->ppp || eq(opt(v->wan, "ipv6"), "1")));
}

static bool accepts_prefix(section *s, const char *source)
{
    json *classes = values(s, "ip6class");
    bool matched = !count(classes);
    for (int i = 0; i < count(classes); i++)
        if (eq(item(classes, i), source))
            matched = true;
    json_object_put(classes);
    return matched;
}

static enum ipv6_mode current_mode(struct ipv6_config *v)
{
    section *up = v->upstream, *lan = v->downstream;
    const char *length = option(v->lan, "ip6assign");
    if (v->blocked || !inactive(v->alternate) || flag(lan, "master", false))
        return MODE_CUSTOM;
    if (!client_enabled(v)) {
        if (!*length && inactive(up) && inactive(lan) &&
            (!v->ppp || eq(option(v->wan, "ipv6"), "0")))
            return MODE_OFF;
        return MODE_CUSTOM;
    }

    section *client = v->automatic ? v->wan : v->wan6;
    if (valid_assignment(length) && inactive(up) && service_mode(lan, "server", "disabled") &&
        flag(lan, "ra_slaac", true) && !eq(opt(client, "reqprefix"), "no") &&
        flag(client, "delegate", true) && flag(lan, "dhcpv6_na", true) &&
        accepts_prefix(v->lan, v->automatic ? "wan_6" : "wan6"))
        return MODE_ROUTER;
    if (!*length && flag(up, "master", false) && service_mode(up, "relay", "relay") &&
        service_mode(lan, "relay", "relay") && flag(lan, "ra_slaac", true))
        return MODE_RELAY;
    return MODE_CUSTOM;
}

static void add_unique(json *list, const char *value)
{
    if (!*value)
        return;
    for (int i = 0; i < count(list); i++)
        if (eq(item(list, i), value))
            return;
    append(list, value);
}

static bool ipv6_value(const char *s)
{
    struct in6_addr addr;
    return inet_pton(AF_INET6, s, &addr) == 1 && !IN6_IS_ADDR_UNSPECIFIED(&addr);
}

static void add_cidr(json *list, json *entry)
{
    const char *address = strval(entry, "address");
    if (!ipv6_value(address))
        return;
    char buf[INET6_ADDRSTRLEN + 6];
    snprintf(buf, sizeof(buf), "%s/%d", address, json_object_get_int(field(entry, "mask")));
    add_unique(list, buf);
}

static void read_state(json *out, json *state, bool lan)
{
    json *addresses = field(state, "ipv6-address");
    json *prefixes = field(state, lan ? "ipv6-prefix-assignment" : "ipv6-prefix");
    for (int i = 0; i < count(addresses); i++)
        add_cidr(field(out, "addresses"), json_object_array_get_idx(addresses, i));
    for (int i = 0; i < count(prefixes); i++) {
        json *entry = json_object_array_get_idx(prefixes, i);
        add_cidr(field(out, "prefixes"), entry);
        if (lan)
            add_cidr(field(out, "addresses"), field(entry, "local-address"));
    }
    if (lan)
        return;
    json *routes = field(state, "route"), *dns = field(state, "dns-server");
    for (int i = 0; i < count(routes); i++) {
        json *r = json_object_array_get_idx(routes, i);
        const char *gateway = strval(r, "nexthop");
        if (eq(strval(r, "target"), "::") && !json_object_get_int(field(r, "mask")) &&
            ipv6_value(gateway))
            add_unique(field(out, "gateways"), gateway);
    }
    for (int i = 0; i < count(dns); i++) {
        const char *address = item(dns, i);
        if (address && ipv6_value(address))
            add_unique(field(out, "dns"), address);
    }
}

static json *describe_side(section *s)
{
    json *side = json_object_new_object();
    put_text(side, "ra", service(s, "ra"));
    put_text(side, "dhcpv6", service(s, "dhcpv6"));
    array_field(side, "addresses");
    array_field(side, "prefixes");
    return side;
}

static json *describe_ipv6(struct ipv6_config *v)
{
    json *data = json_object_new_object();
    json *wan = describe_side(v->upstream), *lan = describe_side(v->downstream);
    json_object_object_add(data, "mode", json_object_new_int(current_mode(v)));
    json_object_object_add(data, "configurable", json_object_new_boolean(!v->blocked));
    put_text(data, "reason", v->blocked);
    array_field(wan, "gateways");
    array_field(wan, "dns");
    read_state(wan, v->v6_state, false);
    read_state(wan, v->wan_state, false);
    read_state(lan, v->lan_state, true);
    json_object_object_add(data, "wan", wan);
    json_object_object_add(data, "lan", lan);
    return data;
}

static void shared_prefixes(struct ipv6_config *v, json *shared)
{
    json *states[] = { v->v6_state, v->wan_state };
    bool observed = false;
    for (int k = 0; k < 2; k++) {
        json *prefixes = field(states[k], "ipv6-prefix");
        for (int i = 0; i < count(prefixes); i++) {
            json *assigned = field(json_object_array_get_idx(prefixes, i), "assigned");
            if (!json_object_is_type(assigned, json_type_object))
                continue;
            observed = true;
            json_object_object_foreach(assigned, name, subnet) {
                (void)subnet;
                if (!eq(name, "lan") && !eq(name, "wan") && !eq(name, "wan6") &&
                    !eq(name, "wan_6"))
                    add_unique(shared, name);
            }
        }
    }
    /* A disconnected WAN has no live assignments. Check the configured classes. */
    if (!observed) {
        struct uci_element *e;
        uci_foreach_element(&v->cfg.pkg[NETWORK]->sections, e) {
            section *s = uci_to_section(e);
            if (visible(s) && s != v->lan && s != v->wan && s != v->wan6 &&
                valid_assignment(opt(s, "ip6assign")) &&
                (accepts_prefix(s, "wan") || accepts_prefix(s, v->automatic ? "wan_6" : "wan6")))
                add_unique(shared, e->name);
        }
    }
}

static bool relaying(section *s)
{
    const char *keys[] = { "ra", "dhcpv6", "ndp" };
    for (int i = 0; i < 3; i++) {
        const char *mode = service(s, keys[i]);
        if (eq(mode, "relay") || eq(mode, "hybrid"))
            return true;
    }
    return false;
}

static bool relay_impacts(struct ipv6_config *v, bool enabling, json *masters, json *clients)
{
    bool changes = enabling != flag(v->upstream, "master", false) ||
                   flag(v->alternate, "master", false) || flag(v->downstream, "master", false);
    struct uci_element *e;
    uci_foreach_element(&v->cfg.pkg[DHCP]->sections, e) {
        section *s = uci_to_section(e);
        if (!eq(s->type, "dhcp") || s == v->upstream || s == v->alternate || s == v->downstream)
            continue;
        if (flag(s, "master", false)) {
            if (enabling)
                add_unique(masters, dhcp_network(s));
        } else if (relaying(s)) {
            add_unique(clients, dhcp_network(s));
        }
    }
    return changes || count(masters);
}

/* Bind confirmation to the requested mode and the affected interfaces. Empty
 * lists are omitted so a round trip through Lua cannot turn [] into {}. */
static json *switch_impact(struct ipv6_config *v, enum ipv6_mode mode)
{
    json *shared = json_object_new_array(), *masters = json_object_new_array();
    json *clients = json_object_new_array(), *impact = json_object_new_object();
    section *client = v->automatic ? v->wan : v->wan6;
    if (mode != MODE_ROUTER && client_enabled(v) && !eq(opt(client, "reqprefix"), "no") &&
        flag(client, "delegate", true))
        shared_prefixes(v, shared);
    bool changes = relay_impacts(v, mode == MODE_RELAY, masters, clients);
    json *groups[] = { shared, masters, clients };
    const char *keys[] = { "shared", "masters", "clients" };
    for (int i = 0; i < 3; i++) {
        if (count(groups[i]) && (groups[i] != clients || changes))
            json_object_object_add(impact, keys[i], groups[i]);
        else
            json_object_put(groups[i]);
    }
    if (empty_table(impact)) {
        json_object_put(impact);
        return NULL;
    }
    json_object_object_add(impact, "mode", json_object_new_int(mode));
    return impact;
}

static section *new_section(struct uci_package *pkg, const char *name, const char *type)
{
    struct uci_ptr ptr = { .p = pkg, .section = name, .value = type };
    if (uci_lookup_section(pkg->ctx, pkg, name) || uci_set(pkg->ctx, &ptr))
        return NULL;
    return ptr.s;
}

static section *new_service(struct ipv6_config *v, const char *name)
{
    struct uci_package *dhcp = v->cfg.pkg[DHCP];
    section *s;
    if (!uci_lookup_section(dhcp->ctx, dhcp, name))
        s = new_section(dhcp, name, "dhcp");
    else if (uci_add_section(dhcp->ctx, dhcp, "dhcp", &s))
        return NULL;
    /* Only odhcpd IPv6 services are being added. Keep dnsmasq DHCPv4 off. */
    if (!s || set_opt(s, "interface", name) || set_opt(s, "ignore", "1") ||
        set_opt(s, "dhcpv4", "disabled"))
        return NULL;
    return s;
}

static const char *configure_wan(struct ipv6_config *v, enum ipv6_mode mode)
{
    section *client = v->wan6;
    if (mode == MODE_OFF) {
        if ((v->ppp && set_opt(v->wan, "ipv6", "0")) ||
            (client && set_opt(client, "disabled", "1")))
            return "save_failed";
        return NULL;
    }
    if (v->ppp) {
        /* ipv6=1 negotiates IPv6CP only. "auto" also starts the dynamic client. */
        if (set_opt(v->wan, "ipv6", client ? "1" : "auto"))
            return "save_failed";
        if (!client)
            client = v->wan;
    } else if (!client) {
        const char *device = legacy_bridge(v->wan) ? "br-wan" : device_of(v->wan);
        if (!*device)
            return "no_device";
        client = new_section(v->cfg.pkg[NETWORK], "wan6", "interface");
        if (!client || set_opt(client, "proto", "dhcpv6") || set_opt(client, "device", device))
            return "save_failed";
    }

    if (client != v->wan &&
        (set_opt(client, "disabled", NULL) || set_opt(client, "auto", NULL) ||
         (eq(opt(client, "reqaddress"), "none") && set_opt(client, "reqaddress", "try"))))
        return "save_failed";
    if (mode == MODE_RELAY) {
        if (set_opt(client, "reqprefix", "no") || set_opt(client, "delegate", "0"))
            return "save_failed";
    } else if (set_opt(client, "delegate", "1") ||
               (eq(opt(client, "reqprefix"), "no") && set_opt(client, "reqprefix", "auto"))) {
        return "save_failed";
    }
    return NULL;
}

static int set_services(section *s, enum ipv6_mode mode, bool master)
{
    if (!s)
        return mode == MODE_OFF ? 0 : -1;
    const char *value = mode == MODE_ROUTER ? "server" : mode == MODE_RELAY ? "relay" : "disabled";
    if (set_opt(s, "master", master ? "1" : NULL) || set_opt(s, "ra", value) ||
        set_opt(s, "dhcpv6", value) || set_opt(s, "ndp", mode == MODE_RELAY ? "relay" : "disabled"))
        return -1;
    if (mode != MODE_OFF && set_opt(s, "ra_slaac", "1"))
        return -1;
    if (mode == MODE_ROUTER &&
        (set_opt(s, "ra_flags", NULL) || iface_add_list_value(s, "ra_flags", "managed-config") ||
         iface_add_list_value(s, "ra_flags", "other-config") || set_opt(s, "dhcpv6_na", "1")))
        return -1;
    return 0;
}

static const char *configure_ipv6(struct ipv6_config *v, enum ipv6_mode mode)
{
    if (mode != MODE_OFF && access("/etc/init.d/odhcpd", X_OK))
        return "no_odhcpd";
    const char *error = configure_wan(v, mode);
    if (error)
        return error;

    const char *length = opt(v->lan, "ip6assign");
    if (mode != MODE_ROUTER || !valid_assignment(length)) {
        if (set_opt(v->lan, "ip6assign", mode == MODE_ROUTER ? "64" : NULL))
            return "save_failed";
    }
    /* A custom prefix filter may admit only ULA or another WAN. Keep its
     * existing sources and allow the default client when selecting Router. */
    const char *source = v->ppp && !v->wan6 ? "wan_6" : "wan6";
    if (mode == MODE_ROUTER && !accepts_prefix(v->lan, source) &&
        iface_add_list_value(v->lan, "ip6class", source))
        return "save_failed";
    v->cfg.changed[NETWORK] = true;

    if (!v->downstream && mode != MODE_OFF)
        v->downstream = new_service(v, "lan");
    if (!v->upstream && mode == MODE_RELAY)
        v->upstream = new_service(v, "wan");
    if (mode == MODE_RELAY) {
        /* The caller already confirmed this exact set of previous masters. */
        struct uci_element *e;
        uci_foreach_element(&v->cfg.pkg[DHCP]->sections, e) {
            section *s = uci_to_section(e);
            if (eq(s->type, "dhcp") && s != v->upstream && flag(s, "master", false) &&
                set_opt(s, "master", NULL))
                return "save_failed";
        }
    }
    if (set_services(v->downstream, mode, false) ||
        (mode == MODE_RELAY && set_services(v->upstream, MODE_RELAY, true)) ||
        (mode != MODE_RELAY && !inactive(v->upstream) && set_services(v->upstream, MODE_OFF, false)) ||
        (!inactive(v->alternate) && set_services(v->alternate, MODE_OFF, false)))
        return "save_failed";
    v->cfg.changed[DHCP] = v->upstream || v->downstream || v->alternate;
    return apply_interface_config(&v->cfg);
}

static const char *change_ipv6(struct ipv6_config *v, json *req, json *data)
{
    if (v->blocked)
        return v->blocked;
    json *value = field(req, "mode");
    if (!json_object_is_type(value, json_type_int) || json_object_get_int64(value) < MODE_OFF ||
        json_object_get_int64(value) > MODE_RELAY)
        return "bad_request";
    enum ipv6_mode mode = json_object_get_int(value);
    json_object_object_add(data, "mode", json_object_new_int(mode));
    if (current_mode(v) == mode)
        return NULL;
    json *impact = switch_impact(v, mode);
    if (impact && !json_object_equal(impact, field(req, "confirm"))) {
        json_object_object_add(data, "impact", impact);
        return "confirm_required";
    }
    json_object_put(impact);
    return configure_ipv6(v, mode);
}

static json *ipv6_request(json *req, bool write)
{
    struct ipv6_config v = {0};
    const char *error = load_ipv6(&v);
    json *data = NULL;
    if (!error) {
        if (write) {
            data = json_object_new_object();
            error = change_ipv6(&v, req, data);
        } else {
            data = describe_ipv6(&v);
        }
    }
    json_object_put(v.dump);
    if (v.cfg.ctx)
        uci_free_context(v.cfg.ctx);
    json *response = fwx_gen_api_response_data(error ? API_CODE_ERROR : API_CODE_SUCCESS, data);
    if (error)
        put_text(response, "message", error);
    return response;
}

json *fwx_api_get_ipv6_config(json *req)
{
    return ipv6_request(req, false);
}

json *fwx_api_set_ipv6_config(json *req)
{
    if (!json_object_is_type(req, json_type_object))
        return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    return ipv6_request(req, true);
}
