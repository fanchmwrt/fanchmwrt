
// SPDX-License-Identifier: GPL-2.0-or-later
/* 
 * Copyright(c) 2026 destan19(TT) <www.fanchmwrt.com>  
*/
#include <unistd.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <libubox/uloop.h>
#include <libubox/utils.h>
#include <libubus.h>
#include <time.h>
#include <signal.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <json-c/json.h>
#include <uci.h>
#include "fwx.h"
#include "fwx_user.h"
#include "fwx_netlink.h"
#include "fwx_ubus.h"
#include "fwx_config.h"
#include "fwx_utils.h"
#include "fwx_uci.h"
#include "fwx_system.h"
#include "check_main.h"

#define MAX_LAN_INTERFACES 16
struct lan_list {
    char names[MAX_LAN_INTERFACES][IFNAMSIZ];
    unsigned int count;
    int explicit_list;
    int replace_list;
};

static int add_lan(struct lan_list *list, const char *name)
{
    unsigned int i;
    if (!name || !name[0] || strlen(name) >= IFNAMSIZ || !strcmp(name, "lo") ||
        !strcmp(name, ".") || !strcmp(name, "..") ||
        strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:-") != strlen(name))
        return -1;
    for (i = 0; i < list->count; i++)
        if (!strcmp(list->names[i], name))
            return 0;
    if (list->count == MAX_LAN_INTERFACES)
        return -1;
    strcpy(list->names[list->count++], name);
    return 0;
}

static void load_lans(struct uci_context *ctx, struct lan_list *list)
{
    struct uci_package *pkg = NULL;
    struct uci_section *global;
    struct uci_option *option;
    struct uci_element *entry;

    memset(list, 0, sizeof(*list));
    if (uci_load(ctx, "fwx", &pkg) == UCI_OK) {
        global = uci_lookup_section(ctx, pkg, "global");
        if (global) {
            option = uci_lookup_option(ctx, global, "lan_ifname_list");
            if (option && option->type == UCI_TYPE_LIST) {
                uci_foreach_element(&option->v.list, entry)
                    add_lan(list, entry->name);
            }
            list->explicit_list = list->count > 0;
            if (!list->count)
                add_lan(list, uci_lookup_option_string(ctx, global, "lan_ifname"));
        }
        uci_unload(ctx, pkg);
    }
    if (!list->count)
        add_lan(list, "br-lan");
}

static int parse_lans(struct json_object *fwx, struct lan_list *list)
{
    struct json_object *array = NULL;
    unsigned int i, count = 1;
    int has_list = json_object_object_get_ex(fwx, "lan_ifname_list", &array);

    if (has_list) {
        if (!json_object_is_type(array, json_type_array) || !json_object_array_length(array))
            return -1;
        count = json_object_array_length(array);
    } else if (list->explicit_list) {
        return 0;
    }

    list->count = 0;
    list->explicit_list = has_list;
    list->replace_list = has_list;
    for (i = 0; i < count; i++) {
        struct json_object *item = has_list ? json_object_array_get_idx(array, i) :
            json_object_object_get(fwx, "lan_ifname");
        if (!json_object_is_type(item, json_type_string) ||
            strlen(json_object_get_string(item)) != (size_t)json_object_get_string_len(item) ||
            add_lan(list, json_object_get_string(item)))
            return -1;
    }
    return 0;
}

static void export_lans(struct json_object *fwx, const struct lan_list *list)
{
    struct json_object *array = json_object_new_array();
    unsigned int i;
    for (i = 0; i < list->count; i++)
        json_object_array_add(array, json_object_new_string(list->names[i]));
    json_object_object_add(fwx, "lan_ifname", json_object_new_string(list->names[0]));
    json_object_object_add(fwx, "lan_ifname_list", array);
}

int fwx_get_dns_filter(struct uci_context *ctx)
{
    char value[8] = {0};

    if (fwx_uci_get_value(ctx, "fwx.global.dns_filter", value, sizeof(value)) != 0)
        return 1;
    return strcmp(value, "0") != 0;
}

static int save_system_options(struct uci_context *ctx, const struct lan_list *list,
                               int tcp_rst, int dns_filter, int theme_mode, const char *domain, int interval)
{
    struct uci_package *pkg = NULL;
    struct uci_section *global;
    struct uci_option *option;
    char seconds[16];
    unsigned int i;
    const char *keys[] = { "lan_ifname", "tcp_rst", "dns_filter", "theme_mode", "internet_check_domain", "internet_check_interval" };
    const char *values[] = { list->names[0], tcp_rst < 0 ? NULL : (tcp_rst ? "1" : "0"),
                             dns_filter < 0 ? NULL : (dns_filter ? "1" : "0"),
                             theme_mode < 0 ? NULL : (theme_mode ? "1" : "0"),
                             domain, interval ? seconds : NULL };

    snprintf(seconds, sizeof(seconds), "%d", interval);
    if (uci_load(ctx, "fwx", &pkg) != UCI_OK || !(global = uci_lookup_section(ctx, pkg, "global")))
        return -1;
    for (i = 0; i < ARRAY_SIZE(keys); i++) {
        struct uci_ptr ptr = { .p = pkg, .s = global, .option = keys[i], .value = values[i] };
        if (values[i] && uci_set(ctx, &ptr) != UCI_OK)
            return -1;
    }
    if (list->replace_list) {
        option = uci_lookup_option(ctx, global, "lan_ifname_list");
        if (option) {
            struct uci_ptr ptr = { .p = pkg, .s = global, .o = option };
            if (uci_delete(ctx, &ptr) != UCI_OK)
                return -1;
        }
        for (i = 0; i < list->count; i++) {
            struct uci_ptr ptr = { .p = pkg, .s = global, .option = "lan_ifname_list", .value = list->names[i] };
            if (uci_add_list(ctx, &ptr) != UCI_OK)
                return -1;
        }
    }
    return uci_commit(ctx, &pkg, false) == UCI_OK ? 0 : -1;
}

static void update_legacy_address(const char *name)
{
    struct ifaddrs *all, *ifa;
    uint32_t ip = 0, mask = 0;

    if (getifaddrs(&all))
        return;
    for (ifa = all; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || !ifa->ifa_netmask || ifa->ifa_addr->sa_family != AF_INET ||
            strcmp(ifa->ifa_name, name))
            continue;
        ip = ((struct sockaddr_in *)ifa->ifa_addr)->sin_addr.s_addr;
        mask = ((struct sockaddr_in *)ifa->ifa_netmask)->sin_addr.s_addr;
        break;
    }
    freeifaddrs(all);
    update_fwx_proc_u32_value("lan_ip", ip);
    update_fwx_proc_u32_value("lan_mask", mask);
}

static void apply_lans(const struct lan_list *list, int force)
{
    char value[MAX_LAN_INTERFACES * IFNAMSIZ] = {0};
    char previous[sizeof(value) + 1];
    const char *path = "/proc/sys/fwx/lan_ifname_list";
    unsigned int i, count = list->count;
    int fd;

    if (access(path, F_OK) && errno == ENOENT) {
        path = "/proc/sys/fwx/lan_ifname";
        if (force && count > 1)
            LOG_WARN("Legacy FWX kernel, applying only %s\n", list->names[0]);
        count = 1;
    }
    for (i = 0; i < count; i++) {
        if (i)
            strcat(value, ",");
        strcat(value, list->names[i]);
    }
    update_legacy_address(list->names[0]);
    if (!force && af_read_file_value(path, previous, sizeof(previous)) == 0 && !strcmp(previous, value))
        return;
    fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0 || write(fd, value, strlen(value)) != (ssize_t)strlen(value))
        LOG_ERROR("Failed to update %s: %s\n", path, strerror(errno));
    if (fd >= 0)
        close(fd);
}

void sync_lan_interfaces(int initial)
{
    struct uci_context *ctx = uci_alloc_context();
    struct lan_list list;

    if (!ctx)
        return;
    load_lans(ctx, &list);
    uci_free_context(ctx);
    apply_lans(&list, initial);
}

struct json_object *fwx_api_get_system_info(struct json_object *req_obj) {
    struct json_object *data_obj = json_object_new_object();
    struct json_object *fwx_obj = json_object_new_object();
    struct uci_context *uci_ctx = uci_alloc_context();
    if (!uci_ctx) {
        LOG_ERROR("Failed to allocate UCI context\n");
        json_object_put(fwx_obj);
        json_object_put(data_obj);
        return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    }
    
    struct lan_list list;
    int ret;
    load_lans(uci_ctx, &list);

    int tcp_rst = fwx_uci_get_int_value(uci_ctx, "fwx.global.tcp_rst");
    if (tcp_rst != 0 && tcp_rst != 1) {
        tcp_rst = 1;
    }
    
    char theme_mode_str[8] = {0};
    int theme_mode = 0; // 默认值为0（light）
    ret = fwx_uci_get_value(uci_ctx, "fwx.global.theme_mode", theme_mode_str, sizeof(theme_mode_str) - 1);
    if (ret == 0) {
        theme_mode = atoi(theme_mode_str);
    }
    char internet_check_domain[512] = {0};
    fwx_uci_get_value(uci_ctx, "fwx.global.internet_check_domain", internet_check_domain,
                      sizeof(internet_check_domain));
    if (!fwx_valid_internet_check_domain(internet_check_domain))
        strcpy(internet_check_domain, DEFAULT_INTERNET_CHECK_DOMAIN);
    
    export_lans(fwx_obj, &list);
    json_object_object_add(fwx_obj, "tcp_rst", json_object_new_int(tcp_rst));
    json_object_object_add(fwx_obj, "dns_filter", json_object_new_int(fwx_get_dns_filter(uci_ctx)));
    json_object_object_add(fwx_obj, "theme_mode", json_object_new_int(theme_mode));
    json_object_object_add(fwx_obj, "internet_check_domain", json_object_new_string(internet_check_domain));
    json_object_object_add(fwx_obj, "internet_check_interval",
                           json_object_new_int(fwx_get_internet_check_interval()));
    json_object_object_add(data_obj, "fwx", fwx_obj);
    uci_free_context(uci_ctx);
    
    return fwx_gen_api_response_data(API_CODE_SUCCESS, data_obj);
}

struct json_object *fwx_api_set_system_info(struct json_object *req_obj) {
    if (!req_obj) {
        return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    }
    
    struct json_object *fwx_obj = json_object_object_get(req_obj, "fwx");
    if (!json_object_is_type(fwx_obj, json_type_object)) {
        LOG_ERROR("Missing fwx parameter\n");
        return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    }
    
    struct lan_list list;
    struct json_object *tcp_rst_obj = json_object_object_get(fwx_obj, "tcp_rst");
    int tcp_rst = 1;
    if (tcp_rst_obj) {
        tcp_rst = json_object_get_int(tcp_rst_obj);
        if (tcp_rst != 0 && tcp_rst != 1) {
            LOG_ERROR("Invalid tcp_rst value, must be 0 or 1\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
    }
    
    struct json_object *dns_filter_obj = NULL;
    int dns_filter = -1;
    if (json_object_object_get_ex(fwx_obj, "dns_filter", &dns_filter_obj)) {
        const char *value = json_object_get_string(dns_filter_obj);
        if (!value || (strcmp(value, "0") && strcmp(value, "1"))) {
            LOG_ERROR("Invalid dns_filter value, must be 0 or 1\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
        dns_filter = value[0] == '1';
    }

    struct json_object *theme_mode_obj = json_object_object_get(fwx_obj, "theme_mode");
    int theme_mode = 0; // 默认值为0（light）
    if (theme_mode_obj) {
        if (json_object_get_type(theme_mode_obj) == json_type_int) {
            theme_mode = json_object_get_int(theme_mode_obj);
        } else if (json_object_get_type(theme_mode_obj) == json_type_string) {
            theme_mode = atoi(json_object_get_string(theme_mode_obj));
        }
        // 验证值只能是0或1
        if (theme_mode != 0 && theme_mode != 1) {
            LOG_ERROR("Invalid theme_mode value, must be 0 or 1\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
    }

    struct json_object *domain_obj = json_object_object_get(fwx_obj, "internet_check_domain");
    const char *internet_check_domain = NULL;
    if (domain_obj) {
        if (json_object_get_type(domain_obj) != json_type_string) {
            LOG_ERROR("Invalid internet_check_domain type\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
        internet_check_domain = json_object_get_string(domain_obj);
        if (!internet_check_domain || !internet_check_domain[0])
            internet_check_domain = DEFAULT_INTERNET_CHECK_DOMAIN;
        if (!fwx_valid_internet_check_domain(internet_check_domain)) {
            LOG_ERROR("Invalid internet_check_domain value\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
    }

    struct json_object *interval_obj = json_object_object_get(fwx_obj, "internet_check_interval");
    int internet_check_interval = 0;
    if (interval_obj) {
        if (json_object_get_type(interval_obj) != json_type_int &&
            json_object_get_type(interval_obj) != json_type_string) {
            LOG_ERROR("Invalid internet_check_interval type\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
        internet_check_interval = fwx_parse_internet_check_interval(json_object_get_string(interval_obj));
        if (!internet_check_interval) {
            LOG_ERROR("Invalid internet_check_interval value\n");
            return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
        }
    }
    
    struct uci_context *uci_ctx = uci_alloc_context();
    if (!uci_ctx) {
        LOG_ERROR("Failed to allocate UCI context\n");
        return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    }
    
    load_lans(uci_ctx, &list);
    if (parse_lans(fwx_obj, &list) ||
        save_system_options(uci_ctx, &list, tcp_rst_obj ? tcp_rst : -1, dns_filter, theme_mode_obj ? theme_mode : -1,
                            internet_check_domain, internet_check_interval)) {
        uci_free_context(uci_ctx);
        return fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    }
    uci_free_context(uci_ctx);
    apply_lans(&list, 1);
    if (tcp_rst_obj)
        update_fwx_proc_u32_value("tcp_rst", tcp_rst);
    if (dns_filter >= 0)
        update_fwx_proc_u32_value("dns_filter", dns_filter);
    /* Forward the effective selection even when a legacy client sent only one name. */
    if (list.explicit_list)
        export_lans(fwx_obj, &list);
    return fwx_gen_api_response_data(API_CODE_SUCCESS, NULL);
}
