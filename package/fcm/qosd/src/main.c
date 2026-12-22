#include <signal.h>
#include <stdio.h>
#include <libubox/uloop.h>
#include "qos.h"

static struct uloop_timeout g_qos_timer;

static void qos_timer_handler(struct uloop_timeout *timeout)
{
	char error[QOS_ERROR_LEN] = {0};

	(void)timeout;
	if (qos_reconcile(error, sizeof(error)) != 0)
		fprintf(stderr, "qosd: %s\n", error[0] ? error : "reconcile failed");
	uloop_timeout_set(&g_qos_timer, 5000);
}

static void qos_signal_handler(int signal_number)
{
	(void)signal_number;
	uloop_end();
}

int main(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	signal(SIGTERM, qos_signal_handler);
	signal(SIGINT, qos_signal_handler);
	if (uloop_init() != 0)
		return 1;
	if (qos_ubus_init() != 0) {
		uloop_done();
		return 1;
	}
	qos_cleanup();
	g_qos_timer.cb = qos_timer_handler;
	uloop_timeout_set(&g_qos_timer, 100);
	uloop_run();
	uloop_timeout_cancel(&g_qos_timer);
	qos_cleanup();
	qos_ubus_done();
	uloop_done();
	return 0;
}
