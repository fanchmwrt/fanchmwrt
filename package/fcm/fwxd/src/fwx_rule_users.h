// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef __FWX_RULE_USERS_H__
#define __FWX_RULE_USERS_H__

#include <uci.h>
#include <json-c/json.h>

int fwx_rule_users_matches_mac(struct json_object *rule, const char *target_mac);
struct json_object *fwx_rule_users_mac_array(struct uci_option *option);
struct json_object *fwx_rule_users_load(struct uci_context *ctx, const char *config, int index);
const char *fwx_rule_users_prepare(struct uci_context *ctx, const char *config, int index,
                                 struct json_object *request);
int fwx_rule_users_save(struct uci_context *ctx, const char *config, int index,
                       struct json_object *request);
struct json_object *fwx_rule_users_error(const char *message);

#endif
