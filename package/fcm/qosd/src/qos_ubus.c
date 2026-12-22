#include <stdio.h>
#include <string.h>
#include <libubox/blobmsg.h>
#include <libubox/blobmsg_json.h>
#include <libubox/uloop.h>
#include <libubox/utils.h>
#include <libubus.h>
#include "qos.h"

enum {
	COMMON_API,
	COMMON_DATA,
	__COMMON_MAX
};

enum {
	VALUE_ID,
	VALUE_MAC,
	VALUE_ENABLED,
	__VALUE_MAX
};

static const struct blobmsg_policy common_policy[__COMMON_MAX] = {
	[COMMON_API] = { .name = "api", .type = BLOBMSG_TYPE_STRING },
	[COMMON_DATA] = { .name = "data", .type = BLOBMSG_TYPE_TABLE },
};

static const struct blobmsg_policy value_policy[__VALUE_MAX] = {
	[VALUE_ID] = { .name = "id", .type = BLOBMSG_TYPE_STRING },
	[VALUE_MAC] = { .name = "mac", .type = BLOBMSG_TYPE_STRING },
	[VALUE_ENABLED] = { .name = "enabled", .type = BLOBMSG_TYPE_INT32 },
};

static struct ubus_context *g_ubus_ctx;
static struct blob_buf g_reply;

static int apply_after_save(struct blob_buf *buf, char *error, int error_len)
{
	char apply_error[QOS_ERROR_LEN] = {0};

	blobmsg_add_u32(buf, "saved", 1);
	if (qos_reconcile(apply_error, sizeof(apply_error)) == 0) {
		blobmsg_add_u32(buf, "applied", 1);
		return 0;
	}
	blobmsg_add_u32(buf, "applied", 0);
	snprintf(error, error_len, "%s", apply_error[0] ? apply_error : "apply failed");
	return -1;
}

static int handle_get_status(struct blob_buf *buf, char *error, int error_len)
{
	struct qos_config config;
	struct qos_runtime_status status;

	if (qos_config_load(&config, error, error_len) != 0)
		return -1;
	qos_get_runtime_status(&status);
	blobmsg_add_u32(buf, "enabled", config.enabled);
	blobmsg_add_u32(buf, "applied", status.applied);
	blobmsg_add_u32(buf, "client_data_stale", status.client_data_stale);
	blobmsg_add_u64(buf, "client_updated_at", (uint64_t)status.client_updated_at);
	blobmsg_add_string(buf, "wan_ifname", status.wan_ifname);
	blobmsg_add_string(buf, "lan_ifname", status.lan_ifname);
	blobmsg_add_string(buf, "message", status.message);
	return 0;
}

static int handle_set_enabled(struct blob_attr **values, struct blob_buf *buf,
			      char *error, int error_len)
{
	int enabled;

	if (!values[VALUE_ENABLED]) {
		snprintf(error, error_len, "missing enabled");
		return -1;
	}
	enabled = (int)blobmsg_get_u32(values[VALUE_ENABLED]);
	if (qos_config_set_enabled(enabled, error, error_len) != 0)
		return -1;
	blobmsg_add_u32(buf, "enabled", enabled);
	return apply_after_save(buf, error, error_len);
}

static int handle_get_user(struct blob_attr **values, struct blob_buf *buf,
			   char *error, int error_len)
{
	struct qos_user user;

	if (!values[VALUE_MAC]) {
		snprintf(error, error_len, "missing mac");
		return -1;
	}
	if (qos_config_get_user(blobmsg_get_string(values[VALUE_MAC]), &user,
				error, error_len) != 0)
		return -1;
	qos_user_add_blob(buf, &user);
	return 0;
}

static int handle_set_user(struct blob_attr *data, struct blob_buf *buf,
			   char *error, int error_len)
{
	struct qos_user user;
	void *item;

	if (qos_config_set_user(data, &user, error, error_len) != 0)
		return -1;
	item = blobmsg_open_table(buf, "user");
	qos_user_add_blob(buf, &user);
	blobmsg_close_table(buf, item);
	return apply_after_save(buf, error, error_len);
}

static int handle_rule_write(const char *api, struct blob_attr *data,
			     struct blob_attr **values, struct blob_buf *buf,
			     char *error, int error_len)
{
	struct qos_rule rule;
	void *item;
	int ret;

	if (!strcmp(api, "delete_qos_rule")) {
		if (!values[VALUE_ID]) {
			snprintf(error, error_len, "missing rule id");
			return -1;
		}
		ret = qos_config_delete_rule(blobmsg_get_string(values[VALUE_ID]),
					     error, error_len);
		if (ret != 0)
			return -1;
		return apply_after_save(buf, error, error_len);
	}
	ret = !strcmp(api, "add_qos_rule") ?
		qos_config_add_rule(data, &rule, error, error_len) :
		qos_config_update_rule(data, &rule, error, error_len);
	if (ret != 0)
		return -1;
	item = blobmsg_open_table(buf, "rule");
	qos_rule_add_blob(buf, &rule);
	blobmsg_close_table(buf, item);
	return apply_after_save(buf, error, error_len);
}

static int qos_common_handler(struct ubus_context *ctx,
			      struct ubus_object *object,
			      struct ubus_request_data *request,
			      const char *method, struct blob_attr *message)
{
	struct blob_attr *common[__COMMON_MAX];
	struct blob_attr *values[__VALUE_MAX] = {0};
	struct blob_attr *data = NULL;
	const char *api = NULL;
	char error[QOS_ERROR_LEN] = {0};
	void *data_reply;
	int ret = -1;

	(void)object;
	(void)method;
	blobmsg_parse(common_policy, __COMMON_MAX, common,
		      blob_data(message), blob_len(message));
	if (common[COMMON_API])
		api = blobmsg_get_string(common[COMMON_API]);
	data = common[COMMON_DATA];
	if (data)
		blobmsg_parse(value_policy, __VALUE_MAX, values,
			      blobmsg_data(data), blobmsg_len(data));
	blob_buf_init(&g_reply, 0);
	data_reply = blobmsg_open_table(&g_reply, "data");
	if (!api)
		snprintf(error, sizeof(error), "missing api");
	else if (!strcmp(api, "get_qos_status"))
		ret = handle_get_status(&g_reply, error, sizeof(error));
	else if (!strcmp(api, "set_qos_enabled"))
		ret = handle_set_enabled(values, &g_reply, error, sizeof(error));
	else if (!strcmp(api, "get_qos_user_limit"))
		ret = handle_get_user(values, &g_reply, error, sizeof(error));
	else if (!strcmp(api, "set_qos_user_limit"))
		ret = handle_set_user(data, &g_reply, error, sizeof(error));
	else if (!strcmp(api, "get_qos_rules"))
		ret = qos_config_get_rules(&g_reply, error, sizeof(error));
	else if (!strcmp(api, "add_qos_rule") ||
		 !strcmp(api, "update_qos_rule") ||
		 !strcmp(api, "delete_qos_rule"))
		ret = handle_rule_write(api, data, values, &g_reply,
					error, sizeof(error));
	else
		snprintf(error, sizeof(error), "unsupported api");
	if (ret != 0 && error[0])
		blobmsg_add_string(&g_reply, "message", error);
	blobmsg_close_table(&g_reply, data_reply);
	blobmsg_add_u32(&g_reply, "code", ret == 0 ? 2000 : 4000);
	ubus_send_reply(ctx, request, g_reply.head);
	return 0;
}

static const struct ubus_method qos_methods[] = {
	UBUS_METHOD("common", qos_common_handler, common_policy),
};

static struct ubus_object_type qos_object_type =
	UBUS_OBJECT_TYPE("qosd", qos_methods);

static struct ubus_object qos_object = {
	.name = "qosd",
	.type = &qos_object_type,
	.methods = qos_methods,
	.n_methods = ARRAY_SIZE(qos_methods),
};

int qos_ubus_init(void)
{
	g_ubus_ctx = ubus_connect(NULL);
	if (!g_ubus_ctx)
		return -1;
	ubus_add_uloop(g_ubus_ctx);
	if (ubus_add_object(g_ubus_ctx, &qos_object) != 0) {
		ubus_free(g_ubus_ctx);
		g_ubus_ctx = NULL;
		return -1;
	}
	return 0;
}

void qos_ubus_done(void)
{
	if (!g_ubus_ctx)
		return;
	ubus_remove_object(g_ubus_ctx, &qos_object);
	ubus_free(g_ubus_ctx);
	g_ubus_ctx = NULL;
	blob_buf_free(&g_reply);
}
