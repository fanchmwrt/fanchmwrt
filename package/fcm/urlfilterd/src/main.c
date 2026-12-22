// SPDX-License-Identifier: GPL-2.0-or-later
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>
#include "urlfilter.h"

int urlfilter_log_level = 1;
static volatile sig_atomic_t reload_requested;
static struct uloop_timeout timer;
static void handle_signal(int signal_number)
{
    if (signal_number == SIGUSR1 || signal_number == SIGHUP) reload_requested = 1;
    else if (signal_number == SIGUSR2) urlfilter_log_level = (urlfilter_log_level + 1) % 4;
    else uloop_end();
}
static void reload_config(void)
{
    char error[URLFILTER_ERROR_LEN] = "invalid configuration";
    struct json_object *config = urlfilter_config_load(error);
    if (!config) {
        snprintf(urlfilter_error, sizeof(urlfilter_error), "%s", error);
        syslog(LOG_ERR, "%s", error);
        return;
    }
    if (urlfilter_config) json_object_put(urlfilter_config);
    urlfilter_config = config;
    urlfilter_apply(1);
}
static void tick(struct uloop_timeout *timeout)
{
    char before[URLFILTER_ERROR_LEN];
    snprintf(before, sizeof(before), "%s", urlfilter_error);
    if (reload_requested) { reload_requested = 0; reload_config(); }
    else urlfilter_apply(0);
    if (strcmp(before, urlfilter_error) && urlfilter_error[0]) syslog(LOG_WARNING, "%s", urlfilter_error);
    if (urlfilter_log_level >= 2) syslog(LOG_INFO, "timer: applied=%d, %s", urlfilter_applied, urlfilter_error);
    uloop_timeout_set(timeout, 5000);
}
int main(void)
{
    int result = 1;
    openlog("urlfilterd", LOG_PID, LOG_DAEMON);
    if (uloop_init()) goto done;
    signal(SIGTERM, handle_signal);
    signal(SIGINT, handle_signal);
    signal(SIGUSR1, handle_signal);
    signal(SIGHUP, handle_signal);
    signal(SIGUSR2, handle_signal);
    reload_config();
    if (urlfilter_ubus_init()) goto cleanup;
    timer.cb = tick;
    uloop_timeout_set(&timer, 5000);
    syslog(LOG_INFO, "started, independent scheduler interval=5s");
    uloop_run();
    result = 0;
cleanup:
    uloop_timeout_cancel(&timer);
    urlfilter_cloud_done();
    urlfilter_disable();
    if (urlfilter_bus) ubus_free(urlfilter_bus);
    if (urlfilter_config) json_object_put(urlfilter_config);
    uloop_done();
done:
    closelog();
    return result;
}
