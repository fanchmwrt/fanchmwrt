#include <arpa/inet.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <uci.h>
#include "qos.h"

#define QOS_MAJOR 0x7f00
static struct qos_runtime_status g_status;
static struct qos_user g_cached_clients[QOS_MAX_USERS];
static int g_cached_client_count;
static long long g_cached_updated_at;
static unsigned long g_last_signature;
static int g_signature_valid;
static char g_last_wan[32];
static char g_last_lan[32];
static int g_previous_classes[QOS_MAX_USERS + QOS_MAX_RULES];
static int g_previous_class_count;
static int g_resources_cleaned;

static void set_error(char *error, int error_len, const char *format, ...)
{
	va_list args;

	if (!error || error_len <= 0)
		return;
	va_start(args, format);
	vsnprintf(error, error_len, format, args);
	va_end(args);
}

static int run_command(char *const argv[])
{
	pid_t pid = fork();
	int status;

	if (pid < 0)
		return -1;
	if (pid == 0) {
		execvp(argv[0], argv);
		_exit(127);
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			return -1;
	}
	return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static int valid_ifname(const char *name)
{
	int i;

	if (!name || !name[0] || strlen(name) >= 32)
		return 0;
	for (i = 0; name[i]; i++)
		if (!(name[i] == '_' || name[i] == '-' || name[i] == '.' ||
		      name[i] == ':' || (name[i] >= '0' && name[i] <= '9') ||
		      (name[i] >= 'A' && name[i] <= 'Z') ||
		      (name[i] >= 'a' && name[i] <= 'z')))
			return 0;
	return 1;
}

static int get_default_wan(char *ifname, size_t len)
{
	FILE *fp = fopen("/proc/net/route", "r");
	char line[256];
	char name[32];
	unsigned long destination;
	unsigned long gateway;
	unsigned int flags;
	int refcnt;
	int use;
	int metric;
	int best_metric = 0x7fffffff;

	if (!fp)
		return -1;
	fgets(line, sizeof(line), fp);
	while (fgets(line, sizeof(line), fp)) {
		if (sscanf(line, "%31s %lx %lx %x %d %d %d", name, &destination,
			   &gateway, &flags, &refcnt, &use, &metric) != 7)
			continue;
		if (destination == 0 && (flags & 0x1) && metric < best_metric &&
		    valid_ifname(name)) {
			snprintf(ifname, len, "%s", name);
			best_metric = metric;
		}
	}
	fclose(fp);
	return best_metric == 0x7fffffff ? -1 : 0;
}

static void get_lan_ifname(char *ifname, size_t len)
{
	struct uci_context *ctx = uci_alloc_context();
	struct uci_package *pkg = NULL;
	struct uci_element *element;

	snprintf(ifname, len, "br-lan");
	if (!ctx || uci_load(ctx, "fwx", &pkg) != UCI_OK)
		goto out;
	uci_foreach_element(&pkg->sections, element) {
		struct uci_section *section = uci_to_section(element);
		const char *value;

		if (strcmp(section->type, "global") && strcmp(section->e.name, "global"))
			continue;
		value = uci_lookup_option_string(ctx, section, "lan_ifname");
		if (valid_ifname(value))
			snprintf(ifname, len, "%s", value);
		break;
	}
out:
	if (pkg)
		uci_unload(ctx, pkg);
	if (ctx)
		uci_free_context(ctx);
}

static int gateway_mode_enabled(void)
{
	FILE *fp = fopen("/proc/sys/fwx/work_mode", "r");
	int mode = 0;

	if (!fp)
		return 1;
	if (fscanf(fp, "%d", &mode) != 1)
		mode = 0;
	fclose(fp);
	return mode == 0;
}

static int valid_client_mac(const char *mac)
{
	unsigned int value[6];
	char tail;

	return mac && sscanf(mac, "%2x:%2x:%2x:%2x:%2x:%2x%c", &value[0],
		&value[1], &value[2], &value[3], &value[4], &value[5], &tail) == 6;
}

static int read_client_file(void)
{
	struct qos_user parsed[QOS_MAX_USERS];
	struct stat file_stat;
	char line[1024];
	FILE *fp;
	int parsed_count = 0;

	fp = fopen(FWX_CLIENT_LIST_FILE, "r");
	if (!fp)
		return -1;
	if (fstat(fileno(fp), &file_stat) != 0)
		goto invalid;
	if (!fgets(line, sizeof(line), fp) || strncmp(line, "Id", 2))
		goto invalid;
	while (fgets(line, sizeof(line), fp)) {
		char *tokens[64];
		char *saveptr = NULL;
		char *token;
		struct in_addr address;
		struct qos_user *client;
		size_t line_len = strlen(line);
		int token_count = 0;
		int online;
		char *online_end = NULL;

		if (line_len == 0 || (line_len == 1 && line[0] == '\n'))
			continue;
		if (line[line_len - 1] != '\n' && !feof(fp))
			goto invalid;
		for (token = strtok_r(line, " \t\r\n", &saveptr); token;
		     token = strtok_r(NULL, " \t\r\n", &saveptr)) {
			if (token_count >= (int)(sizeof(tokens) / sizeof(tokens[0])))
				goto invalid;
			tokens[token_count++] = token;
		}
		if (token_count < 7 || !valid_client_mac(tokens[1]))
			goto invalid;
		online = (int)strtol(tokens[token_count - 3], &online_end, 10);
		if (!online_end || *online_end || (online != 0 && online != 1))
			goto invalid;
		if (!online)
			continue;
		if (inet_pton(AF_INET, tokens[2], &address) != 1)
			goto invalid;
		if (parsed_count >= QOS_MAX_USERS) {
			continue;
		}
		client = &parsed[parsed_count++];
		memset(client, 0, sizeof(*client));
		snprintf(client->mac, sizeof(client->mac), "%s", tokens[1]);
		snprintf(client->ip, sizeof(client->ip), "%s", tokens[2]);
		client->online = 1;
	}
	if (ferror(fp))
		goto invalid;
	fclose(fp);
	memcpy(g_cached_clients, parsed, parsed_count * sizeof(parsed[0]));
	g_cached_client_count = parsed_count;
	g_cached_updated_at = file_stat.st_mtime;
	return 0;
invalid:
	fclose(fp);
	return -1;
}

static void map_clients(struct qos_config *config, int stale)
{
	int i;
	int j;

	for (i = 0; i < config->user_count; i++) {
		config->users[i].ip[0] = '\0';
		config->users[i].online = 0;
		if (stale)
			continue;
		for (j = 0; j < g_cached_client_count; j++) {
			if (!strcasecmp(config->users[i].mac, g_cached_clients[j].mac)) {
				snprintf(config->users[i].ip, sizeof(config->users[i].ip),
					 "%s", g_cached_clients[j].ip);
				config->users[i].online = 1;
				break;
			}
		}
	}
}

static int rule_active(const struct qos_rule *rule, const struct tm *now)
{
	int minute = now->tm_hour * 60 + now->tm_min;

	return rule->enabled && (rule->weekdays & (1U << now->tm_wday)) &&
	       minute >= rule->start_minute && minute <= rule->end_minute;
}

static int qdisc_state(const char *ifname)
{
	char command[96];
	char line[256];
	FILE *fp;
	int state = 0;

	if (!valid_ifname(ifname))
		return -1;
	snprintf(command, sizeof(command), "tc qdisc show dev %s 2>/dev/null", ifname);
	fp = popen(command, "r");
	if (!fp)
		return -1;
	while (fgets(line, sizeof(line), fp)) {
		if (strstr(line, "qdisc htb 7f00:"))
			state = 1;
		else if (strstr(line, " root ") && !strstr(line, " noqueue "))
			state = 2;
	}
	pclose(fp);
	return state;
}

static int ensure_root_qdisc(const char *ifname, char *error, int error_len)
{
	char *add_root[] = { "tc", "qdisc", "add", "dev", (char *)ifname,
		"root", "handle", "7f00:", "htb", "default", "1", NULL };
	char *add_class[] = { "tc", "class", "replace", "dev", (char *)ifname,
		"parent", "7f00:", "classid", "7f00:1", "htb", "rate",
		"41943040kbit", "ceil", "41943040kbit", NULL };
	int state = qdisc_state(ifname);

	if (state == 2) {
		set_error(error, error_len, "interface %s has a foreign root qdisc", ifname);
		return -1;
	}
	if (state < 0 || (state == 0 && run_command(add_root) != 0)) {
		set_error(error, error_len, "failed to create qdisc on %s", ifname);
		return -1;
	}
	if (run_command(add_class) != 0) {
		set_error(error, error_len, "failed to create root class on %s", ifname);
		return -1;
	}
	return 0;
}

static int replace_class(const char *ifname, int class_id, int rate,
			 char *error, int error_len)
{
	char classid[24];
	char handle[24];
	char rate_text[32];
	char *class_argv[] = { "tc", "class", "replace", "dev", (char *)ifname,
		"parent", "7f00:1", "classid", classid, "htb", "rate",
		rate_text, "ceil", rate_text, NULL };
	char *qdisc_argv[] = { "tc", "qdisc", "replace", "dev", (char *)ifname,
		"parent", classid, "handle", handle, "fq_codel", NULL };

	snprintf(classid, sizeof(classid), "7f00:%x", class_id);
	snprintf(handle, sizeof(handle), "%x:", 0x8000 + class_id);
	snprintf(rate_text, sizeof(rate_text), "%lldkbit", (long long)rate * 8LL);
	if (run_command(class_argv) != 0 || run_command(qdisc_argv) != 0) {
		set_error(error, error_len, "failed to apply class %d on %s", class_id, ifname);
		return -1;
	}
	return 0;
}

static int class_in_list(const int *classes, int count, int class_id)
{
	int i;
	for (i = 0; i < count; i++)
		if (classes[i] == class_id)
			return 1;
	return 0;
}

static void delete_stale_classes(const char *ifname, const int *classes, int count)
{
	int i;
	if (qdisc_state(ifname) != 1)
		return;

	for (i = 0; i < g_previous_class_count; i++) {
		char classid[24];
		char *qdisc_argv[] = { "tc", "qdisc", "del", "dev", (char *)ifname,
			"parent", classid, NULL };
		char *class_argv[] = { "tc", "class", "del", "dev", (char *)ifname,
			"classid", classid, NULL };
		if (class_in_list(classes, count, g_previous_classes[i]))
			continue;
		snprintf(classid, sizeof(classid), "7f00:%x", g_previous_classes[i]);
		run_command(qdisc_argv);
		run_command(class_argv);
	}
}

static int apply_nft(const struct qos_config *config, const struct tm *now,
		     const char *wan, const char *lan, char *error, int error_len)
{
	char tmp_path[] = "/tmp/qosd_nft.XXXXXX";
	char *ensure[] = { "nft", "add", "table", "inet", "fwx_qos", NULL };
	char *load[] = { "nft", "-f", tmp_path, NULL };
	FILE *fp;
	int fd;
	int i;
	int j;

	run_command(ensure);
	fd = mkstemp(tmp_path);
	if (fd < 0)
		return -1;
	fp = fdopen(fd, "w");
	if (!fp) {
		close(fd);
		unlink(tmp_path);
		return -1;
	}
	fprintf(fp, "flush table inet fwx_qos\n");
	fprintf(fp, "add chain inet fwx_qos forward { type filter hook forward priority 10; policy accept; }\n");
	for (i = 0; i < config->user_count; i++) {
		const struct qos_user *user = &config->users[i];
		if (!user->online || !user->ip[0])
			continue;
		if (user->upload_kbps > 0)
			fprintf(fp, "add rule inet fwx_qos forward iifname \"%s\" oifname \"%s\" ip saddr %s meta priority set 0x%08x return\n",
				lan, wan, user->ip, ((uint32_t)QOS_MAJOR << 16) | (uint32_t)user->class_id);
		if (user->download_kbps > 0)
			fprintf(fp, "add rule inet fwx_qos forward iifname \"%s\" oifname \"%s\" ip daddr %s meta priority set 0x%08x return\n",
				wan, lan, user->ip, ((uint32_t)QOS_MAJOR << 16) | (uint32_t)user->class_id);
	}
	for (i = 0; i < config->rule_count; i++) {
		const struct qos_rule *rule = &config->rules[i];
		if (!rule_active(rule, now))
			continue;
		for (j = 0; j < rule->range_count; j++) {
			if (rule->upload_kbps > 0)
				fprintf(fp, "add rule inet fwx_qos forward iifname \"%s\" oifname \"%s\" ip saddr %s meta priority set 0x%08x return\n",
					lan, wan, rule->ranges[j].text,
					((uint32_t)QOS_MAJOR << 16) | (uint32_t)rule->class_id);
			if (rule->download_kbps > 0)
				fprintf(fp, "add rule inet fwx_qos forward iifname \"%s\" oifname \"%s\" ip daddr %s meta priority set 0x%08x return\n",
					wan, lan, rule->ranges[j].text,
					((uint32_t)QOS_MAJOR << 16) | (uint32_t)rule->class_id);
		}
	}
	if (fflush(fp) != 0 || fsync(fd) != 0) {
		fclose(fp);
		unlink(tmp_path);
		return -1;
	}
	fclose(fp);
	if (run_command(load) != 0) {
		set_error(error, error_len, "failed to load nft rules");
		unlink(tmp_path);
		return -1;
	}
	unlink(tmp_path);
	return 0;
}

static unsigned long build_signature(const struct qos_config *config,
				     const struct tm *now,
				     const char *wan, const char *lan, int stale)
{
	unsigned long hash = 5381;
	const unsigned char *bytes = (const unsigned char *)config;
	size_t i;

	for (i = 0; i < sizeof(*config); i++)
		hash = ((hash << 5) + hash) ^ bytes[i];
	for (i = 0; wan[i]; i++)
		hash = ((hash << 5) + hash) ^ (unsigned char)wan[i];
	for (i = 0; lan[i]; i++)
		hash = ((hash << 5) + hash) ^ (unsigned char)lan[i];
	for (i = 0; i < (size_t)config->rule_count; i++)
		hash = ((hash << 5) + hash) ^ (unsigned long)rule_active(&config->rules[i], now);
	hash ^= stale ? 0x9e3779b9UL : 0;
	return hash;
}

static int apply_classes(const struct qos_config *config, const struct tm *now,
			 const char *wan, const char *lan, int *classes,
			 int *class_count, char *error, int error_len)
{
	int i;
	int need_upload = 0;
	int need_download = 0;

	for (i = 0; i < config->user_count; i++) {
		if (!config->users[i].online || !config->users[i].ip[0])
			continue;
		need_upload |= config->users[i].upload_kbps > 0;
		need_download |= config->users[i].download_kbps > 0;
	}
	for (i = 0; i < config->rule_count; i++) {
		if (!rule_active(&config->rules[i], now))
			continue;
		need_upload |= config->rules[i].upload_kbps > 0;
		need_download |= config->rules[i].download_kbps > 0;
	}
	if ((need_upload && ensure_root_qdisc(wan, error, error_len) != 0) ||
	    (need_download && ensure_root_qdisc(lan, error, error_len) != 0))
		return -1;
	for (i = 0; i < config->user_count; i++) {
		const struct qos_user *user = &config->users[i];
		if (!user->online || !user->ip[0])
			continue;
		if (user->upload_kbps > 0 &&
		    replace_class(wan, user->class_id, user->upload_kbps,
				  error, error_len) != 0)
			return -1;
		if (user->download_kbps > 0 &&
		    replace_class(lan, user->class_id, user->download_kbps,
				  error, error_len) != 0)
			return -1;
		classes[(*class_count)++] = user->class_id;
	}
	for (i = 0; i < config->rule_count; i++) {
		const struct qos_rule *rule = &config->rules[i];
		if (!rule_active(rule, now))
			continue;
		if (rule->upload_kbps > 0 &&
		    replace_class(wan, rule->class_id, rule->upload_kbps,
				  error, error_len) != 0)
			return -1;
		if (rule->download_kbps > 0 &&
		    replace_class(lan, rule->class_id, rule->download_kbps,
				  error, error_len) != 0)
			return -1;
		classes[(*class_count)++] = rule->class_id;
	}
	return 0;
}

int qos_reconcile(char *error, int error_len)
{
	struct qos_config config;
	char wan[32] = {0};
	char lan[32] = {0};
	int classes[QOS_MAX_USERS + QOS_MAX_RULES];
	int class_count = 0;
	time_t current = time(NULL);
	struct tm now;
	int stale;
	unsigned long signature;

	memset(&g_status, 0, sizeof(g_status));
	if (qos_config_load(&config, error, error_len) != 0)
		goto failed;
	if (!config.enabled) {
		qos_cleanup();
		g_status.applied = 1;
		snprintf(g_status.message, sizeof(g_status.message), "disabled");
		return 0;
	}
	if (!gateway_mode_enabled()) {
		set_error(error, error_len, "qos is only available in gateway mode");
		goto failed;
	}
	read_client_file();
	stale = g_cached_updated_at <= 0 || current - g_cached_updated_at > 60;
	map_clients(&config, stale);
	if (get_default_wan(wan, sizeof(wan)) != 0) {
		set_error(error, error_len, "default wan interface not found");
		goto failed;
	}
	get_lan_ifname(lan, sizeof(lan));
	if (!valid_ifname(lan) || !strcmp(wan, lan)) {
		set_error(error, error_len, "invalid lan interface");
		goto failed;
	}
	localtime_r(&current, &now);
	signature = build_signature(&config, &now, wan, lan, stale);
	if (g_signature_valid && signature == g_last_signature) {
		g_status.applied = 1;
		goto status;
	}
	if (g_last_wan[0] && (strcmp(g_last_wan, wan) || strcmp(g_last_lan, lan)))
		qos_cleanup();
	g_resources_cleaned = 0;
	if (apply_classes(&config, &now, wan, lan, classes, &class_count,
			  error, error_len) != 0 ||
	    apply_nft(&config, &now, wan, lan, error, error_len) != 0)
		goto failed;
	delete_stale_classes(wan, classes, class_count);
	delete_stale_classes(lan, classes, class_count);
	memcpy(g_previous_classes, classes, class_count * sizeof(classes[0]));
	g_previous_class_count = class_count;
	g_last_signature = signature;
	g_signature_valid = 1;
	snprintf(g_last_wan, sizeof(g_last_wan), "%s", wan);
	snprintf(g_last_lan, sizeof(g_last_lan), "%s", lan);
	g_status.applied = 1;
status:
	g_status.client_data_stale = stale;
	g_status.client_updated_at = g_cached_updated_at;
	snprintf(g_status.wan_ifname, sizeof(g_status.wan_ifname), "%s", wan);
	snprintf(g_status.lan_ifname, sizeof(g_status.lan_ifname), "%s", lan);
	snprintf(g_status.message, sizeof(g_status.message), "applied");
	return 0;
failed:
	g_status.applied = 0;
	snprintf(g_status.message, sizeof(g_status.message), "%s",
		 error && error[0] ? error : "apply failed");
	return -1;
}

static void cleanup_interface(const char *ifname)
{
	char *argv[] = { "tc", "qdisc", "del", "dev", (char *)ifname,
		"root", "handle", "7f00:", NULL };

	if (valid_ifname(ifname) && qdisc_state(ifname) == 1)
		run_command(argv);
}

void qos_cleanup(void)
{
	char *nft_argv[] = { "nft", "delete", "table", "inet", "fwx_qos", NULL };
	char wan[32] = {0};
	char lan[32] = {0};

	if (g_resources_cleaned)
		return;
	run_command(nft_argv);
	cleanup_interface(g_last_wan);
	cleanup_interface(g_last_lan);
	if (!g_last_wan[0] && get_default_wan(wan, sizeof(wan)) == 0)
		cleanup_interface(wan);
	if (!g_last_lan[0]) {
		get_lan_ifname(lan, sizeof(lan));
		cleanup_interface(lan);
	}
	g_last_signature = 0;
	g_signature_valid = 0;
	g_last_wan[0] = '\0';
	g_last_lan[0] = '\0';
	g_previous_class_count = 0;
	g_resources_cleaned = 1;
}

void qos_get_runtime_status(struct qos_runtime_status *status)
{
	*status = g_status;
}
