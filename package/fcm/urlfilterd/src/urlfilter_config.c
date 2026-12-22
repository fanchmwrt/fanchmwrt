// SPDX-License-Identifier: GPL-2.0-or-later
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <uci.h>
#include "urlfilter.h"

struct json_object *urlfilter_config;
struct json_object *urlfilter_get(struct json_object *object, const char *name)
{
    struct json_object *value = NULL;
    if (json_object_is_type(object, json_type_object)) json_object_object_get_ex(object, name, &value);
    return value;
}
int urlfilter_int(struct json_object *object, const char *name, int fallback)
{
    struct json_object *value = urlfilter_get(object, name);
    return value ? json_object_get_int(value) : fallback;
}
void urlfilter_set_int(struct json_object *object, const char *name, int value)
{ json_object_object_add(object, name, json_object_new_int(value)); }
void urlfilter_set_string(struct json_object *object, const char *name, const char *value)
{ json_object_object_add(object, name, json_object_new_string(value ? value : "")); }
struct json_object *urlfilter_clone(struct json_object *object)
{ return json_tokener_parse(json_object_to_json_string_ext(object, JSON_C_TO_STRING_PLAIN)); }

int urlfilter_mac(const char *value, char output[18])
{
    unsigned int i;
    if (!value || strlen(value) != 17) return -1;
    for (i = 0; i < 17; i++) {
        if (i % 3 == 2 ? value[i] != ':' : !isxdigit((unsigned char)value[i])) return -1;
        output[i] = tolower((unsigned char)value[i]);
    }
    output[17] = 0;
    return 0;
}

int urlfilter_time(const char *value)
{
    if (!value || strlen(value) != 5 || value[2] != ':' ||
        !isdigit((unsigned char)value[0]) || !isdigit((unsigned char)value[1]) ||
        !isdigit((unsigned char)value[3]) || !isdigit((unsigned char)value[4])) return -1;
    if ((value[0] - '0') * 10 + value[1] - '0' > 23 ||
        (value[3] - '0') * 10 + value[4] - '0' > 59) return -1;
    return ((value[0] - '0') * 10 + value[1] - '0') * 60 + (value[3] - '0') * 10 + value[4] - '0';
}

static int normalize_domain(const char *value, char output[65])
{
    size_t i, length, label = 0;
    if (!value) return -1;
    while (isspace((unsigned char)*value)) value++;
    length = strlen(value);
    while (length && isspace((unsigned char)value[length - 1])) length--;
    if (!length || length > URLFILTER_URL_LEN) return -1;
    if (value[length - 1] == '.') length--;
    if (!length) return -1;
    for (i = 0; i < length; i++) {
        unsigned char c = value[i];
        if (c == '.') {
            if (!label || value[i - 1] == '-') return -1;
            label = 0;
        } else {
            if (c >= 128 || (!isalnum(c) && c != '-') || (!label && c == '-') || ++label > 63) return -1;
        }
        output[i] = tolower(c);
    }
    if (!label || output[length - 1] == '-') return -1;
    output[length] = 0;
    return 0;
}

static int normalize_list(struct json_object *rule, const char *key, unsigned int limit, int mac, char *error)
{
    struct json_object *input = urlfilter_get(rule, key), *output;
    unsigned int i, j;
    if (!json_object_is_type(input, json_type_array)) {
        snprintf(error, URLFILTER_ERROR_LEN, "%s must be an array", key);
        return -1;
    }
    output = json_object_new_array();
    for (i = 0; i < json_object_array_length(input); i++) {
        struct json_object *item = json_object_array_get_idx(input, i);
        char normalized[65];
        if (!json_object_is_type(item, json_type_string) ||
            (size_t)json_object_get_string_len(item) != strlen(json_object_get_string(item)) ||
            (mac ? urlfilter_mac(json_object_get_string(item), normalized) :
                   normalize_domain(json_object_get_string(item), normalized))) {
            snprintf(error, URLFILTER_ERROR_LEN, "%s item %u is invalid (domain: 1-64 ASCII bytes, no scheme/path)", key, i + 1);
            json_object_put(output);
            return -1;
        }
        for (j = 0; j < json_object_array_length(output); j++)
            if (!strcmp(normalized, json_object_get_string(json_object_array_get_idx(output, j)))) break;
        if (j == json_object_array_length(output)) json_object_array_add(output, json_object_new_string(normalized));
        if (json_object_array_length(output) > limit) {
            snprintf(error, URLFILTER_ERROR_LEN, "%s supports at most %u items", key, limit);
            json_object_put(output);
            return -1;
        }
    }
    json_object_object_add(rule, key, output);
    return 0;
}

static int validate_times(struct json_object *times, char *error)
{
    unsigned int i, j;
    if (!json_object_is_type(times, json_type_array) || !json_object_array_length(times) ||
        json_object_array_length(times) > URLFILTER_MAX_TIMES) goto invalid;
    for (i = 0; i < json_object_array_length(times); i++) {
        struct json_object *time = json_object_array_get_idx(times, i);
        struct json_object *days = urlfilter_get(time, "weekdays");
        if (!json_object_is_type(days, json_type_array) || !json_object_array_length(days) ||
            json_object_array_length(days) > 7 ||
            urlfilter_time(json_object_get_string(urlfilter_get(time, "start_time"))) < 0 ||
            urlfilter_time(json_object_get_string(urlfilter_get(time, "end_time"))) < 0) goto invalid;
        for (j = 0; j < json_object_array_length(days); j++) {
            struct json_object *day = json_object_array_get_idx(days, j);
            if (!json_object_is_type(day, json_type_int) || json_object_get_int(day) < 0 || json_object_get_int(day) > 6) goto invalid;
        }
    }
    return 0;
invalid:
    snprintf(error, URLFILTER_ERROR_LEN, "time_rules requires 1-16 valid weekday/time entries");
    return -1;
}

int urlfilter_rule_validate(struct json_object *rule, char *error)
{
    const char *name = json_object_get_string(urlfilter_get(rule, "name"));
    struct json_object *macs;
    int mode = urlfilter_int(rule, "mode", 1), enabled = urlfilter_int(rule, "enabled", 1);
    char mac[18];
    if (!json_object_is_type(rule, json_type_object) ||
        !json_object_is_type(urlfilter_get(rule, "name"), json_type_string) ||
        !json_object_is_type(urlfilter_get(rule, "mode"), json_type_int) ||
        (!json_object_is_type(urlfilter_get(rule, "enabled"), json_type_int) &&
         !json_object_is_type(urlfilter_get(rule, "enabled"), json_type_boolean)) ||
        !name || !name[0] || strlen(name) > 63 ||
        (size_t)json_object_get_string_len(urlfilter_get(rule, "name")) != strlen(name) ||
        (mode != 1 && mode != 2) || (enabled != 0 && enabled != 1)) {
        snprintf(error, URLFILTER_ERROR_LEN, "invalid rule name, mode or enabled value");
        return -1;
    }
    if (!json_object_object_get_ex(rule, "mac_list", &macs))
        json_object_object_add(rule, "mac_list", json_object_new_array());
    if (normalize_list(rule, "mac_list", URLFILTER_MAX_MACS, 1, error) ||
        normalize_list(rule, "urls", URLFILTER_MAX_URLS, 0, error) ||
        validate_times(urlfilter_get(rule, "time_rules"), error)) return -1;
    macs = urlfilter_get(rule, "mac_list");
    if (!json_object_array_length(urlfilter_get(rule, "urls")) ||
        (mode == 1 && json_object_array_length(macs))) {
        snprintf(error, URLFILTER_ERROR_LEN, "urls cannot be empty; all-user mode cannot contain mac_list");
        return -1;
    }
    if (mode == 2 && !json_object_array_length(macs)) {
        if (urlfilter_mac(json_object_get_string(urlfilter_get(rule, "user_mac")), mac)) {
            snprintf(error, URLFILTER_ERROR_LEN, "specified-user mode requires mac_list or user_mac");
            return -1;
        }
        urlfilter_set_string(rule, "user_mac", mac);
    } else {
        json_object_object_del(rule, "user_mac");
        json_object_object_del(rule, "user_name");
    }
    urlfilter_set_int(rule, "mode", mode);
    urlfilter_set_int(rule, "enabled", enabled);
    return 0;
}

int urlfilter_config_validate(struct json_object *config, char *error)
{
    struct json_object *rules = urlfilter_get(config, "rules");
    unsigned int i, j;
    int enabled = urlfilter_int(config, "enabled", 0);
    if ((!json_object_is_type(urlfilter_get(config, "enabled"), json_type_int) &&
         !json_object_is_type(urlfilter_get(config, "enabled"), json_type_boolean)) ||
        (enabled != 0 && enabled != 1) ||
        !json_object_is_type(rules, json_type_array) || json_object_array_length(rules) > URLFILTER_MAX_RULES) goto invalid;
    for (i = 0; i < json_object_array_length(rules); i++) {
        struct json_object *rule = json_object_array_get_idx(rules, i);
        int id = urlfilter_int(rule, "id", 0);
        if (id <= 0) goto invalid;
        if (urlfilter_rule_validate(rule, error)) return -1;
        for (j = 0; j < i; j++)
            if (urlfilter_int(json_object_array_get_idx(rules, j), "id", 0) == id) goto invalid;
    }
    urlfilter_set_int(config, "enabled", enabled);
    return 0;
invalid:
    snprintf(error, URLFILTER_ERROR_LEN, "invalid configuration, interface, rule count or duplicate id");
    return -1;
}

static void load_list(struct uci_context *ctx, struct uci_section *section, struct json_object *rule,
                      const char *option, const char *key)
{
    struct uci_option *value = uci_lookup_option(ctx, section, option);
    struct json_object *array = json_object_new_array();
    struct uci_element *element;
    if (value && value->type == UCI_TYPE_LIST) {
        uci_foreach_element(&value->v.list, element)
            json_object_array_add(array, json_object_new_string(element->name));
    } else if (value && value->type == UCI_TYPE_STRING && value->v.string[0]) {
        json_object_array_add(array, json_object_new_string(value->v.string));
    }
    json_object_object_add(rule, key, array);
}

static int load_times(struct uci_context *ctx, struct uci_section *section, struct json_object *rule)
{
    struct uci_option *option = uci_lookup_option(ctx, section, "time_rule");
    struct uci_element *element;
    struct json_object *times = json_object_new_array();
    json_object_object_add(rule, "time_rules", times);
    if (!option || option->type != UCI_TYPE_LIST) return -1;
    uci_foreach_element(&option->v.list, element) {
        unsigned int mask, j;
        char start[6], end[6], extra;
        struct json_object *time, *days;
        if (sscanf(element->name, "%u,%5[0-9:],%5[0-9:]%c", &mask, start, end, &extra) != 3 ||
            !mask || mask > 127) return -1;
        time = json_object_new_object();
        days = json_object_new_array();
        for (j = 0; j < 7; j++) if (mask & (1U << j)) json_object_array_add(days, json_object_new_int(j));
        json_object_object_add(time, "weekdays", days);
        urlfilter_set_string(time, "start_time", start);
        urlfilter_set_string(time, "end_time", end);
        json_object_array_add(times, time);
    }
    return 0;
}

struct json_object *urlfilter_config_load(char *error)
{
    struct uci_context *ctx = uci_alloc_context();
    struct uci_package *package = NULL;
    struct uci_element *element;
    struct json_object *config = json_object_new_object(), *rules = json_object_new_array();
    int invalid = 0;
    json_object_object_add(config, "rules", rules);
    urlfilter_set_int(config, "enabled", 0);
    if (!ctx || uci_load(ctx, "urlfilter", &package) != UCI_OK) { invalid = 1; goto done; }
    uci_foreach_element(&package->sections, element) {
        struct uci_section *section = uci_to_section(element);
        const char *value;
        unsigned int i;
        static const char * const numbers[] = {"id", "mode", "enabled"};
        static const char * const strings[] = {"name", "user_mac", "user_name"};
        struct json_object *rule;
        if (!strcmp(section->type, "global")) {
            value = uci_lookup_option_string(ctx, section, "enabled");
            urlfilter_set_int(config, "enabled", value ? atoi(value) : 0);
            continue;
        }
        if (strcmp(section->type, "rule")) continue;
        rule = json_object_new_object();
        for (i = 0; i < 3; i++) {
            value = uci_lookup_option_string(ctx, section, numbers[i]);
            urlfilter_set_int(rule, numbers[i], value ? atoi(value) : (!i ? 0 : 1));
            value = uci_lookup_option_string(ctx, section, strings[i]);
            urlfilter_set_string(rule, strings[i], value ? value : "");
        }
        load_list(ctx, section, rule, "mac_list", "mac_list");
        load_list(ctx, section, rule, "url", "urls");
        invalid |= load_times(ctx, section, rule) != 0;
        json_object_array_add(rules, rule);
    }
done:
    if (ctx) uci_free_context(ctx);
    if (invalid || urlfilter_config_validate(config, error)) {
        if (invalid) snprintf(error, URLFILTER_ERROR_LEN, "cannot load urlfilter UCI configuration or time_rule");
        json_object_put(config);
        return NULL;
    }
    return config;
}

static int set_option(struct uci_context *ctx, struct uci_package *package,
                      struct uci_section *section, const char *key, const char *value, int list)
{
    struct uci_ptr ptr = {.p = package, .s = section, .option = key, .value = value};
    return list ? uci_add_list(ctx, &ptr) : uci_set(ctx, &ptr);
}

static int save_rule(struct uci_context *ctx, struct uci_package *package, struct json_object *rule)
{
    static const char * const keys[] = {"id", "name", "mode", "enabled", "user_mac", "user_name"};
    struct uci_section *section = NULL;
    struct json_object *times = urlfilter_get(rule, "time_rules");
    unsigned int i, j;
    if (uci_add_section(ctx, package, "rule", &section) != UCI_OK) return -1;
    for (i = 0; i < 6; i++) {
        struct json_object *value = urlfilter_get(rule, keys[i]);
        if (value && set_option(ctx, package, section, keys[i], json_object_get_string(value), 0)) return -1;
    }
    for (i = 0; i < 2; i++) {
        struct json_object *array = urlfilter_get(rule, i ? "urls" : "mac_list");
        for (j = 0; j < json_object_array_length(array); j++)
            if (set_option(ctx, package, section, i ? "url" : "mac_list",
                           json_object_get_string(json_object_array_get_idx(array, j)), 1)) return -1;
    }
    for (i = 0; i < json_object_array_length(times); i++) {
        struct json_object *time = json_object_array_get_idx(times, i), *days = urlfilter_get(time, "weekdays");
        unsigned int mask = 0;
        char value[48];
        for (j = 0; j < json_object_array_length(days); j++) mask |= 1U << json_object_get_int(json_object_array_get_idx(days, j));
        snprintf(value, sizeof(value), "%u,%s,%s", mask,
                 json_object_get_string(urlfilter_get(time, "start_time")), json_object_get_string(urlfilter_get(time, "end_time")));
        if (set_option(ctx, package, section, "time_rule", value, 1)) return -1;
    }
    return 0;
}

int urlfilter_config_save(struct json_object *config, char *error)
{
    struct uci_context *ctx = uci_alloc_context();
    struct uci_package *package = NULL;
    struct uci_section *global = NULL;
    struct uci_element *element, *next;
    struct json_object *rules = urlfilter_get(config, "rules");
    unsigned int i;
    int result = -1;
    if (!ctx || uci_load(ctx, "urlfilter", &package) != UCI_OK) goto done;
    uci_foreach_element_safe(&package->sections, next, element) {
        struct uci_section *section = uci_to_section(element);
        if (!strcmp(section->type, "global")) global = section;
        else if (!strcmp(section->type, "rule")) {
            struct uci_ptr ptr = {.p = package, .s = section};
            if (uci_delete(ctx, &ptr) != UCI_OK) goto done;
        }
    }
    if (!global && uci_add_section(ctx, package, "global", &global) != UCI_OK) goto done;
    if (set_option(ctx, package, global, "enabled", json_object_get_string(urlfilter_get(config, "enabled")), 0)) goto done;
    if (uci_lookup_option(ctx, global, "lan_ifname")) {
        struct uci_ptr ptr = {.p = package, .s = global, .option = "lan_ifname"};
        if (uci_delete(ctx, &ptr) != UCI_OK) goto done;
    }
    for (i = 0; i < json_object_array_length(rules); i++) if (save_rule(ctx, package, json_object_array_get_idx(rules, i))) goto done;
    if (uci_commit(ctx, &package, false) == UCI_OK) result = 0;
done:
    if (result) snprintf(error, URLFILTER_ERROR_LEN, "failed to commit urlfilter configuration");
    if (ctx) uci_free_context(ctx);
    return result;
}
