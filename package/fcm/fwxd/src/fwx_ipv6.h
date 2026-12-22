// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef FWXD_IPV6_H
#define FWXD_IPV6_H

#include <json-c/json.h>

struct json_object *fwx_api_get_ipv6_config(struct json_object *req);
struct json_object *fwx_api_set_ipv6_config(struct json_object *req);

#endif
