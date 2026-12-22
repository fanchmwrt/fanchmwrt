// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libubox/blobmsg_json.h>
#include <libubox/utils.h>
#include "urlfilter.h"

struct ubus_context *urlfilter_bus;
static const struct blobmsg_policy common_policy[] = {
    {.name = "api", .type = BLOBMSG_TYPE_STRING},
    {.name = "data", .type = BLOBMSG_TYPE_TABLE}
};

struct cloud_notice {
    struct list_head list;
    struct ubus_request request;
    struct uloop_timeout timeout;
    struct json_object *data;
    char api[64];
    int started;
};
static LIST_HEAD(notices);
static unsigned int notice_count;
static struct uloop_timeout notice_timer;

static void notice_free(struct cloud_notice *notice)
{
    uloop_timeout_cancel(&notice->timeout);
    list_del(&notice->list);
    json_object_put(notice->data);
    free(notice);
    notice_count--;
}
static void notice_complete(struct ubus_request *request, int status)
{
    struct cloud_notice *notice = container_of(request, struct cloud_notice, request);
    if (status) fprintf(stderr, "urlfilterd: cloud notification failed: %s\n", ubus_strerror(status));
    notice_free(notice);
}
static void notice_timeout(struct uloop_timeout *timeout)
{
    struct cloud_notice *notice = container_of(timeout, struct cloud_notice, timeout);
    ubus_abort_request(urlfilter_bus, &notice->request);
    notice_complete(&notice->request, UBUS_STATUS_TIMEOUT);
}
static void send_notices(struct uloop_timeout *timeout)
{
    struct cloud_notice *notice, *next;
    uint32_t id;
    int available = ubus_lookup_id(urlfilter_bus, "fwx_agent", &id) == 0;
    (void)timeout;
    list_for_each_entry_safe(notice, next, &notices, list) {
        struct blob_buf message = {0};
        struct json_object *input;
        int result;
        if (notice->started) continue;
        if (!available) { notice_free(notice); continue; }
        input = json_object_new_object();
        urlfilter_set_string(input, "api", notice->api);
        json_object_object_add(input, "data", json_object_get(notice->data));
        blob_buf_init(&message, 0);
        blobmsg_add_json_from_string(&message, json_object_to_json_string_ext(input, JSON_C_TO_STRING_PLAIN));
        result = ubus_invoke_async(urlfilter_bus, id, "forward", message.head, &notice->request);
        blob_buf_free(&message);
        json_object_put(input);
        if (result) { notice_free(notice); continue; }
        notice->started = 1;
        notice->request.complete_cb = notice_complete;
        notice->timeout.cb = notice_timeout;
        uloop_timeout_set(&notice->timeout, 2000);
        ubus_complete_request_async(urlfilter_bus, &notice->request);
    }
}
void urlfilter_cloud_notify(const char *api, struct json_object *data)
{
    struct cloud_notice *notice;
    if (notice_count >= 32) return;
    notice = calloc(1, sizeof(*notice));
    if (!notice) return;
    snprintf(notice->api, sizeof(notice->api), "%s", api);
    notice->data = json_object_get(data);
    list_add_tail(&notice->list, &notices);
    notice_count++;
    notice_timer.cb = send_notices;
    uloop_timeout_set(&notice_timer, 1);
}
void urlfilter_cloud_done(void)
{
    struct cloud_notice *notice, *next;
    uloop_timeout_cancel(&notice_timer);
    list_for_each_entry_safe(notice, next, &notices, list) {
        if (notice->started) ubus_abort_request(urlfilter_bus, &notice->request);
        notice_free(notice);
    }
}

static int handle_common(struct ubus_context *ctx, struct ubus_object *object,
                         struct ubus_request_data *request, const char *method, struct blob_attr *message)
{
    char *text = blobmsg_format_json(message, true);
    struct json_object *input = text ? json_tokener_parse(text) : NULL, *result, *notify = NULL;
    struct json_object *data = urlfilter_get(input, "data");
    const char *api = json_object_get_string(urlfilter_get(input, "api"));
    struct blob_buf reply = {0};
    int changed = 0;
    (void)object;
    (void)method;
    if (json_object_is_type(data, json_type_array) && !json_object_array_length(data)) {
        data = json_object_new_object();
        json_object_object_add(input, "data", data);
    }
    if (!api || (data && !json_object_is_type(data, json_type_object))) {
        if (input) json_object_put(input);
        free(text);
        return UBUS_STATUS_INVALID_ARGUMENT;
    }
    if (!data) {
        data = json_object_new_object();
        json_object_object_add(input, "data", data);
    }
    result = urlfilter_api(api, data, &changed, &notify);
    blob_buf_init(&reply, 0);
    blobmsg_add_json_from_string(&reply, json_object_to_json_string_ext(result, JSON_C_TO_STRING_PLAIN));
    ubus_send_reply(ctx, request, reply.head);
    blob_buf_free(&reply);
    if (changed && notify && !urlfilter_int(data, "no_forward", 0)) urlfilter_cloud_notify(api, notify);
    if (notify) json_object_put(notify);
    json_object_put(result);
    json_object_put(input);
    free(text);
    return 0;
}
static const struct ubus_method methods[] = { UBUS_METHOD("common", handle_common, common_policy) };
static struct ubus_object_type object_type = UBUS_OBJECT_TYPE("urlfilterd", methods);
static struct ubus_object object = {
    .name = "urlfilterd", .type = &object_type, .methods = methods, .n_methods = ARRAY_SIZE(methods)
};
static void connection_lost(struct ubus_context *ctx) { (void)ctx; uloop_end(); }
int urlfilter_ubus_init(void)
{
    urlfilter_bus = ubus_connect(NULL);
    if (!urlfilter_bus) return -1;
    urlfilter_bus->connection_lost = connection_lost;
    ubus_add_uloop(urlfilter_bus);
    return ubus_add_object(urlfilter_bus, &object);
}
