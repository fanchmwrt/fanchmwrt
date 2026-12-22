// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "urlfilter.h"

static struct json_object *response(int code, struct json_object *data, const char *message)
{
    struct json_object *result = json_object_new_object();
    urlfilter_set_int(result, "code", code);
    if (data) json_object_object_add(result, "data", data);
    if (message && message[0]) urlfilter_set_string(result, "message", message);
    return result;
}

static struct json_object *base_config(void)
{
    struct json_object *result = json_object_new_object();
    urlfilter_set_int(result, "enabled", urlfilter_int(urlfilter_config, "enabled", 0));
    urlfilter_export_interfaces(result);
    urlfilter_set_int(result, "max_rules", URLFILTER_MAX_RULES);
    urlfilter_set_int(result, "max_urls", URLFILTER_MAX_URLS);
    urlfilter_set_int(result, "max_url_length", URLFILTER_URL_LEN);
    return result;
}

static int find_rule(struct json_object *rules, int id)
{
    unsigned int i;
    for (i = 0; i < json_object_array_length(rules); i++)
        if (urlfilter_int(json_object_array_get_idx(rules, i), "id", 0) == id) return i;
    return -1;
}

static struct json_object *default_rule(int id)
{
    struct json_object *rule = json_object_new_object(), *times = json_object_new_array();
    struct json_object *time = json_object_new_object(), *days = json_object_new_array();
    int i;
    urlfilter_set_int(rule, "id", id);
    urlfilter_set_int(rule, "mode", 1);
    urlfilter_set_int(rule, "enabled", 1);
    json_object_object_add(rule, "mac_list", json_object_new_array());
    json_object_object_add(rule, "urls", json_object_new_array());
    for (i = 0; i < 7; i++) json_object_array_add(days, json_object_new_int(i));
    json_object_object_add(time, "weekdays", days);
    urlfilter_set_string(time, "start_time", "00:00");
    urlfilter_set_string(time, "end_time", "00:00");
    json_object_array_add(times, time);
    json_object_object_add(rule, "time_rules", times);
    return rule;
}

static struct json_object *rules_summary(void)
{
    struct json_object *data = json_object_new_object(), *list = json_object_new_array();
    struct json_object *rules = urlfilter_get(urlfilter_config, "rules");
    unsigned int i;
    for (i = 0; i < json_object_array_length(rules); i++) {
        struct json_object *rule = json_object_array_get_idx(rules, i), *item = urlfilter_clone(rule);
        urlfilter_set_int(item, "url_count", json_object_array_length(urlfilter_get(rule, "urls")));
        urlfilter_set_int(item, "active", urlfilter_int(urlfilter_config, "enabled", 0) && urlfilter_rule_active(rule));
        json_object_object_del(item, "urls");
        json_object_array_add(list, item);
    }
    json_object_object_add(data, "list", list);
    return data;
}

static int edit_rule(struct json_object *config, const char *api, struct json_object *data,
                     struct json_object **notify, char *error)
{
    static const char * const keys[] = {"name", "mode", "enabled", "mac_list", "user_mac", "user_name", "urls", "time_rules"};
    struct json_object *rules = urlfilter_get(config, "rules"), *rule;
    int add = !strcmp(api, "add_url_filter_rule"), id = urlfilter_int(data, "id", 0), index;
    unsigned int i;
    if (add) {
        if (json_object_array_length(rules) >= URLFILTER_MAX_RULES) {
            snprintf(error, URLFILTER_ERROR_LEN, "at most 32 rules are supported");
            return -1;
        }
        for (id = 1; find_rule(rules, id) >= 0; id++) { }
        rule = default_rule(id);
        json_object_array_add(rules, rule);
    } else {
        index = find_rule(rules, id);
        if (index < 0) { snprintf(error, URLFILTER_ERROR_LEN, "rule not found"); return -1; }
        if (!strcmp(api, "delete_url_filter_rule")) {
            json_object_array_del_idx(rules, index, 1);
            *notify = json_object_new_object();
            urlfilter_set_int(*notify, "id", id);
            return 0;
        }
        rule = json_object_array_get_idx(rules, index);
        if (json_object_array_length(urlfilter_get(rule, "mac_list")) && !urlfilter_get(data, "mac_list")) {
            snprintf(error, URLFILTER_ERROR_LEN, "Multi-user rules require mac_list when updating");
            return -1;
        }
    }
    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        struct json_object *value = NULL;
        if (json_object_object_get_ex(data, keys[i], &value)) json_object_object_add(rule, keys[i], json_object_get(value));
    }
    if (urlfilter_rule_validate(rule, error)) return -1;
    *notify = urlfilter_clone(rule);
    return 0;
}

static struct json_object *mutate_config(const char *api, struct json_object *data, int *changed,
                                        struct json_object **notify)
{
    struct json_object *next = urlfilter_clone(urlfilter_config), *result;
    char error[URLFILTER_ERROR_LEN] = "invalid configuration";
    int status;
    if (!next) return response(4000, NULL, "cannot clone configuration");
    if (!strcmp(api, "set_url_filter_config")) {
        struct json_object *value = NULL;
        if (json_object_object_get_ex(data, "enabled", &value)) json_object_object_add(next, "enabled", json_object_get(value));
        status = 0;
    } else status = edit_rule(next, api, data, notify, error);
    if (status || urlfilter_config_validate(next, error) || urlfilter_config_save(next, error)) {
        json_object_put(next);
        if (*notify) { json_object_put(*notify); *notify = NULL; }
        return response(4000, NULL, error);
    }
    json_object_put(urlfilter_config);
    urlfilter_config = next;
    *changed = 1;
    urlfilter_apply(0);
    if (!*notify) *notify = base_config();
    result = json_object_new_object();
    urlfilter_set_int(result, "saved", 1);
    urlfilter_set_int(result, "applied", urlfilter_applied);
    if (urlfilter_get(*notify, "id")) urlfilter_set_int(result, "id", urlfilter_int(*notify, "id", 0));
    return response(2000, result, urlfilter_error);
}

struct json_object *urlfilter_api(const char *api, struct json_object *data, int *changed, struct json_object **notify)
{
    struct json_object *result, *rules;
    int index;
    *changed = 0;
    *notify = NULL;
    if (!strcmp(api, "get_url_filter_status") || !strcmp(api, "get_service_status")) return response(2000, urlfilter_status(), NULL);
    if (!strcmp(api, "get_url_filter_users")) return response(2000, urlfilter_users(), NULL);
    if (!strcmp(api, "reload_url_filter")) {
        char error[URLFILTER_ERROR_LEN] = "invalid configuration";
        result = urlfilter_config_load(error);
        if (!result) return response(4000, NULL, error);
        if (urlfilter_config) json_object_put(urlfilter_config);
        urlfilter_config = result;
        urlfilter_apply(1);
        return response(2000, urlfilter_status(), urlfilter_error);
    }
    if (!urlfilter_config) return response(4000, NULL, "urlfilter configuration is not loaded; fix UCI and reload");
    if (!strcmp(api, "get_url_filter_config")) return response(2000, base_config(), NULL);
    if (!strcmp(api, "get_url_filter_rules")) return response(2000, rules_summary(), NULL);
    if (!strcmp(api, "get_url_filter_rule")) {
        rules = urlfilter_get(urlfilter_config, "rules");
        index = find_rule(rules, urlfilter_int(data, "id", 0));
        if (index < 0) return response(4000, NULL, "rule not found");
        result = json_object_new_object();
        json_object_object_add(result, "rule", urlfilter_clone(json_object_array_get_idx(rules, index)));
        return response(2000, result, NULL);
    }
    if (!strcmp(api, "set_url_filter_config") || !strcmp(api, "add_url_filter_rule") ||
        !strcmp(api, "update_url_filter_rule") || !strcmp(api, "delete_url_filter_rule"))
        return mutate_config(api, data, changed, notify);
    return response(4000, NULL, "unknown URL filter API");
}
