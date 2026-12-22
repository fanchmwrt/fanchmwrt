// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef __CLIENT_IDENTITY_H__
#define __CLIENT_IDENTITY_H__

#include "fwx.h"

#define CLIENT_IDENTITY_ENABLED 1
#define CLIENT_IDENTITY_WINDOW_SECONDS 180
#define CLIENT_IDENTITY_MODEL_LEN 64
#define CLIENT_PROBE_URI "/generate_204"

enum client_identity_match_type {
	CLIENT_IDENTITY_MATCH_UA,
	CLIENT_IDENTITY_MATCH_URI,
	CLIENT_IDENTITY_MATCH_HOST,
};

enum client_identity_source {
	CLIENT_IDENTITY_SOURCE_NONE,
	CLIENT_IDENTITY_SOURCE_UA,
	CLIENT_IDENTITY_SOURCE_URI,
	CLIENT_IDENTITY_SOURCE_HTTP_HOST,
	CLIENT_IDENTITY_SOURCE_TLS_SNI,
	CLIENT_IDENTITY_SOURCE_HTTP_HOST_URI,
};

struct client_brand_rule {
	const char *brand;
	enum client_identity_match_type match_type;
	const char *keyword;
	const char *uri; /* Optional URI keyword for a HOST rule. */
};

struct client_identity {
	const char *brand;
	const char *os;
	char model[CLIENT_IDENTITY_MODEL_LEN];
	enum client_identity_source brand_source;
};

struct client_identity_snapshot {
	unsigned char mac[6];
	unsigned long create_jiffies;
	int pending;
};

struct af_client_info;
unsigned int client_identity_window_remaining(unsigned long created);
void client_identity_get_snapshot(const struct af_client_info *client,
				  struct client_identity_snapshot *snapshot);
void client_identity_observe(const struct client_identity_snapshot *snapshot,
			     const flow_info_t *flow);
const char *client_identity_source_name(enum client_identity_source source);

#endif
