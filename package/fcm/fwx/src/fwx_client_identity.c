// SPDX-License-Identifier: GPL-2.0-or-later
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/etherdevice.h>
#include <linux/in.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include "fwx_client.h"
#include "fwx_client_identity.h"

enum client_identity_pending {
	IDENTITY_NEED_BRAND = 1 << 0,
	IDENTITY_NEED_OS = 1 << 1,
	IDENTITY_CHECK_ANDROID = 1 << 2,
};

static const struct client_brand_rule client_brand_rules[] = {
	{ "Apple", CLIENT_IDENTITY_MATCH_HOST, "captive.apple.com" },
	{ "Honor", CLIENT_IDENTITY_MATCH_UA, "HONOR" },
	{ "Huawei", CLIENT_IDENTITY_MATCH_UA, "HUAWEI" },
	{ "Xiaomi", CLIENT_IDENTITY_MATCH_UA, "Redmi" },
	{ "Xiaomi", CLIENT_IDENTITY_MATCH_UA, "Xiaomi" },
	{ "OnePlus", CLIENT_IDENTITY_MATCH_UA, "ONEPLUS" },
	{ "Realme", CLIENT_IDENTITY_MATCH_UA, "realme" },
	{ "OPPO", CLIENT_IDENTITY_MATCH_UA, "OPPO" },
	{ "iQOO", CLIENT_IDENTITY_MATCH_UA, "iQOO" },
	{ "Vivo", CLIENT_IDENTITY_MATCH_UA, "vivo" },
	{ "Samsung", CLIENT_IDENTITY_MATCH_UA, "SAMSUNG" },
	{ "Google", CLIENT_IDENTITY_MATCH_UA, "Pixel " },
	{ "Xiaomi", CLIENT_IDENTITY_MATCH_HOST, "connect.rom.miui.com", .uri = CLIENT_PROBE_URI },
	{ "Huawei", CLIENT_IDENTITY_MATCH_HOST, "connectivitycheck.platform.hicloud.com", .uri = CLIENT_PROBE_URI },
	{ "Vivo", CLIENT_IDENTITY_MATCH_HOST, "wifi.vivo.com.cn", .uri = CLIENT_PROBE_URI },
	{ "Samsung", CLIENT_IDENTITY_MATCH_HOST, "connectivity.samsung.com.cn", .uri = CLIENT_PROBE_URI },
	/* AOSP also uses this endpoint. Keep explicit UA matches ahead of it. */
	{ "LG", CLIENT_IDENTITY_MATCH_HOST, "connectivitycheck.gstatic.com", .uri = CLIENT_PROBE_URI },
};

static int client_identity_contains(const char *data, int len, const char *keyword)
{
	size_t size;
	int i;

	if (!data || len <= 0 || !keyword || !keyword[0])
		return 0;
	size = strlen(keyword);
	if (size > len)
		return 0;
	for (i = 0; i <= len - (int)size; i++) {
		if (!memcmp(data + i, keyword, size))
			return 1;
	}
	return 0;
}

static int client_identity_match_host(const char *host, int len,
				      const char *keyword, int http)
{
	int i;

	if (!host || len <= 0 || !keyword || !keyword[0])
		return 0;
	if (http) {
		for (i = 0; i < len; i++) {
			if (host[i] == ':') {
				int j;

				if (i == len - 1)
					return 0;
				for (j = i + 1; j < len; j++) {
					if (host[j] < '0' || host[j] > '9')
						return 0;
				}
				len = i;
				break;
			}
		}
	}
	if (len > 0 && host[len - 1] == '.')
		len--;
	return len > 0 && strlen(keyword) == len &&
	       !strncasecmp(host, keyword, len);
}

unsigned int client_identity_window_remaining(unsigned long created)
{
	unsigned long now = jiffies;
	unsigned long deadline = created + CLIENT_IDENTITY_WINDOW_SECONDS * HZ;

	if (time_after_eq(now, deadline))
		return 0;
	return DIV_ROUND_UP(deadline - now, HZ);
}

void client_identity_get_snapshot(const struct af_client_info *client,
				  struct client_identity_snapshot *snapshot)
{
	snapshot->pending = 0;
	if (!CLIENT_IDENTITY_ENABLED)
		return;
	memcpy(snapshot->mac, client->mac, ETH_ALEN);
	snapshot->create_jiffies = client->create_jiffies;
	if (!client_identity_window_remaining(client->create_jiffies))
		return;
	if (!client->identity.brand)
		snapshot->pending |= IDENTITY_NEED_BRAND;
	if (!client->identity.os)
		snapshot->pending |= IDENTITY_NEED_OS;
	else if (!strcmp(client->identity.os, "linux"))
		snapshot->pending |= IDENTITY_CHECK_ANDROID;
}

static enum client_identity_source
client_identity_match_rule(const struct client_brand_rule *rule,
			   const flow_info_t *flow)
{
	if (!rule->brand || !rule->brand[0] ||
	    !rule->keyword || !rule->keyword[0])
		return CLIENT_IDENTITY_SOURCE_NONE;
	switch (rule->match_type) {
	case CLIENT_IDENTITY_MATCH_UA:
		if (flow->http.match && client_identity_contains(flow->http.ua_pos,
		    flow->http.ua_len, rule->keyword))
			return CLIENT_IDENTITY_SOURCE_UA;
		break;
	case CLIENT_IDENTITY_MATCH_URI:
		if (flow->http.match && client_identity_contains(flow->http.uri_pos,
		    flow->http.uri_len, rule->keyword))
			return CLIENT_IDENTITY_SOURCE_URI;
		break;
	case CLIENT_IDENTITY_MATCH_HOST:
		if (flow->http.match) {
			if (!client_identity_match_host(flow->http.host_pos,
			    flow->http.host_len, rule->keyword, 1))
				break;
			if (!rule->uri || !rule->uri[0])
				return CLIENT_IDENTITY_SOURCE_HTTP_HOST;
			if (client_identity_contains(flow->http.uri_pos,
			    flow->http.uri_len, rule->uri))
				return CLIENT_IDENTITY_SOURCE_HTTP_HOST_URI;
			break;
		}
		/* SNI alone cannot satisfy a required HTTP URI. */
		if (rule->uri && rule->uri[0])
			break;
		if (flow->https.match && client_identity_match_host(flow->https.url_pos,
		    flow->https.url_len, rule->keyword, 0))
			return CLIENT_IDENTITY_SOURCE_TLS_SNI;
		break;
	default:
		break;
	}
	return CLIENT_IDENTITY_SOURCE_NONE;
}

static const char *client_identity_match_os(const flow_info_t *flow, int pending)
{
	const char *ua = flow->http.ua_pos;
	int len = flow->http.ua_len;
	static const struct {
		const char *keyword;
		const char *os;
	} rules[] = {
		{ "Windows Phone", "windows" },
		{ "iPhone", "ios" },
		{ "iPad", "ios" },
		{ "iPod", "ios" },
		{ "Windows NT", "windows" },
		{ "CrOS", "chromeos" },
		{ "Macintosh", "macos" },
		{ "Mac OS X", "macos" },
		{ "Linux", "linux" },
	};
	int i;

	if (!flow->http.match || !ua || len <= 0)
		return NULL;
	/* A generic Linux probe can precede the Android UA on a different host. */
	if (client_identity_contains(ua, len, "Android"))
		return "android";
	if (pending & IDENTITY_CHECK_ANDROID)
		return NULL;
	for (i = 0; i < ARRAY_SIZE(rules); i++) {
		if (client_identity_contains(ua, len, rules[i].keyword))
			return rules[i].os;
	}
	return NULL;
}

void client_identity_observe(const struct client_identity_snapshot *snapshot,
			     const flow_info_t *flow)
{
	const char *brand = NULL;
	const char *os = NULL;
	enum client_identity_source source = CLIENT_IDENTITY_SOURCE_NONE;
	af_client_info_t *client;
	int i;

	if (!CLIENT_IDENTITY_ENABLED || !snapshot->pending ||
	    flow->l4_protocol != IPPROTO_TCP ||
	    (!flow->http.match && !flow->https.match) ||
	    !client_identity_window_remaining(snapshot->create_jiffies))
		return;
	if (snapshot->pending & (IDENTITY_NEED_OS | IDENTITY_CHECK_ANDROID))
		os = client_identity_match_os(flow, snapshot->pending);
	if (snapshot->pending & IDENTITY_NEED_BRAND) {
		for (i = 0; i < ARRAY_SIZE(client_brand_rules); i++) {
			source = client_identity_match_rule(&client_brand_rules[i], flow);
			if (source != CLIENT_IDENTITY_SOURCE_NONE) {
				brand = client_brand_rules[i].brand;
				break;
			}
		}
	}
	if (!brand && !os)
		return;
	AF_CLIENT_LOCK_W();
	client = find_af_client((unsigned char *)snapshot->mac);
	if (client && client->create_jiffies == snapshot->create_jiffies &&
	    client_identity_window_remaining(client->create_jiffies)) {
		if (!client->identity.brand && brand) {
			client->identity.brand = brand;
			client->identity.brand_source = source;
		}
		if (os && (!client->identity.os ||
		    (!strcmp(client->identity.os, "linux") && !strcmp(os, "android"))))
			client->identity.os = os;
	}
	AF_CLIENT_UNLOCK_W();
}

const char *client_identity_source_name(enum client_identity_source source)
{
	switch (source) {
	case CLIENT_IDENTITY_SOURCE_UA:
		return "ua";
	case CLIENT_IDENTITY_SOURCE_URI:
		return "uri";
	case CLIENT_IDENTITY_SOURCE_HTTP_HOST:
		return "http_host";
	case CLIENT_IDENTITY_SOURCE_HTTP_HOST_URI:
		return "http_host_uri";
	case CLIENT_IDENTITY_SOURCE_TLS_SNI:
		return "tls_sni";
	default:
		return "none";
	}
}
