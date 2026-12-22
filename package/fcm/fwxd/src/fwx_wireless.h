// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright(c) 2026 destan19(TT) <www.fanchmwrt.com>
*/
#ifndef __FWX_WIRELESS_H__
#define __FWX_WIRELESS_H__

#include <json-c/json.h>

struct json_object *fwx_api_get_wireless_interface_list(struct json_object *req);
struct json_object *fwx_api_get_wireless_interface_info(struct json_object *req);
struct json_object *fwx_api_add_wireless_interface(struct json_object *req);
struct json_object *fwx_api_mod_wireless_interface(struct json_object *req);
struct json_object *fwx_api_del_wireless_interface(struct json_object *req);
struct json_object *fwx_api_get_wireless_radio_list(struct json_object *req);
struct json_object *fwx_api_mod_wireless_radio(struct json_object *req);
struct json_object *fwx_api_get_wireless_acl_list(struct json_object *req);
struct json_object *fwx_api_add_wireless_acl(struct json_object *req);
struct json_object *fwx_api_mod_wireless_acl(struct json_object *req);
struct json_object *fwx_api_del_wireless_acl(struct json_object *req);

#endif
