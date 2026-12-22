#ifndef FWX_QOS_H
#define FWX_QOS_H

#include <stdint.h>
#include <libubox/blob.h>
#include <libubox/blobmsg.h>
#include <libubox/blobmsg_json.h>

#define QOS_CONFIG "fwx_qos"
#define FWX_CLIENT_LIST_FILE "/tmp/dev_list"
#define QOS_MAX_USERS 256
#define QOS_MAX_RULES 128
#define QOS_MAX_RANGES 16
#define QOS_MAX_RATE_KBYTES 5242880
#define QOS_ID_LEN 17
#define QOS_NAME_LEN 64
#define QOS_MAC_LEN 18
#define QOS_IP_LEN 16
#define QOS_RANGE_LEN 40
#define QOS_ERROR_LEN 192

struct qos_range {
	char text[QOS_RANGE_LEN];
	uint32_t start;
	uint32_t end;
};

struct qos_user {
	char id[QOS_ID_LEN];
	char mac[QOS_MAC_LEN];
	char ip[QOS_IP_LEN];
	int class_id;
	int upload_kbps;
	int download_kbps;
	int online;
};

struct qos_rule {
	char id[QOS_ID_LEN];
	char name[QOS_NAME_LEN];
	int enabled;
	int class_id;
	int upload_kbps;
	int download_kbps;
	unsigned int weekdays;
	int start_minute;
	int end_minute;
	struct qos_range ranges[QOS_MAX_RANGES];
	int range_count;
};

struct qos_config {
	int enabled;
	struct qos_user users[QOS_MAX_USERS];
	int user_count;
	struct qos_rule rules[QOS_MAX_RULES];
	int rule_count;
};

struct qos_runtime_status {
	int applied;
	int client_data_stale;
	long long client_updated_at;
	char wan_ifname[32];
	char lan_ifname[32];
	char message[QOS_ERROR_LEN];
};

int qos_config_load(struct qos_config *config, char *error, int error_len);
int qos_config_set_enabled(int enabled, char *error, int error_len);
int qos_config_get_user(const char *mac, struct qos_user *user,
			char *error, int error_len);
int qos_config_set_user(struct blob_attr *data, struct qos_user *user,
			char *error, int error_len);
int qos_config_get_rules(struct blob_buf *buf, char *error, int error_len);
int qos_config_add_rule(struct blob_attr *data, struct qos_rule *rule,
			char *error, int error_len);
int qos_config_update_rule(struct blob_attr *data, struct qos_rule *rule,
			char *error, int error_len);
int qos_config_delete_rule(const char *id, char *error, int error_len);
void qos_rule_add_blob(struct blob_buf *buf, const struct qos_rule *rule);
void qos_user_add_blob(struct blob_buf *buf, const struct qos_user *user);

int qos_reconcile(char *error, int error_len);
void qos_cleanup(void);
void qos_get_runtime_status(struct qos_runtime_status *status);

int qos_ubus_init(void);
void qos_ubus_done(void);

#endif
