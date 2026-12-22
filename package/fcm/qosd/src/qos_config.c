#include <arpa/inet.h>
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <uci.h>
#include "qos.h"

enum {
	DATA_ID,
	DATA_NAME,
	DATA_ENABLED,
	DATA_MAC,
	DATA_UPLOAD,
	DATA_DOWNLOAD,
	DATA_WEEKDAYS,
	DATA_START_TIME,
	DATA_END_TIME,
	DATA_IP_RANGES,
	__DATA_MAX
};

static const struct blobmsg_policy data_policy[__DATA_MAX] = {
	[DATA_ID] = { .name = "id", .type = BLOBMSG_TYPE_STRING },
	[DATA_NAME] = { .name = "name", .type = BLOBMSG_TYPE_STRING },
	[DATA_ENABLED] = { .name = "enabled", .type = BLOBMSG_TYPE_INT32 },
	[DATA_MAC] = { .name = "mac", .type = BLOBMSG_TYPE_STRING },
	[DATA_UPLOAD] = { .name = "upload_kbps", .type = BLOBMSG_TYPE_INT32 },
	[DATA_DOWNLOAD] = { .name = "download_kbps", .type = BLOBMSG_TYPE_INT32 },
	[DATA_WEEKDAYS] = { .name = "weekdays", .type = BLOBMSG_TYPE_ARRAY },
	[DATA_START_TIME] = { .name = "start_time", .type = BLOBMSG_TYPE_STRING },
	[DATA_END_TIME] = { .name = "end_time", .type = BLOBMSG_TYPE_STRING },
	[DATA_IP_RANGES] = { .name = "ip_ranges", .type = BLOBMSG_TYPE_ARRAY },
};

static void set_error(char *error, int error_len, const char *message)
{
	if (error && error_len > 0)
		snprintf(error, error_len, "%s", message);
}

static const char *get_option(struct uci_context *ctx,
			      struct uci_section *section, const char *name)
{
	return uci_lookup_option_string(ctx, section, name);
}

static int get_int_option(struct uci_context *ctx, struct uci_section *section,
			  const char *name, int default_value)
{
	const char *value = get_option(ctx, section, name);
	char *end = NULL;
	long number;

	if (!value || !value[0])
		return default_value;
	number = strtol(value, &end, 10);
	if (!end || *end)
		return default_value;
	return (int)number;
}

static void set_option(struct uci_context *ctx, struct uci_package *pkg,
		       struct uci_section *section, const char *name,
		       const char *value)
{
	struct uci_ptr ptr = { .p = pkg, .s = section, .option = name,
			       .value = value };
	uci_set(ctx, &ptr);
}

static int valid_id(const char *id)
{
	int i;

	if (!id || strlen(id) != QOS_ID_LEN - 1)
		return 0;
	for (i = 0; id[i]; i++)
		if (!isxdigit((unsigned char)id[i]))
			return 0;
	return 1;
}

static int valid_rule_id(const char *id)
{
	size_t len;
	int i;

	if (!id)
		return 0;
	len = strlen(id);
	if (len >= 10 && len < QOS_ID_LEN) {
		for (i = 0; id[i]; i++)
			if (!isdigit((unsigned char)id[i]))
				break;
		if (!id[i])
			return 1;
	}
	return valid_id(id);
}

static int generate_id(char *id, size_t len)
{
	unsigned char data[8];
	int fd;
	int i;

	fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	if (fd < 0 || read(fd, data, sizeof(data)) != sizeof(data)) {
		if (fd >= 0)
			close(fd);
		return -1;
	}
	close(fd);
	for (i = 0; i < 8; i++)
		snprintf(id + i * 2, len - i * 2, "%02x", data[i]);
	return 0;
}

static int valid_mac(const char *mac)
{
	unsigned int value[6];
	char tail;

	return mac && sscanf(mac, "%2x:%2x:%2x:%2x:%2x:%2x%c", &value[0],
		&value[1], &value[2], &value[3], &value[4], &value[5], &tail) == 6;
}

static void normalize_mac(const char *source, char *dest, size_t len)
{
	int i;

	snprintf(dest, len, "%s", source ? source : "");
	for (i = 0; dest[i]; i++)
		dest[i] = (char)tolower((unsigned char)dest[i]);
}

static void trim_text(char *value)
{
	char *start = value;
	size_t len;

	while (*start && isspace((unsigned char)*start))
		start++;
	if (start != value)
		memmove(value, start, strlen(start) + 1);
	len = strlen(value);
	while (len > 0 && isspace((unsigned char)value[len - 1]))
		value[--len] = '\0';
}

static int parse_time(const char *value)
{
	int hour;
	int minute;
	char tail;

	if (!value || sscanf(value, "%2d:%2d%c", &hour, &minute, &tail) != 2 ||
	    hour < 0 || hour > 23 || minute < 0 || minute > 59)
		return -1;
	return hour * 60 + minute;
}

static void format_time(int minute, char *value, size_t len)
{
	snprintf(value, len, "%02d:%02d", minute / 60, minute % 60);
}

static int parse_range(const char *value, struct qos_range *range)
{
	char text[QOS_RANGE_LEN];
	char *separator;
	struct in_addr start;
	struct in_addr end;

	if (!value || strlen(value) >= sizeof(text))
		return -1;
	snprintf(text, sizeof(text), "%s", value);
	separator = strchr(text, '-');
	if (!separator || strchr(separator + 1, '-'))
		return -1;
	*separator++ = '\0';
	if (inet_pton(AF_INET, text, &start) != 1 ||
	    inet_pton(AF_INET, separator, &end) != 1 ||
	    ntohl(start.s_addr) > ntohl(end.s_addr))
		return -1;
	snprintf(range->text, sizeof(range->text), "%s-%s", text, separator);
	range->start = ntohl(start.s_addr);
	range->end = ntohl(end.s_addr);
	return 0;
}

static void load_string_list(struct uci_context *ctx, struct uci_section *section,
			     const char *name, struct qos_rule *rule, int weekdays)
{
	struct uci_option *option = uci_lookup_option(ctx, section, name);
	struct uci_element *element;

	if (!option || option->type != UCI_TYPE_LIST)
		return;
	uci_foreach_element(&option->v.list, element) {
		if (weekdays) {
			int day = atoi(element->name);
			if (day >= 0 && day <= 6)
				rule->weekdays |= 1U << day;
		} else if (rule->range_count < QOS_MAX_RANGES &&
			   parse_range(element->name,
				       &rule->ranges[rule->range_count]) == 0) {
			rule->range_count++;
		}
	}
}

int qos_config_load(struct qos_config *config, char *error, int error_len)
{
	struct uci_context *ctx;
	struct uci_package *pkg = NULL;
	struct uci_element *element;
	int i;

	memset(config, 0, sizeof(*config));
	ctx = uci_alloc_context();
	if (!ctx || uci_load(ctx, QOS_CONFIG, &pkg) != UCI_OK) {
		set_error(error, error_len, "failed to load fwx_qos config");
		if (ctx)
			uci_free_context(ctx);
		return -1;
	}
	uci_foreach_element(&pkg->sections, element) {
		struct uci_section *section = uci_to_section(element);

		if (!strcmp(section->type, "global")) {
			config->enabled = get_int_option(ctx, section, "enabled", 0) == 1;
		} else if (!strcmp(section->type, "user") &&
			   config->user_count < QOS_MAX_USERS) {
			struct qos_user *user = &config->users[config->user_count++];
			snprintf(user->id, sizeof(user->id), "%s",
				 get_option(ctx, section, "id") ?: "");
			normalize_mac(get_option(ctx, section, "mac"), user->mac,
				      sizeof(user->mac));
			user->class_id = get_int_option(ctx, section, "class_id", 0);
			user->upload_kbps = get_int_option(ctx, section, "upload_kbps", 0);
			user->download_kbps = get_int_option(ctx, section, "download_kbps", 0);
		} else if (!strcmp(section->type, "rule") &&
			   config->rule_count < QOS_MAX_RULES) {
			struct qos_rule *rule = &config->rules[config->rule_count++];
			const char *start = get_option(ctx, section, "start_time");
			const char *end = get_option(ctx, section, "end_time");

			snprintf(rule->id, sizeof(rule->id), "%s",
				 get_option(ctx, section, "id") ?: "");
			snprintf(rule->name, sizeof(rule->name), "%s",
				 get_option(ctx, section, "name") ?: "");
			rule->enabled = get_int_option(ctx, section, "enabled", 1) == 1;
			rule->class_id = get_int_option(ctx, section, "class_id", 0);
			rule->upload_kbps = get_int_option(ctx, section, "upload_kbps", 0);
			rule->download_kbps = get_int_option(ctx, section, "download_kbps", 0);
			rule->start_minute = parse_time(start ?: "00:00");
			rule->end_minute = parse_time(end ?: "23:59");
			load_string_list(ctx, section, "weekday", rule, 1);
			load_string_list(ctx, section, "ip_range", rule, 0);
		}
	}
	for (i = 0; i < config->user_count; i++) {
		struct qos_user *user = &config->users[i];
		if (!valid_id(user->id) || !valid_mac(user->mac) ||
		    user->class_id < 10 || user->class_id > 4094 ||
		    user->upload_kbps < 0 || user->download_kbps < 0 ||
		    user->upload_kbps > QOS_MAX_RATE_KBYTES ||
		    user->download_kbps > QOS_MAX_RATE_KBYTES) {
			set_error(error, error_len, "invalid user limit in fwx_qos config");
			uci_unload(ctx, pkg);
			uci_free_context(ctx);
			return -1;
		}
	}
	for (i = 0; i < config->rule_count; i++) {
		struct qos_rule *rule = &config->rules[i];
		if (!valid_rule_id(rule->id) || !rule->name[0] ||
		    rule->class_id < 10 || rule->class_id > 4094 ||
		    rule->upload_kbps < 0 || rule->download_kbps < 0 ||
		    rule->upload_kbps > QOS_MAX_RATE_KBYTES ||
		    rule->download_kbps > QOS_MAX_RATE_KBYTES ||
		    (rule->upload_kbps == 0 && rule->download_kbps == 0) ||
		    !rule->weekdays || rule->range_count == 0 ||
		    rule->start_minute < 0 || rule->end_minute < 0 ||
		    rule->start_minute >= rule->end_minute) {
			set_error(error, error_len, "invalid rule in fwx_qos config");
			uci_unload(ctx, pkg);
			uci_free_context(ctx);
			return -1;
		}
	}
	uci_unload(ctx, pkg);
	uci_free_context(ctx);
	return 0;
}

static struct uci_section *find_section(struct uci_context *ctx,
					struct uci_package *pkg,
					const char *type, const char *key,
					const char *value)
{
	struct uci_element *element;

	uci_foreach_element(&pkg->sections, element) {
		struct uci_section *section = uci_to_section(element);
		const char *option;

		if (strcmp(section->type, type))
			continue;
		option = get_option(ctx, section, key);
		if (option && !strcasecmp(option, value))
			return section;
	}
	return NULL;
}

static int commit_config(struct uci_context *ctx, struct uci_package **pkg,
			 char *error, int error_len)
{
	if (uci_save(ctx, *pkg) != UCI_OK || uci_commit(ctx, pkg, 0) != UCI_OK) {
		set_error(error, error_len, "failed to save fwx_qos config");
		return -1;
	}
	return 0;
}

int qos_config_set_enabled(int enabled, char *error, int error_len)
{
	struct uci_context *ctx = uci_alloc_context();
	struct uci_package *pkg = NULL;
	struct uci_section *section;
	char value[8];
	int ret = -1;

	if (!ctx || (enabled != 0 && enabled != 1) ||
	    uci_load(ctx, QOS_CONFIG, &pkg) != UCI_OK)
		goto out;
	section = NULL;
	{
		struct uci_element *element;
		uci_foreach_element(&pkg->sections, element) {
			struct uci_section *candidate = uci_to_section(element);
			if (!strcmp(candidate->type, "global")) {
				section = candidate;
				break;
			}
		}
	}
	if (!section && uci_add_section(ctx, pkg, "global", &section) != UCI_OK)
		goto out;
	snprintf(value, sizeof(value), "%d", enabled);
	set_option(ctx, pkg, section, "enabled", value);
	ret = commit_config(ctx, &pkg, error, error_len);
out:
	if (ret != 0 && (!error || !error[0]))
		set_error(error, error_len, "invalid enabled value");
	if (pkg)
		uci_unload(ctx, pkg);
	if (ctx)
		uci_free_context(ctx);
	return ret;
}

static int allocate_class_id(const struct qos_config *config)
{
	int id;
	int i;
	int used;

	for (id = 10; id <= 4094; id++) {
		used = 0;
		for (i = 0; i < config->user_count; i++)
			if (config->users[i].class_id == id)
				used = 1;
		for (i = 0; i < config->rule_count; i++)
			if (config->rules[i].class_id == id)
				used = 1;
		if (!used)
			return id;
	}
	return -1;
}

int qos_config_get_user(const char *mac, struct qos_user *user,
			char *error, int error_len)
{
	struct qos_config config;
	char normalized[QOS_MAC_LEN];
	int i;

	if (!valid_mac(mac)) {
		set_error(error, error_len, "invalid mac address");
		return -1;
	}
	normalize_mac(mac, normalized, sizeof(normalized));
	if (qos_config_load(&config, error, error_len) != 0)
		return -1;
	memset(user, 0, sizeof(*user));
	snprintf(user->mac, sizeof(user->mac), "%s", normalized);
	for (i = 0; i < config.user_count; i++) {
		if (!strcmp(config.users[i].mac, normalized)) {
			*user = config.users[i];
			break;
		}
	}
	return 0;
}

int qos_config_set_user(struct blob_attr *data, struct qos_user *result,
			char *error, int error_len)
{
	struct blob_attr *tb[__DATA_MAX];
	struct qos_config config;
	struct uci_context *ctx = NULL;
	struct uci_package *pkg = NULL;
	struct uci_section *section;
	char mac[QOS_MAC_LEN];
	char value[32];
	int upload;
	int download;
	int class_id;
	int ret = -1;

	if (!data || blobmsg_type(data) != BLOBMSG_TYPE_TABLE)
		goto invalid;
	blobmsg_parse(data_policy, __DATA_MAX, tb, blobmsg_data(data), blobmsg_len(data));
	if (!tb[DATA_MAC] || !tb[DATA_UPLOAD] || !tb[DATA_DOWNLOAD] ||
	    !valid_mac(blobmsg_get_string(tb[DATA_MAC])))
		goto invalid;
	upload = (int)blobmsg_get_u32(tb[DATA_UPLOAD]);
	download = (int)blobmsg_get_u32(tb[DATA_DOWNLOAD]);
	if (upload < 0 || upload > QOS_MAX_RATE_KBYTES ||
	    download < 0 || download > QOS_MAX_RATE_KBYTES)
		goto invalid;
	normalize_mac(blobmsg_get_string(tb[DATA_MAC]), mac, sizeof(mac));
	if (qos_config_load(&config, error, error_len) != 0)
		return -1;
	ctx = uci_alloc_context();
	if (!ctx || uci_load(ctx, QOS_CONFIG, &pkg) != UCI_OK)
		goto save_error;
	section = find_section(ctx, pkg, "user", "mac", mac);
	if (upload == 0 && download == 0) {
		if (section) {
			struct uci_ptr ptr = { .p = pkg, .s = section };
			uci_delete(ctx, &ptr);
		}
		if (commit_config(ctx, &pkg, error, error_len) != 0)
			goto out;
		memset(result, 0, sizeof(*result));
		snprintf(result->mac, sizeof(result->mac), "%s", mac);
		ret = 0;
		goto out;
	}
	if (!section && config.user_count >= QOS_MAX_USERS) {
		set_error(error, error_len, "too many terminal limits");
		goto out;
	}
	if (!section && uci_add_section(ctx, pkg, "user", &section) != UCI_OK)
		goto save_error;
	class_id = section ? get_int_option(ctx, section, "class_id", 0) : 0;
	if (class_id < 10 || class_id > 4094)
		class_id = allocate_class_id(&config);
	if (class_id < 0)
		goto save_error;
	memset(result, 0, sizeof(*result));
	if (!get_option(ctx, section, "id")) {
		if (generate_id(result->id, sizeof(result->id)) != 0)
			goto save_error;
		set_option(ctx, pkg, section, "id", result->id);
	} else {
		snprintf(result->id, sizeof(result->id), "%s", get_option(ctx, section, "id"));
	}
	set_option(ctx, pkg, section, "mac", mac);
	snprintf(value, sizeof(value), "%d", class_id);
	set_option(ctx, pkg, section, "class_id", value);
	snprintf(value, sizeof(value), "%d", upload);
	set_option(ctx, pkg, section, "upload_kbps", value);
	snprintf(value, sizeof(value), "%d", download);
	set_option(ctx, pkg, section, "download_kbps", value);
	if (commit_config(ctx, &pkg, error, error_len) != 0)
		goto out;
	snprintf(result->mac, sizeof(result->mac), "%s", mac);
	result->class_id = class_id;
	result->upload_kbps = upload;
	result->download_kbps = download;
	ret = 0;
	goto out;
invalid:
	set_error(error, error_len, "invalid user limit");
	return -1;
save_error:
	set_error(error, error_len, "failed to save user limit");
out:
	if (pkg)
		uci_unload(ctx, pkg);
	if (ctx)
		uci_free_context(ctx);
	return ret;
}

static int parse_rule_blob(struct blob_attr *data, struct qos_rule *rule,
			   char *error, int error_len)
{
	struct blob_attr *tb[__DATA_MAX];
	struct blob_attr *item;
	int rem;

	memset(rule, 0, sizeof(*rule));
	if (!data || blobmsg_type(data) != BLOBMSG_TYPE_TABLE)
		goto invalid;
	blobmsg_parse(data_policy, __DATA_MAX, tb, blobmsg_data(data), blobmsg_len(data));
	if (!tb[DATA_NAME] || !tb[DATA_ENABLED] || !tb[DATA_UPLOAD] ||
	    !tb[DATA_DOWNLOAD] || !tb[DATA_WEEKDAYS] || !tb[DATA_START_TIME] ||
	    !tb[DATA_END_TIME] || !tb[DATA_IP_RANGES])
		goto invalid;
	if (strlen(blobmsg_get_string(tb[DATA_NAME])) >= QOS_NAME_LEN)
		goto invalid;
	if (tb[DATA_ID])
		snprintf(rule->id, sizeof(rule->id), "%s", blobmsg_get_string(tb[DATA_ID]));
	snprintf(rule->name, sizeof(rule->name), "%s", blobmsg_get_string(tb[DATA_NAME]));
	trim_text(rule->name);
	rule->enabled = (int)blobmsg_get_u32(tb[DATA_ENABLED]);
	rule->upload_kbps = (int)blobmsg_get_u32(tb[DATA_UPLOAD]);
	rule->download_kbps = (int)blobmsg_get_u32(tb[DATA_DOWNLOAD]);
	rule->start_minute = parse_time(blobmsg_get_string(tb[DATA_START_TIME]));
	rule->end_minute = parse_time(blobmsg_get_string(tb[DATA_END_TIME]));
	if (!rule->name[0] || strlen(rule->name) >= QOS_NAME_LEN ||
	    (rule->enabled != 0 && rule->enabled != 1) ||
	    (rule->upload_kbps <= 0 && rule->download_kbps <= 0) ||
	    rule->upload_kbps < 0 || rule->download_kbps < 0 ||
	    rule->upload_kbps > QOS_MAX_RATE_KBYTES ||
	    rule->download_kbps > QOS_MAX_RATE_KBYTES ||
	    rule->start_minute < 0 || rule->end_minute < 0 ||
	    rule->start_minute >= rule->end_minute)
		goto invalid;
	blobmsg_for_each_attr(item, tb[DATA_WEEKDAYS], rem) {
		int day;
		if (blobmsg_type(item) != BLOBMSG_TYPE_INT32)
			goto invalid;
		day = (int)blobmsg_get_u32(item);
		if (day < 0 || day > 6 || (rule->weekdays & (1U << day)))
			goto invalid;
		rule->weekdays |= 1U << day;
	}
	if (!rule->weekdays)
		goto invalid;
	blobmsg_for_each_attr(item, tb[DATA_IP_RANGES], rem) {
		int i;
		if (blobmsg_type(item) != BLOBMSG_TYPE_STRING ||
		    rule->range_count >= QOS_MAX_RANGES ||
		    parse_range(blobmsg_get_string(item),
				&rule->ranges[rule->range_count]) != 0)
			goto invalid;
		for (i = 0; i < rule->range_count; i++)
			if (!(rule->ranges[rule->range_count].end < rule->ranges[i].start ||
			      rule->ranges[rule->range_count].start > rule->ranges[i].end))
				goto overlap;
		rule->range_count++;
	}
	if (!rule->range_count)
		goto invalid;
	return 0;
overlap:
	set_error(error, error_len, "ip ranges overlap");
	return -1;
invalid:
	set_error(error, error_len, "invalid qos rule");
	return -1;
}

static int validate_rule_overlap(const struct qos_config *config,
				 const struct qos_rule *rule,
				 const char *exclude_id,
				 char *error, int error_len)
{
	int i;
	int j;
	int k;

	for (i = 0; i < config->rule_count; i++) {
		const struct qos_rule *other = &config->rules[i];
		if (exclude_id && !strcmp(other->id, exclude_id))
			continue;
		for (j = 0; j < rule->range_count; j++)
			for (k = 0; k < other->range_count; k++)
				if (!(rule->ranges[j].end < other->ranges[k].start ||
				      rule->ranges[j].start > other->ranges[k].end)) {
					set_error(error, error_len, "ip ranges overlap another rule");
					return -1;
				}
	}
	return 0;
}

static int rule_id_exists(const struct qos_config *config, const char *id)
{
	int i;

	for (i = 0; i < config->rule_count; i++)
		if (!strcmp(config->rules[i].id, id))
			return 1;
	return 0;
}

static int generate_rule_id(const struct qos_config *config, char *id,
			    size_t len)
{
	struct timespec now;
	unsigned long long timestamp;
	int i;

	if (clock_gettime(CLOCK_REALTIME, &now) != 0)
		return -1;
	timestamp = (unsigned long long)now.tv_sec * 1000ULL +
		    (unsigned long long)now.tv_nsec / 1000000ULL;
	for (i = 0; i < 1000; i++) {
		snprintf(id, len, "%llu", timestamp + (unsigned long long)i);
		if (!rule_id_exists(config, id))
			return 0;
	}
	return -1;
}

static void delete_option(struct uci_context *ctx, struct uci_package *pkg,
			  struct uci_section *section, const char *name)
{
	struct uci_ptr ptr = { .p = pkg, .s = section, .option = name };
	uci_delete(ctx, &ptr);
}

static int save_rule_lists(struct uci_context *ctx, struct uci_package *pkg,
			   struct uci_section *section,
			   const struct qos_rule *rule)
{
	struct uci_ptr ptr = { .p = pkg, .s = section };
	char value[8];
	int i;

	delete_option(ctx, pkg, section, "weekday");
	delete_option(ctx, pkg, section, "ip_range");
	for (i = 0; i <= 6; i++) {
		if (!(rule->weekdays & (1U << i)))
			continue;
		snprintf(value, sizeof(value), "%d", i);
		ptr.option = "weekday";
		ptr.value = value;
		if (uci_add_list(ctx, &ptr) != UCI_OK)
			return -1;
	}
	for (i = 0; i < rule->range_count; i++) {
		ptr.option = "ip_range";
		ptr.value = rule->ranges[i].text;
		if (uci_add_list(ctx, &ptr) != UCI_OK)
			return -1;
	}
	return 0;
}

static int save_rule(struct blob_attr *data, struct qos_rule *result,
		     int update, char *error, int error_len)
{
	struct qos_config config;
	struct qos_rule rule;
	struct uci_context *ctx = NULL;
	struct uci_package *pkg = NULL;
	struct uci_section *section = NULL;
	char value[32];
	char time_value[8];
	int ret = -1;

	if (parse_rule_blob(data, &rule, error, error_len) != 0)
		return -1;
	if ((update && !valid_rule_id(rule.id)) ||
	    (!update && rule.id[0] && !valid_rule_id(rule.id))) {
		set_error(error, error_len, "invalid rule id");
		return -1;
	}
	if (qos_config_load(&config, error, error_len) != 0)
		return -1;
	if (!update && config.rule_count >= QOS_MAX_RULES) {
		set_error(error, error_len, "too many qos rules");
		return -1;
	}
	if (!update && rule.id[0] && rule_id_exists(&config, rule.id)) {
		set_error(error, error_len, "qos rule id already exists");
		return -1;
	}
	if (!update && !rule.id[0] &&
	    generate_rule_id(&config, rule.id, sizeof(rule.id)) != 0) {
		set_error(error, error_len, "failed to generate rule id");
		return -1;
	}
	if (validate_rule_overlap(&config, &rule, update ? rule.id : NULL,
				  error, error_len) != 0)
		return -1;
	ctx = uci_alloc_context();
	if (!ctx || uci_load(ctx, QOS_CONFIG, &pkg) != UCI_OK)
		goto failed;
	if (update)
		section = find_section(ctx, pkg, "rule", "id", rule.id);
	if (update && !section) {
		set_error(error, error_len, "qos rule not found");
		goto out;
	}
	if (!section && uci_add_section(ctx, pkg, "rule", &section) != UCI_OK)
		goto failed;
	rule.class_id = update ? get_int_option(ctx, section, "class_id", 0) : 0;
	if (rule.class_id < 10 || rule.class_id > 4094)
		rule.class_id = allocate_class_id(&config);
	if (rule.class_id < 0)
		goto failed;
	set_option(ctx, pkg, section, "id", rule.id);
	set_option(ctx, pkg, section, "name", rule.name);
	snprintf(value, sizeof(value), "%d", rule.enabled);
	set_option(ctx, pkg, section, "enabled", value);
	snprintf(value, sizeof(value), "%d", rule.class_id);
	set_option(ctx, pkg, section, "class_id", value);
	snprintf(value, sizeof(value), "%d", rule.upload_kbps);
	set_option(ctx, pkg, section, "upload_kbps", value);
	snprintf(value, sizeof(value), "%d", rule.download_kbps);
	set_option(ctx, pkg, section, "download_kbps", value);
	format_time(rule.start_minute, time_value, sizeof(time_value));
	set_option(ctx, pkg, section, "start_time", time_value);
	format_time(rule.end_minute, time_value, sizeof(time_value));
	set_option(ctx, pkg, section, "end_time", time_value);
	if (save_rule_lists(ctx, pkg, section, &rule) != 0 ||
	    commit_config(ctx, &pkg, error, error_len) != 0)
		goto out;
	*result = rule;
	ret = 0;
	goto out;
failed:
	set_error(error, error_len, "failed to save qos rule");
out:
	if (pkg)
		uci_unload(ctx, pkg);
	if (ctx)
		uci_free_context(ctx);
	return ret;
}

int qos_config_add_rule(struct blob_attr *data, struct qos_rule *rule,
			char *error, int error_len)
{
	return save_rule(data, rule, 0, error, error_len);
}

int qos_config_update_rule(struct blob_attr *data, struct qos_rule *rule,
			   char *error, int error_len)
{
	return save_rule(data, rule, 1, error, error_len);
}

int qos_config_delete_rule(const char *id, char *error, int error_len)
{
	struct uci_context *ctx = uci_alloc_context();
	struct uci_package *pkg = NULL;
	struct uci_section *section;
	struct uci_ptr ptr;
	int ret = -1;

	if (!valid_rule_id(id)) {
		set_error(error, error_len, "invalid rule id");
		goto out;
	}
	if (!ctx || uci_load(ctx, QOS_CONFIG, &pkg) != UCI_OK)
		goto failed;
	section = find_section(ctx, pkg, "rule", "id", id);
	if (!section) {
		set_error(error, error_len, "qos rule not found");
		goto out;
	}
	memset(&ptr, 0, sizeof(ptr));
	ptr.p = pkg;
	ptr.s = section;
	if (uci_delete(ctx, &ptr) != UCI_OK ||
	    commit_config(ctx, &pkg, error, error_len) != 0)
		goto out;
	ret = 0;
	goto out;
failed:
	set_error(error, error_len, "failed to delete qos rule");
out:
	if (pkg)
		uci_unload(ctx, pkg);
	if (ctx)
		uci_free_context(ctx);
	return ret;
}

void qos_rule_add_blob(struct blob_buf *buf, const struct qos_rule *rule)
{
	void *table = blobmsg_open_table(buf, NULL);
	void *array;
	char value[8];
	int i;

	blobmsg_add_string(buf, "id", rule->id);
	blobmsg_add_string(buf, "name", rule->name);
	blobmsg_add_u32(buf, "enabled", rule->enabled);
	blobmsg_add_u32(buf, "upload_kbps", rule->upload_kbps);
	blobmsg_add_u32(buf, "download_kbps", rule->download_kbps);
	format_time(rule->start_minute, value, sizeof(value));
	blobmsg_add_string(buf, "start_time", value);
	format_time(rule->end_minute, value, sizeof(value));
	blobmsg_add_string(buf, "end_time", value);
	array = blobmsg_open_array(buf, "weekdays");
	for (i = 0; i <= 6; i++)
		if (rule->weekdays & (1U << i))
			blobmsg_add_u32(buf, NULL, i);
	blobmsg_close_array(buf, array);
	array = blobmsg_open_array(buf, "ip_ranges");
	for (i = 0; i < rule->range_count; i++)
		blobmsg_add_string(buf, NULL, rule->ranges[i].text);
	blobmsg_close_array(buf, array);
	blobmsg_close_table(buf, table);
}

void qos_user_add_blob(struct blob_buf *buf, const struct qos_user *user)
{
	blobmsg_add_string(buf, "id", user->id);
	blobmsg_add_string(buf, "mac", user->mac);
	blobmsg_add_string(buf, "ip", user->ip);
	blobmsg_add_u32(buf, "online", user->online);
	blobmsg_add_u32(buf, "upload_kbps", user->upload_kbps);
	blobmsg_add_u32(buf, "download_kbps", user->download_kbps);
}

int qos_config_get_rules(struct blob_buf *buf, char *error, int error_len)
{
	struct qos_config config;
	void *array;
	int i;

	if (qos_config_load(&config, error, error_len) != 0)
		return -1;
	array = blobmsg_open_array(buf, "rules");
	for (i = 0; i < config.rule_count; i++)
		qos_rule_add_blob(buf, &config.rules[i]);
	blobmsg_close_array(buf, array);
	return 0;
}
