// SPDX-License-Identifier: GPL-2.0-or-later
#include <dirent.h>
#include <net/if.h>
#include <unistd.h>
#include "fwx.h"
#include "fwx_network.h"
#include "network_internal.h"

/* Match LuCI network.js iface_patterns_ignore only during sysfs discovery.
 * Explicit UCI device sections are collected separately below. */
static bool ignored_runtime_device(const char *name)
{
    static const char *const prefixes[] = {
        "wmaster", "wifi", "hwsim", "imq", "ifb", "mon.wlan",
        "sit", "gre", "gretap", "ip6gre", "ip6tnl", "tunl"
    };

    if (eq(name, "lo"))
        return true;
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t len = strlen(prefixes[i]);
        if (!strncmp(name, prefixes[i], len) && isdigit((unsigned char)name[len]))
            return true;
    }
    return false;
}

static bool netdev_attr(const char *name, const char *attr)
{
    char path[96];
    snprintf(path, sizeof(path), "/sys/class/net/%s/%s", name, attr);
    return !access(path, F_OK);
}

static bool wireless_netdev(const char *name)
{
    return netdev_attr(name, "phy80211") || netdev_attr(name, "wireless");
}

static bool hidden_runtime_device(struct uci_package *network, const char *name)
{
    if (!strncmp(name, "br-", 3) && name[3] && netdev_attr(name, "bridge")) {
        section *s = uci_lookup_section(network->ctx, network, name + 3);
        if (s && eq(s->type, "interface") && eq(opt(s, "type"), "bridge"))
            return true;
    }
    if (!wireless_netdev(name))
        return false;
    char path[96];
    unsigned int flags = 0;
    snprintf(path, sizeof(path), "/sys/class/net/%s/flags", name);
    FILE *fp = fopen(path, "r");
    if (fp) {
        if (fscanf(fp, "%x", &flags) != 1)
            flags = 0;
        fclose(fp);
    }
    return !(flags & IFF_UP);
}

static void collect_netdev(json *devices, const char *name, bool details)
{
    if (!*name || name[0] == '.' || strlen(name) >= IFNAMSIZ || strchr(name, '/') ||
        strchr(name, ' ') || name[0] == '@' ||
        (!details && (eq(name, "lo") || !strncmp(name, "pppoe-", 6))) ||
        find_by(devices, "name", name))
        return;
    char path[96], link[256];
    snprintf(path, sizeof(path), "/sys/class/net/%s/master", name);
    ssize_t n = readlink(path, link, sizeof(link) - 1);
    json *row = json_object_new_object();
    put_text(row, "name", name);
    if (n > 0) {
        link[n] = 0;
        const char *base = strrchr(link, '/');
        put_text(row, "master", base ? base + 1 : link);
    }
    array_field(row, "users");
    json_object_array_add(devices, row);
}

static bool bridge_vlan_name(section *s, char name[IFNAMSIZ])
{
    const char *base = opt(s, "device"), *vid = opt(s, "vlan"), *alias = opt(s, "alias");
    if (!*base || eq(opt(s, "local"), "0") || !*vid || strlen(vid) > 4 ||
        vid[strspn(vid, "0123456789")] || atoi(vid) > 4095)
        return false;
    int len = snprintf(name, IFNAMSIZ, "%s.%s", base, *alias ? alias : vid);
    return len > 0 && len < IFNAMSIZ;
}

static void describe_devices(struct uci_package *network, json *devices);

json *network_device_list(struct uci_package *network, bool details)
{
    struct uci_element *e;
    json *devices = json_object_new_array();
    DIR *dir = opendir("/sys/class/net");
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)))
            if (entry->d_name[0] != '.' && !ignored_runtime_device(entry->d_name) &&
                (!details || !hidden_runtime_device(network, entry->d_name)))
                collect_netdev(devices, entry->d_name, details);
        closedir(dir);
    }
    uci_foreach_element(&network->sections, e) {
        section *s = uci_to_section(e);
        if (eq(s->type, "device")) {
            collect_netdev(devices, opt(s, "name"), details);
        } else if (details && eq(s->type, "bridge-vlan")) {
            char name[IFNAMSIZ];
            if (bridge_vlan_name(s, name))
                collect_netdev(devices, name, true);
        }
    }
    uci_foreach_element(&network->sections, e) {
        section *s = uci_to_section(e);
        bool legacy = visible(s) && legacy_bridge(s);
        if (legacy || (eq(s->type, "device") && eq(opt(s, "type"), "bridge"))) {
            json *ports = values(s, legacy ? "ifname" : "ports");
            for (int i = 0; i < count(ports); i++) {
                json *dev = find_by(devices, "name", item(ports, i));
                if (dev)
                    put_text(dev, "master", legacy ? e->name : opt(s, "name"));
            }
            json_object_put(ports);
        } else if (visible(s)) {
            json *dev = find_by(devices, "name", device_of(s));
            if (dev)
                append(field(dev, "users"), s->e.name);
        }
    }
    if (details)
        describe_devices(network, devices);
    return devices;
}


static section *device_section(struct uci_package *network, const char *name)
{
    struct uci_element *e;
    section *match = NULL;
    uci_foreach_element(&network->sections, e) {
        section *s = uci_to_section(e);
        if (eq(s->type, "device") && eq(opt(s, "name"), name)) {
            if (match)
                return NULL;
            match = s;
        }
    }
    return match;
}

static bool has_member(json *members, const char *name)
{
    for (int i = 0; i < count(members); i++)
        if (eq(item(members, i), name))
            return true;
    return false;
}

static void sys_value(json *row, const char *key, const char *attr)
{
    char path[96], buf[96];
    snprintf(path, sizeof(path), "/sys/class/net/%s/%s", strval(row, "name"), attr);
    FILE *fp = fopen(path, "r");
    if (!fp)
        return;
    if (fgets(buf, sizeof(buf), fp)) {
        buf[strcspn(buf, "\r\n")] = 0;
        put_text(row, key, buf);
    }
    fclose(fp);
}

static const char *runtime_type(const char *name, bool bridge)
{
    if (wireless_netdev(name))
        return "wifi";
    if (bridge)
        return "bridge";
    if (!strncmp(name, "pppoe-", 6))
        return "tunnel";
    char path[64];
    snprintf(path, sizeof(path), "/proc/net/vlan/%s", name);
    return strchr(name, '.') || !access(path, F_OK) ? "8021q" : "ethernet";
}

static void device_details(struct uci_package *network, json *row)
{
    const char *name = strval(row, "name");
    section *s = device_section(network, name);
    const char *type = s ? opt(s, "type") : "";
    bool bridge = eq(type, "bridge"), vlan = eq(type, "8021q");
    bool runtime_bridge = netdev_attr(name, "bridge");
    if (s && *opt(s, "macaddr"))
        put_text(row, "macaddr", opt(s, "macaddr"));
    else
        sys_value(row, "macaddr", "address");
    if (s && *opt(s, "mtu"))
        put_text(row, "mtu", opt(s, "mtu"));
    else
        sys_value(row, "mtu", "mtu");
    sys_value(row, "state", "operstate");
    sys_value(row, "arptype", "type");
    bool ethernet = eq(strval(row, "arptype"), "1") || (!field(row, "state") && s);
    bool managed = (bridge || vlan) && !eq(name, "lo") && strncmp(name, "pppoe-", 6) != 0;
    /* Only an explicit UCI type grants write access, never a detected device type. */
    put_text(row, "type", s ? (*type ? type : "ethernet") : runtime_type(name, runtime_bridge));
    json_object_object_add(row, "configured", json_object_new_boolean(s != NULL));
    json_object_object_add(row, "editable", json_object_new_boolean(managed));
    json_object_object_add(row, "bridge", json_object_new_boolean(bridge || runtime_bridge));
    json_object_object_add(row, "ethernet", json_object_new_boolean(ethernet && !eq(name, "lo")));
    array_field(row, "children");
    array_field(row, "bridge_vlans");
    if (bridge)
        json_object_object_add(row, "ports", values(s, "ports"));
    if (s && *opt(s, "ifname"))
        put_text(row, "ifname", opt(s, "ifname"));
    if ((vlan || eq(type, "8021ad") || eq(type, "vlan")) && *opt(s, "vid"))
        json_object_object_add(row, "vid", json_object_new_int(atoi(opt(s, "vid"))));
}

static void record_child(json *parent, const char *name)
{
    if (parent && *name && !has_member(field(parent, "children"), name))
        append(field(parent, "children"), name);
}

static void implicit_vlan(json *devices, const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name || !dot[1] || strlen(name) >= IFNAMSIZ ||
        strlen(dot + 1) > 4 || dot[1 + strspn(dot + 1, "0123456789")])
        return;
    int id = atoi(dot + 1);
    if (id < 1 || id > 4094)
        return;
    char base[IFNAMSIZ];
    snprintf(base, sizeof(base), "%.*s", (int)(dot - name), name);
    json *parent = find_by(devices, "name", base);
    json *child = find_by(devices, "name", name);
    if (!parent || *strval(child, "ifname"))
        return;
    if (child && !eq(strval(child, "type"), "ethernet") && !eq(strval(child, "type"), "8021q"))
        return;
    record_child(parent, name);
    if (child) {
        put_text(child, "ifname", base);
        if (!field(child, "vid"))
            json_object_object_add(child, "vid", json_object_new_int(id));
    }
}

static void describe_devices(struct uci_package *network, json *devices)
{
    struct uci_element *e;
    for (int i = 0; i < count(devices); i++)
        device_details(network, json_object_array_get_idx(devices, i));
    uci_foreach_element(&network->sections, e) {
        section *s = uci_to_section(e);
        if (eq(s->type, "bridge-vlan")) {
            json *br = find_by(devices, "name", opt(s, "device"));
            if (br)
                append(field(br, "bridge_vlans"), opt(s, "vlan"));
            char name[IFNAMSIZ];
            if (bridge_vlan_name(s, name)) {
                json *child = find_by(devices, "name", name);
                if (child && !json_object_get_boolean(field(child, "configured"))) {
                    put_text(child, "ifname", opt(s, "device"));
                    json_object_object_add(child, "vid", json_object_new_int(atoi(opt(s, "vlan"))));
                    record_child(br, name);
                }
            }
        } else if (eq(s->type, "device")) {
            record_child(find_by(devices, "name", opt(s, "ifname")), opt(s, "name"));
            if (eq(opt(s, "type"), "bridge")) {
                json *ports = values(s, "ports");
                for (int i = 0; i < count(ports); i++)
                    implicit_vlan(devices, item(ports, i));
                json_object_put(ports);
            }
        } else if (visible(s)) {
            implicit_vlan(devices, device_of(s));
        }
    }
    for (int i = 0; i < count(devices); i++) {
        json *row = json_object_array_get_idx(devices, i);
        if (eq(strval(row, "type"), "8021q") && !*strval(row, "ifname"))
            implicit_vlan(devices, strval(row, "name"));
    }
    for (int i = 0; i < count(devices); i++) {
        json *row = json_object_array_get_idx(devices, i);
        bool used = *strval(row, "master") || count(field(row, "users")) ||
                    count(field(row, "children")) || count(field(row, "bridge_vlans"));
        json_object_object_add(row, "in_use", json_object_new_boolean(used));
    }
}

static bool device_name_ok(const char *name)
{
    if (!*name || strlen(name) >= IFNAMSIZ || !isalnum((unsigned char)*name) ||
        eq(name, "lo") || !strncmp(name, "pppoe-", 6))
        return false;
    for (; *name; name++)
        if (!isalnum((unsigned char)*name) && !strchr("_.-", *name))
            return false;
    return true;
}

static bool device_depends_on(json *devices, json *row, const char *name, int depth)
{
    if (!row)
        return false;
    if (eq(strval(row, "name"), name) || depth > count(devices))
        return true;
    const char *parent = strval(row, "ifname");
    if (*parent && (eq(parent, name) ||
        device_depends_on(devices, find_by(devices, "name", parent), name, depth + 1)))
        return true;
    json *ports = field(row, "ports");
    for (int i = 0; i < count(ports); i++) {
        const char *port = item(ports, i);
        if (eq(port, name) || device_depends_on(devices, find_by(devices, "name", port), name, depth + 1))
            return true;
    }
    return false;
}

static const char *save_bridge(section *s, json *devices, json *old, json *req)
{
    const char *name = strval(req, "name");
    json *ports = field(req, "ports"), *previous = field(old, "ports");
    if (!json_object_is_type(ports, json_type_array) && !empty_table(ports))
        return "bad_ports";
    for (int i = 0; i < count(ports); i++) {
        if (!valid_string(json_object_array_get_idx(ports, i), IFNAMSIZ - 1))
            return "bad_ports";
        const char *port = item(ports, i);
        if (!*port || eq(name, port))
            return "bad_ports";
        for (int j = 0; j < i; j++)
            if (eq(item(ports, j), port))
                return "bad_ports";
        if (has_member(previous, port))
            continue;
        json *dev = find_by(devices, "name", port);
        if (!dev || !json_object_get_boolean(field(dev, "ethernet")) ||
            json_object_get_boolean(field(dev, "bridge")) ||
            count(field(dev, "users")) || *strval(dev, "master"))
            return "port_busy";
        if (device_depends_on(devices, dev, name, 0))
            return "cycle";
    }
    if (set_opt(s, "ports", NULL))
        return "save_failed";
    for (int i = 0; i < count(ports); i++)
        if (iface_add_list_value(s, "ports", item(ports, i)))
            return "save_failed";
    if (!count(ports) && !*opt(s, "bridge_empty") && set_opt(s, "bridge_empty", "1"))
        return "save_failed";
    return NULL;
}

static const char *save_vlan(section *s, json *devices, json *old, json *req)
{
    const char *name = strval(req, "name"), *parent = strval(req, "ifname");
    json *vid = field(req, "vid");
    if (!json_object_is_type(vid, json_type_int) ||
        json_object_get_int64(vid) < 1 || json_object_get_int64(vid) > 4094)
        return "bad_vid";
    if (!valid_string(field(req, "ifname"), IFNAMSIZ - 1) || !*parent || eq(name, parent))
        return "bad_parent";
    json *dev = find_by(devices, "name", parent);
    if (!eq(strval(old, "ifname"), parent) &&
        (!dev || !json_object_get_boolean(field(dev, "ethernet")) || *strval(dev, "master")))
        return "bad_parent";
    if (device_depends_on(devices, dev, name, 0))
        return "cycle";
    int id = json_object_get_int(vid);
    for (int i = 0; i < count(devices); i++) {
        json *row = json_object_array_get_idx(devices, i);
        if (row != old && eq(strval(row, "type"), "8021q") && eq(strval(row, "ifname"), parent) &&
            json_object_get_int(field(row, "vid")) == id)
            return "vlan_exists";
    }
    char value[8];
    snprintf(value, sizeof(value), "%d", id);
    return set_opt(s, "ifname", parent) || set_opt(s, "vid", value) ? "save_failed" : NULL;
}

enum device_operation { DEV_LIST, DEV_INFO, DEV_ADD, DEV_MOD, DEV_DEL };

static const char *write_device(struct interface_config *cfg, enum device_operation op,
                                json *devices, json *row, json *req)
{
    struct uci_package *network = cfg->pkg[NETWORK];
    const char *name = strval(req, "name"), *type = strval(req, "type");
    section *s = device_section(network, name);
    if (field(req, "type") && !valid_string(field(req, "type"), 32))
        return "bad_type";
    if (op == DEV_ADD) {
        if (!device_name_ok(name))
            return "bad_name";
        if (row || s || if_nametoindex(name))
            return "device_exists";
        if (!eq(type, "bridge") && !eq(type, "8021q"))
            return "bad_type";
        if (uci_add_section(cfg->ctx, network, "device", &s) ||
            set_opt(s, "type", type) || set_opt(s, "name", name))
            return "save_failed";
    } else {
        if (!row)
            return "not_found";
        if (!s || !json_object_get_boolean(field(row, "editable")))
            return "read_only";
        if (field(req, "type") && !eq(type, opt(s, "type")))
            return "bad_type";
        type = opt(s, "type");
    }
    if (op == DEV_DEL) {
        if (json_object_get_boolean(field(row, "in_use")))
            return "device_busy";
        struct uci_ptr ptr = { .p = network, .s = s };
        if (uci_delete(cfg->ctx, &ptr))
            return "save_failed";
    } else {
        const char *error = eq(type, "bridge") ? save_bridge(s, devices, row, req) :
                                                save_vlan(s, devices, row, req);
        if (error)
            return error;
    }
    cfg->changed[NETWORK] = true;
    return apply_interface_config(cfg);
}

static json *device_request(enum device_operation op, json *req)
{
    struct interface_config cfg = {0};
    json *data = NULL, *devices = NULL;
    const char *error = NULL;
    if (load_network_config(&cfg)) {
        error = "load_failed";
    } else if (op != DEV_LIST && (!json_object_is_type(req, json_type_object) ||
               !valid_string(field(req, "name"), IFNAMSIZ - 1) || !*strval(req, "name"))) {
        error = "bad_name";
    } else {
        devices = network_device_list(cfg.pkg[NETWORK], true);
        const char *name = strval(req, "name");
        json *row = find_by(devices, "name", name);
        if (op == DEV_LIST) {
            data = json_object_new_object();
            json_object_object_add(data, "list", json_object_get(devices));
        } else if (op == DEV_INFO) {
            if (row)
                data = json_object_get(row);
            else
                error = "not_found";
        } else {
            error = write_device(&cfg, op, devices, row, req);
        }
    }
    json_object_put(devices);
    if (cfg.ctx)
        uci_free_context(cfg.ctx);
    json *reply = fwx_gen_api_response_data(error ? API_CODE_ERROR : API_CODE_SUCCESS, data);
    if (error)
        put_text(reply, "message", error);
    return reply;
}

json *fwx_api_get_network_device_list(json *req)
{
    return device_request(DEV_LIST, req);
}

json *fwx_api_get_network_device_info(json *req)
{
    return device_request(DEV_INFO, req);
}

json *fwx_api_add_network_device(json *req)
{
    return device_request(DEV_ADD, req);
}

json *fwx_api_mod_network_device(json *req)
{
    return device_request(DEV_MOD, req);
}

json *fwx_api_del_network_device(json *req)
{
    return device_request(DEV_DEL, req);
}
