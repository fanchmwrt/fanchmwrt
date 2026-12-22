// SPDX-License-Identifier: GPL-2.0-or-later
/* 
 * Copyright(c) 2026 destan19(TT) <www.fanchmwrt.com>  
*/
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/version.h>
#include <linux/seq_file.h>
#include <linux/list.h>
#include <linux/sysctl.h>
#include <linux/netdevice.h>
#include <linux/seqlock.h>
#include <linux/mutex.h>
#include "fwx.h"
#include "fwx_log.h"
#include "fwx_mac_filter.h"
#include "fwx_app_filter.h"
#include "fwx_client.h"
int af_log_lvl = 0;
int fwx_test_mode = 0;
int identity_debug;

int g_record_enable = 0;
int g_by_pass_accl = 1;
int g_user_mode = 0;
int af_work_mode = AF_MODE_GATEWAY;
unsigned int fwx_lan_ip = 0;
unsigned int fwx_lan_mask = 0;
int g_tcp_rst = 1;
int g_dns_filter = 1;
static int flag_min;
static int flag_max = 1;
int g_feature_init = 0;
char g_fwx_version[64] = FWX_VERSION;
int g_feature_count = 0;
char g_record_whitelist[1024] = {0};

#define MAX_LAN_INTERFACES 16
struct lan_interfaces {
	unsigned int count;
	char names[MAX_LAN_INTERFACES][IFNAMSIZ];
};

static struct lan_interfaces lan_devices = { .count = 1, .names = { "br-lan" } };
static DEFINE_SEQLOCK(lan_lock);
static DEFINE_MUTEX(lan_config_mutex);
static char lan_names[MAX_LAN_INTERFACES * IFNAMSIZ + 2] = "br-lan";

bool fwx_is_lan_device(const char *name)
{
	unsigned int seq, i, count;
	bool found;

	do {
		seq = read_seqbegin(&lan_lock);
		count = READ_ONCE(lan_devices.count);
		found = false;
		for (i = 0; i < count; i++) {
			if (!strncmp(name, lan_devices.names[i], IFNAMSIZ)) {
				found = true;
				break;
			}
		}
	} while (read_seqretry(&lan_lock, seq));
	return found;
}

static int parse_lan_names(char *input, struct lan_interfaces *next)
{
	char *name;
	unsigned int i;

	while ((name = strsep(&input, ",")) != NULL) {
		if (!*name || strlen(name) >= IFNAMSIZ || !strcmp(name, "lo") ||
		    !strcmp(name, ".") || !strcmp(name, "..") ||
		    strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.:-") != strlen(name))
			return -EINVAL;
		for (i = 0; i < next->count; i++)
			if (!strcmp(name, next->names[i]))
				break;
		if (i < next->count)
			continue;
		if (next->count == MAX_LAN_INTERFACES)
			return -E2BIG;
		memcpy(next->names[next->count], name, strlen(name) + 1);
		next->count++;
	}
	return next->count ? 0 : -EINVAL;
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 12, 0)
static int lan_handler(struct ctl_table *table, int write,
#else
static int lan_handler(const struct ctl_table *table, int write,
#endif
		       void *buffer, size_t *lenp, loff_t *ppos)
{
	struct ctl_table tmp = *table;
	struct lan_interfaces next = {0};
	char input[sizeof(lan_names)] = {0};
	bool legacy = !strcmp(table->procname, "lan_ifname");
	unsigned int i, used = 0;
	int ret;

	mutex_lock(&lan_config_mutex);
	if (!write) {
		tmp.data = legacy ? lan_devices.names[0] : lan_names;
		ret = proc_dostring(&tmp, write, buffer, lenp, ppos);
		goto out;
	}
	if (*ppos || *lenp >= sizeof(input)) {
		ret = -EINVAL;
		goto out;
	}
	tmp.data = input;
	tmp.maxlen = sizeof(input);
	ret = proc_dostring(&tmp, write, buffer, lenp, ppos);
	if (ret)
		goto out;
	ret = parse_lan_names(input, &next);
	if (ret || (legacy && next.count != 1)) {
		ret = -EINVAL;
		goto out;
	}
	write_seqlock_bh(&lan_lock);
	lan_devices = next;
	write_sequnlock_bh(&lan_lock);
	for (i = 0; i < next.count; i++)
		used += scnprintf(lan_names + used, sizeof(lan_names) - used,
				  "%s%s", i ? "," : "", next.names[i]);
out:
	mutex_unlock(&lan_config_mutex);
	return ret;
}

#if (LINUX_VERSION_CODE < KERNEL_VERSION(6, 12, 0))
static int fwx_proc_record_whitelist_handler(struct ctl_table *table, int write,
					      void *buffer, size_t *lenp, loff_t *ppos)
#else
static int fwx_proc_record_whitelist_handler(const struct ctl_table *table, int write,
					      void *buffer, size_t *lenp, loff_t *ppos)
#endif
{
	int ret = 0;

	ret = proc_dostring(table, write, buffer, lenp, ppos);
	if (ret || !write) {
		return ret;
	}

	fwx_set_record_whitelist(g_record_whitelist);
	return ret;
}

static struct ctl_table fwx_table[] = {
	{
		.procname	= "debug",
		.data		= &af_log_lvl,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "feature_init",
		.data		= &g_feature_init,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "version",
		.data		= g_fwx_version,
		.maxlen 	= 64,
		.mode		= 0444,
		.proc_handler = proc_dostring,
	},
	{
		.procname	= "feature_count",
		.data		= &g_feature_count,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "test_mode",
		.data		= &fwx_test_mode,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "identity_debug",
		.data		= &identity_debug,
		.maxlen		= sizeof(int),
		.mode		= 0644,
		.proc_handler	= proc_dointvec_minmax,
		.extra1		= &flag_min,
		.extra2		= &flag_max,
	},
	{
		.procname	= "appfilter_enable",
		.data		= &g_appfilter_enable,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "macfilter_enable",
		.data		= &g_mac_filter_enable,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "by_pass_accl",
		.data		= &g_by_pass_accl,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "tcp_rst",
		.data		= &g_tcp_rst,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "dns_filter",
		.data		= &g_dns_filter,
		.maxlen		= sizeof(g_dns_filter),
		.mode		= 0644,
		.proc_handler	= proc_dointvec_minmax,
		.extra1		= &flag_min,
		.extra2		= &flag_max,
	},
	{
		.procname	= "lan_ifname",
		.data		= lan_devices.names[0],
		.maxlen		= IFNAMSIZ,
		.mode		= 0644,
		.proc_handler	= lan_handler,
	},
	{
		.procname	= "lan_ifname_list",
		.data		= lan_names,
		.maxlen		= sizeof(lan_names),
		.mode		= 0644,
		.proc_handler	= lan_handler,
	},
	{
		.procname	= "record_enable",
		.data		= &g_record_enable,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "record_whitelist",
		.data		= g_record_whitelist,
		.maxlen 	= sizeof(g_record_whitelist),
		.mode		= 0666,
		.proc_handler	= fwx_proc_record_whitelist_handler,
	},
	{
		.procname	= "user_mode",
		.data		= &g_user_mode,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "work_mode",
		.data		= &af_work_mode,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "lan_ip",
		.data		= &fwx_lan_ip,
		.maxlen = 	sizeof(unsigned int),
		.mode		= 0666,
		.proc_handler	= proc_douintvec,
	},
	{
		.procname = "lan_mask",
		.data = &fwx_lan_mask,
		.maxlen = sizeof(unsigned int),
		.mode = 0666,
		.proc_handler = proc_douintvec,
	},
	{
		.procname	= "max_app_report_count",
		.data		= &g_max_app_report_count,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
	{
		.procname	= "min_http_match_count",
		.data		= &g_min_http_match_count,
		.maxlen 	= sizeof(int),
		.mode		= 0666,
		.proc_handler	= proc_dointvec,
	},
		
#if (LINUX_VERSION_CODE < KERNEL_VERSION(6, 12, 0))
	{
	}
#endif
};
#define FWX_SYS_PROC_DIR "fwx"

static struct ctl_table fwx_root_table[] = {
	{
		.procname	= FWX_SYS_PROC_DIR,
		.mode		= 0555,
#if (LINUX_VERSION_CODE < KERNEL_VERSION(6, 4, 0))
		.child		= fwx_table,
#endif
	},
	{}
};
static struct ctl_table_header *fwx_table_header;


static int af_init_log_sysctl(void)
{
#if (LINUX_VERSION_CODE < KERNEL_VERSION(6, 4, 0))
		fwx_table_header = register_sysctl_table(fwx_root_table);
#else
	fwx_table_header = register_sysctl(FWX_SYS_PROC_DIR, fwx_table);
#endif
	if (fwx_table_header == NULL){
		printk("init log sysctl...failed\n");
		return -ENOMEM;
	}
	return 0;
}

static int af_fini_log_sysctl(void)
{
	if (fwx_table_header)
		unregister_sysctl_table(fwx_table_header);
	return 0;
}

int af_log_init(void){
	af_init_log_sysctl();
	return 0;
}

int af_log_exit(void){
	af_fini_log_sysctl();
	return 0;
}
