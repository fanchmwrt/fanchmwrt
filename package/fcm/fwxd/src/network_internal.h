// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef FWXD_NETWORK_INTERNAL_H
#define FWXD_NETWORK_INTERNAL_H

#include <ctype.h>
#include <ifaddrs.h>
#include <stdlib.h>
#include <string.h>
#include <json-c/json.h>
#include "interface_config.h"

typedef struct json_object json;
typedef struct uci_section section;

static inline bool eq(const char *a, const char *b)
{
    return a && b && !strcmp(a, b);
}

static inline json *field(json *obj, const char *key)
{
    return obj ? json_object_object_get(obj, key) : NULL;
}

static inline const char *strval(json *obj, const char *key)
{
    json *v = field(obj, key);
    return json_object_is_type(v, json_type_string) ? json_object_get_string(v) : "";
}

static inline int count(json *arr)
{
    return json_object_is_type(arr, json_type_array) ? json_object_array_length(arr) : 0;
}

static inline const char *item(json *arr, int i)
{
    return json_object_get_string(json_object_array_get_idx(arr, i));
}

static inline void put_text(json *obj, const char *key, const char *value)
{
    json_object_object_add(obj, key, json_object_new_string(value ? value : ""));
}

static inline void append(json *arr, const char *value)
{
    json_object_array_add(arr, json_object_new_string(value));
}

static inline json *array_field(json *obj, const char *key)
{
    json *arr = json_object_new_array();
    json_object_object_add(obj, key, arr);
    return arr;
}

static inline json *find_by(json *arr, const char *key, const char *name)
{
    for (int i = 0; i < count(arr); i++) {
        json *row = json_object_array_get_idx(arr, i);
        if (eq(strval(row, key), name))
            return row;
    }
    return NULL;
}

static inline const char *opt(section *s, const char *key)
{
    const char *val = uci_lookup_option_string(s->package->ctx, s, key);
    return val ? val : "";
}

static inline json *values(section *s, const char *key)
{
    struct uci_option *o = uci_lookup_option(s->package->ctx, s, key);
    json *arr = json_object_new_array();
    struct uci_element *e;
    if (!o)
        return arr;
    if (o->type == UCI_TYPE_LIST) {
        uci_foreach_element(&o->v.list, e)
            append(arr, e->name);
    } else {
        char *buf = strdup(o->v.string), *save = NULL;
        if (buf) {
            for (char *v = strtok_r(buf, " \t", &save); v; v = strtok_r(NULL, " \t", &save))
                append(arr, v);
            free(buf);
        }
    }
    return arr;
}

static inline int set_opt(section *s, const char *key, const char *val)
{
    struct uci_context *ctx = s->package->ctx;
    struct uci_ptr ptr = { .p = s->package, .s = s, .option = key, .value = val };
    if (val && *val)
        return uci_set(ctx, &ptr);
    ptr.value = NULL;
    ptr.o = uci_lookup_option(ctx, s, key);
    return ptr.o ? uci_delete(ctx, &ptr) : 0;
}

static inline int iface_add_list_value(section *s, const char *key, const char *val)
{
    struct uci_ptr ptr = { .p = s->package, .s = s, .option = key, .value = val };
    return uci_add_list(s->package->ctx, &ptr);
}

static inline const char *device_of(section *s)
{
    const char *device = opt(s, "device");
    return *device ? device : opt(s, "ifname");
}

static inline bool legacy_bridge(section *s)
{
    return eq(opt(s, "type"), "bridge") && !*opt(s, "device");
}

static inline bool visible(section *s)
{
    return eq(s->type, "interface") && !eq(s->e.name, "loopback");
}

static inline bool empty_table(json *v)
{
    return json_object_is_type(v, json_type_object) && json_object_object_length(v) == 0;
}

static inline bool valid_string(json *v, size_t max)
{
    if (!json_object_is_type(v, json_type_string))
        return false;
    const char *text = json_object_get_string(v);
    if (strlen(text) > max || strlen(text) != (size_t)json_object_get_string_len(v))
        return false;
    for (; *text; text++)
        if (iscntrl((unsigned char)*text))
            return false;
    return true;
}

static inline const char *interface_state_name(json *state)
{
    if (!state)
        return "unknown";
    if (json_object_get_boolean(field(state, "up")))
        return "up";
    return json_object_get_boolean(field(state, "pending")) ? "pending" : "down";
}

json *configured_static_interfaces(struct interface_config *cfg);
json *netifd_interfaces(const char *name);
void append_interface_ipv6(json *list, json *state, const struct ifaddrs *devices);
json *network_device_list(struct uci_package *network, bool details);

#endif
