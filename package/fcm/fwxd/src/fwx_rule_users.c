// SPDX-License-Identifier: GPL-2.0-or-later
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "fwx.h"
#include "fwx_uci.h"
#include "fwx_rule_users.h"

static int rule_users_normalize_mac(const char *raw, char normalized[18])
{
    size_t i;

    if (!raw || strlen(raw) != 17)
        return -1;
    for (i = 0; i < 17; i++) {
        if (i % 3 == 2) {
            if (raw[i] != ':')
                return -1;
        } else if (!isxdigit((unsigned char)raw[i])) {
            return -1;
        }
        normalized[i] = (char)tolower((unsigned char)raw[i]);
    }
    normalized[17] = '\0';
    return 0;
}

int fwx_rule_users_matches_mac(struct json_object *rule, const char *target_mac)
{
    struct json_object *mode_obj = NULL, *list = NULL, *mac_obj = NULL;
    char normalized[18];
    size_t i;
    int mode = 1, matched = 0;

    if (!rule || !target_mac || !target_mac[0])
        return 0;
    if (json_object_object_get_ex(rule, "mode", &mode_obj))
        mode = json_object_get_int(mode_obj);
    json_object_object_get_ex(rule, "mac_list", &list);
    if (list && !json_object_is_type(list, json_type_array))
        return 0;
    if (mode == 1)
        return !list || json_object_array_length(list) == 0;
    if (mode != 2)
        return 0;
    if (list && json_object_array_length(list)) {
        for (i = 0; i < json_object_array_length(list); i++) {
            struct json_object *item = json_object_array_get_idx(list, i);
            if (!json_object_is_type(item, json_type_string) ||
                rule_users_normalize_mac(json_object_get_string(item), normalized) < 0)
                return 0;
            if (!strcasecmp(normalized, target_mac))
                matched = 1;
        }
        return matched;
    }
    json_object_object_get_ex(rule, "user_mac", &mac_obj);
    return json_object_is_type(mac_obj, json_type_string) &&
        rule_users_normalize_mac(json_object_get_string(mac_obj), normalized) == 0 &&
        !strcasecmp(normalized, target_mac);
}

struct json_object *fwx_rule_users_mac_array(struct uci_option *option)
{
    struct json_object *array = json_object_new_array();
    struct uci_element *element;

    if (option && option->type == UCI_TYPE_LIST) {
        uci_foreach_element(&option->v.list, element)
            json_object_array_add(array, json_object_new_string(element->name));
    } else if (option && option->type == UCI_TYPE_STRING && option->v.string[0]) {
        json_object_array_add(array, json_object_new_string(option->v.string));
    }
    return array;
}

const char *fwx_rule_users_prepare(struct uci_context *ctx, const char *config, int index,
                                         struct json_object *request)
{
    struct json_object *list = NULL, *mode_obj = NULL, *mac_obj = NULL;
    struct json_object *normalized = NULL;
    struct uci_ptr ptr = {0};
    char path[128], saved_mode[16] = {0}, saved_mac[32] = {0};
    char mac[18];
    int has_list = json_object_object_get_ex(request, "mac_list", &list);
    int mode = 1;
    size_t i, j;

    if (index >= 0) {
        snprintf(path, sizeof(path), "%s.@rule[%d].mac_list", config, index);
        if (uci_lookup_ptr(ctx, &ptr, path, true) == UCI_OK && ptr.o) {
            struct json_object *saved = fwx_rule_users_mac_array(ptr.o);
            int has_saved_list = json_object_array_length(saved) > 0;
            json_object_put(saved);
            if (has_saved_list && !has_list)
                return "Multi-user rules require mac_list when updating";
        }
        snprintf(path, sizeof(path), "%s.@rule[%d].mode", config, index);
        fwx_uci_get_value(ctx, path, saved_mode, sizeof(saved_mode));
        if (saved_mode[0])
            mode = atoi(saved_mode);
    }
    if (json_object_object_get_ex(request, "mode", &mode_obj))
        mode = json_object_get_int(mode_obj);
    if (mode != 1 && mode != 2)
        return "mode must be 1 or 2";
    if (has_list) {
        if (!list || !json_object_is_type(list, json_type_array))
            return "mac_list must be an array of MAC addresses";
        if (mode == 1 && json_object_array_length(list))
            return "All-user rules cannot have a non-empty mac_list";
        normalized = json_object_new_array();
        for (i = 0; i < json_object_array_length(list); i++) {
            struct json_object *item = json_object_array_get_idx(list, i);
            if (!json_object_is_type(item, json_type_string) ||
                rule_users_normalize_mac(json_object_get_string(item), mac) < 0) {
                json_object_put(normalized);
                return "mac_list contains an invalid MAC address";
            }
            for (j = 0; j < json_object_array_length(normalized); j++) {
                if (!strcmp(mac, json_object_get_string(json_object_array_get_idx(normalized, j))))
                    break;
            }
            if (j == json_object_array_length(normalized))
                json_object_array_add(normalized, json_object_new_string(mac));
        }
        json_object_object_add(request, "mac_list", normalized);
        list = normalized;
    }
    if (mode == 1 || (list && json_object_array_length(list)))
        return NULL;
    if (json_object_object_get_ex(request, "user_mac", &mac_obj)) {
        if (!json_object_is_type(mac_obj, json_type_string) ||
            rule_users_normalize_mac(json_object_get_string(mac_obj), mac) < 0)
            return "Single-user rules require a valid user_mac";
        json_object_object_add(request, "user_mac", json_object_new_string(mac));
    } else {
        if (has_list || index < 0)
            return "An empty mac_list requires user_mac in single-user mode";
        snprintf(path, sizeof(path), "%s.@rule[%d].user_mac", config, index);
        fwx_uci_get_value(ctx, path, saved_mac, sizeof(saved_mac));
        if (rule_users_normalize_mac(saved_mac, mac) < 0)
            return "Single-user rules require a valid user_mac";
    }
    return NULL;
}

int fwx_rule_users_save(struct uci_context *ctx, const char *config, int index,
                               struct json_object *request)
{
    struct json_object *list = NULL, *mode_obj = NULL, *mac_obj = NULL, *name_obj = NULL;
    char path[128], mode_text[16] = {0};
    size_t i;
    int mode;

    snprintf(path, sizeof(path), "%s.@rule[%d].mode", config, index);
    fwx_uci_get_value(ctx, path, mode_text, sizeof(mode_text));
    mode = mode_text[0] ? atoi(mode_text) : 1;
    if (json_object_object_get_ex(request, "mode", &mode_obj))
        mode = json_object_get_int(mode_obj);
    json_object_object_get_ex(request, "mac_list", &list);
    name_obj = json_object_object_get(request, "user_name");
    if (list || mode == 1) {
        snprintf(path, sizeof(path), "%s.@rule[%d].mac_list", config, index);
        fwx_uci_delete(ctx, path);
        for (i = 0; list && i < json_object_array_length(list); i++) {
            if (fwx_uci_add_list(ctx, path,
                (char *)json_object_get_string(json_object_array_get_idx(list, i))) != UCI_OK)
                return -1;
        }
    }
    if (mode == 1 || (list && json_object_array_length(list))) {
        snprintf(path, sizeof(path), "%s.@rule[%d].user_mac", config, index);
        fwx_uci_delete(ctx, path);
        snprintf(path, sizeof(path), "%s.@rule[%d].user_name", config, index);
        fwx_uci_delete(ctx, path);
        return 0;
    }
    if (json_object_object_get_ex(request, "user_mac", &mac_obj)) {
        snprintf(path, sizeof(path), "%s.@rule[%d].user_mac", config, index);
        if (fwx_uci_set_value(ctx, path, (char *)json_object_get_string(mac_obj)) != UCI_OK)
            return -1;
        snprintf(path, sizeof(path), "%s.@rule[%d].user_name", config, index);
        if (!name_obj)
            fwx_uci_delete(ctx, path);
    }
    if (name_obj) {
        snprintf(path, sizeof(path), "%s.@rule[%d].user_name", config, index);
        if (fwx_uci_set_value(ctx, path, (char *)json_object_get_string(name_obj)) != UCI_OK)
            return -1;
    }
    return 0;
}

struct json_object *fwx_rule_users_error(const char *message)
{
    struct json_object *response = fwx_gen_api_response_data(API_CODE_ERROR, NULL);

    json_object_object_add(response, "message", json_object_new_string(message));
    return response;
}

struct json_object *fwx_rule_users_load(struct uci_context *ctx, const char *config, int index)
{
    struct uci_ptr ptr = {0};
    char path[128];

    snprintf(path, sizeof(path), "%s.@rule[%d].mac_list", config, index);
    if (uci_lookup_ptr(ctx, &ptr, path, true) != UCI_OK)
        return json_object_new_array();
    return fwx_rule_users_mac_array(ptr.o);
}
