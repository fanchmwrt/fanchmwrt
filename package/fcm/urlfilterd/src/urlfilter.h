// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef URLFILTER_H
#define URLFILTER_H
#include <json-c/json.h>
#include <libubus.h>
#include <libubox/uloop.h>
#include <urlfilter_proto.h>
#define URLFILTER_MAX_TIMES 16
#define URLFILTER_ERROR_LEN 192
extern struct json_object *urlfilter_config;
extern struct ubus_context *urlfilter_bus;
extern char urlfilter_error[URLFILTER_ERROR_LEN];
extern int urlfilter_applied;
extern int urlfilter_log_level;
struct json_object *urlfilter_clone(struct json_object *object);
struct json_object *urlfilter_get(struct json_object *object, const char *name);
int urlfilter_int(struct json_object *object, const char *name, int fallback);
void urlfilter_set_int(struct json_object *object, const char *name, int value);
void urlfilter_set_string(struct json_object *object, const char *name, const char *value);
int urlfilter_mac(const char *value, char output[18]);
int urlfilter_time(const char *value);
int urlfilter_rule_validate(struct json_object *rule, char *error);
int urlfilter_config_validate(struct json_object *config, char *error);
struct json_object *urlfilter_config_load(char *error);
int urlfilter_config_save(struct json_object *config, char *error);
int urlfilter_rule_active(struct json_object *rule);
int urlfilter_apply(int force);
void urlfilter_disable(void);
void urlfilter_export_interfaces(struct json_object *result);
struct json_object *urlfilter_status(void);
struct json_object *urlfilter_users(void);
struct json_object *urlfilter_api(const char *api, struct json_object *data, int *changed, struct json_object **notify);
void urlfilter_cloud_notify(const char *api, struct json_object *data);
void urlfilter_cloud_done(void);
int urlfilter_ubus_init(void);
#endif
