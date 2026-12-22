// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef FWXD_DHCP_H
#define FWXD_DHCP_H

#include <json-c/json.h>

struct json_object *fwx_api_get_dhcp_config(struct json_object *req);
struct json_object *fwx_api_set_dhcp_service(struct json_object *req);
struct json_object *fwx_api_set_dhcp_host(struct json_object *req);
struct json_object *fwx_api_get_dhcp_leases(struct json_object *req);

#endif
