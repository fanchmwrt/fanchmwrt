// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright(c) 2026 destan19(TT) <www.fanchmwrt.com>
*/
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <ctype.h>
#include <json-c/json.h>
#include <uci.h>
#include "fwx.h"
#include "fwx_wireless.h"
#include "network_internal.h"

static int valid_iwinfo_device_name(const char *device)
{
    size_t i = 0;

    if (!device || !device[0]) {
        return 0;
    }

    for (i = 0; device[i]; i++) {
        if (!isalnum((unsigned char)device[i]) && device[i] != '_' && device[i] != '-' && device[i] != '.') {
            return 0;
        }
    }

    return 1;
}

static char *get_command_output(const char *cmd)
{
    FILE *fp = NULL;
    char *buf = NULL;
    size_t buf_size = 4096;
    size_t total_read = 0;

    if (!cmd || !cmd[0]) {
        return NULL;
    }

    fp = popen(cmd, "r");
    if (!fp) {
        return NULL;
    }

    buf = (char *)calloc(1, buf_size);
    if (!buf) {
        pclose(fp);
        return NULL;
    }

    while (!feof(fp)) {
        size_t remain = buf_size - total_read - 1;
        size_t n_read = 0;
        if (remain < 512) {
            char *new_buf = NULL;
            buf_size *= 2;
            new_buf = (char *)realloc(buf, buf_size);
            if (!new_buf) {
                free(buf);
                pclose(fp);
                return NULL;
            }
            buf = new_buf;
            remain = buf_size - total_read - 1;
        }

        n_read = fread(buf + total_read, 1, remain, fp);
        total_read += n_read;
        if (ferror(fp)) {
            free(buf);
            pclose(fp);
            return NULL;
        }
    }

    pclose(fp);
    if (!total_read) {
        free(buf);
        return NULL;
    }

    buf[total_read] = '\0';
    return buf;
}

static struct json_object *get_command_json(const char *cmd)
{
    char *output = NULL;
    struct json_object *obj = NULL;

    output = get_command_output(cmd);
    if (!output) {
        return NULL;
    }

    obj = json_tokener_parse(output);
    free(output);
    return obj;
}


static const char *format_band_label(const char *band, const char *hwmode, char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return "Unknown";
    }

    if (band && band[0] != '\0') {
        if (strcmp(band, "2g") == 0) {
            snprintf(buf, buf_len, "2.4G");
        } else if (strcmp(band, "5g") == 0) {
            snprintf(buf, buf_len, "5G");
        } else if (strcmp(band, "6g") == 0) {
            snprintf(buf, buf_len, "6G");
        } else if (strcmp(band, "60g") == 0) {
            snprintf(buf, buf_len, "60G");
        } else {
            snprintf(buf, buf_len, "%s", band);
        }

        return buf;
    }

    if (hwmode && hwmode[0] != '\0') {
        if (strstr(hwmode, "11ad") || strstr(hwmode, "11ay")) {
            snprintf(buf, buf_len, "60G");
        } else if (strstr(hwmode, "11a")) {
            snprintf(buf, buf_len, "5G");
        } else {
            snprintf(buf, buf_len, "2.4G");
        }

        return buf;
    }

    snprintf(buf, buf_len, "Unknown");
    return buf;
}

static int parse_hidden_value(const char *hidden)
{
    if (!hidden) {
        return 0;
    }

    if (strcmp(hidden, "1") == 0 ||
        strcasecmp(hidden, "true") == 0 ||
        strcasecmp(hidden, "yes") == 0 ||
        strcasecmp(hidden, "on") == 0) {
        return 1;
    }

    return 0;
}

static int json_to_bool(struct json_object *obj, int default_value)
{
    enum json_type type;
    const char *val_str = NULL;

    if (!obj) {
        return default_value;
    }

    type = json_object_get_type(obj);
    if (type == json_type_boolean || type == json_type_int) {
        return json_object_get_int(obj) ? 1 : 0;
    }

    if (type == json_type_string) {
        val_str = json_object_get_string(obj);
        return parse_hidden_value(val_str);
    }

    return default_value;
}

static int is_open_encryption(const char *encryption)
{
    if (!encryption || encryption[0] == '\0') {
        return 1;
    }

    if (strcmp(encryption, "none") == 0) {
        return 1;
    }

    if (strncmp(encryption, "owe", 3) == 0) {
        return 1;
    }

    return 0;
}

static int wireless_security_features(void)
{
    int features = 0;
    if (access("/usr/sbin/hostapd", X_OK) == 0) {
        features = 1;
        if (system("/usr/sbin/hostapd -vsae >/dev/null 2>&1") == 0) {
            features |= 2;
        }
        if (system("/usr/sbin/hostapd -vowe >/dev/null 2>&1") == 0) {
            features |= 4;
        }
    }
    return features;
}

static int wireless_acs_supported(void)
{
    return access("/usr/sbin/hostapd", X_OK) == 0 &&
        system("/usr/sbin/hostapd -vacs >/dev/null 2>&1") == 0;
}

static struct json_object *get_iwinfo_results(const char *method, const char *device)
{
    char cmd[192] = {0};
    struct json_object *root = NULL;
    struct json_object *results = NULL;

    if (!method || !valid_iwinfo_device_name(method) || !valid_iwinfo_device_name(device)) {
        return NULL;
    }

    snprintf(cmd, sizeof(cmd), "ubus call iwinfo %s '{\"device\":\"%s\"}' 2>/dev/null", method, device);
    root = get_command_json(cmd);
    if (!root) {
        return NULL;
    }

    if (json_object_is_type(root, json_type_array)) {
        return root;
    }

    if (json_object_object_get_ex(root, "results", &results) && results &&
        json_object_is_type(results, json_type_array)) {
        json_object_get(results);
        json_object_put(root);
        return results;
    }

    json_object_put(root);
    return NULL;
}

static void add_choice_object(struct json_object *list, const char *value, const char *label, int available, int no_outdoor)
{
    struct json_object *obj = NULL;

    if (!list || !value || !label) {
        return;
    }

    obj = json_object_new_object();
    if (!obj) {
        return;
    }

    json_object_object_add(obj, "value", json_object_new_string(value));
    json_object_object_add(obj, "label", json_object_new_string(label));
    json_object_object_add(obj, "available", json_object_new_boolean(available));
    if (no_outdoor) {
        json_object_object_add(obj, "no_outdoor", json_object_new_boolean(1));
    }
    json_object_array_add(list, obj);
}

static const char *htmode_family_from_value(const char *htmode, const char *hwmode, char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return "";
    }

    buf[0] = '\0';
    if (htmode && !strncmp(htmode, "EHT", 3)) snprintf(buf, buf_len, "be");
    else if (htmode && !strncmp(htmode, "HE", 2)) snprintf(buf, buf_len, "ax");
    else if (htmode && !strncmp(htmode, "VHT", 3)) snprintf(buf, buf_len, "ac");
    else if (htmode && !strncmp(htmode, "HT", 2)) snprintf(buf, buf_len, "n");
    else if (hwmode && (!strcmp(hwmode, "11a") || !strcmp(hwmode, "11b") || !strcmp(hwmode, "11g"))) snprintf(buf, buf_len, "legacy");
    else if (hwmode && hwmode[0]) snprintf(buf, buf_len, "%s", hwmode);

    return buf;
}

static struct json_object *get_radio_info_iwinfo(const char *radio_name);

static const char *get_current_radio_hwmode(const char *radio_name, const char *htmode,
                                            const char *uci_hwmode, char *buf, size_t buf_len)
{
    struct json_object *iwinfo = NULL;
    struct json_object *hwmode_obj = NULL;

    if (!buf || buf_len == 0) {
        return "";
    }

    htmode_family_from_value(htmode, uci_hwmode, buf, buf_len);
    if (buf[0]) {
        return buf;
    }

    iwinfo = get_radio_info_iwinfo(radio_name);
    if (iwinfo && json_object_object_get_ex(iwinfo, "hwmode", &hwmode_obj) && hwmode_obj) {
        snprintf(buf, buf_len, "%s", json_object_get_string(hwmode_obj));
    }
    if (iwinfo) {
        json_object_put(iwinfo);
    }

    return buf;
}

static void add_htmode_choice(struct json_object *list, const char *value, const char *label,
                              struct json_object *htmodes)
{
    int available = 0;
    int i = 0;

    if (!list || !value || !label) {
        return;
    }

    if (!value[0]) {
        add_choice_object(list, value, label, 1, 0);
        return;
    }

    if (htmodes && json_object_is_type(htmodes, json_type_array)) {
        for (i = 0; i < json_object_array_length(htmodes); i++) {
            struct json_object *mode_obj = json_object_array_get_idx(htmodes, i);
            const char *mode = mode_obj ? json_object_get_string(mode_obj) : NULL;
            if (mode && strcmp(mode, value) == 0) {
                available = 1;
                break;
            }
        }
    }

    if (available) {
        add_choice_object(list, value, label, 1, 0);
    }
}

static struct json_object *build_iwinfo_country_list(const char *radio_name)
{
    struct json_object *countries = NULL;
    struct json_object *results = NULL;
    int i = 0;

    countries = json_object_new_array();
    if (!countries) {
        return NULL;
    }
    add_choice_object(countries, "", "driver default", 1, 0);

    results = get_iwinfo_results("countrylist", radio_name);
    if (!results) {
        return countries;
    }

    for (i = 0; i < json_object_array_length(results); i++) {
        struct json_object *item = json_object_array_get_idx(results, i);
        struct json_object *iso_obj = NULL;
        struct json_object *country_obj = NULL;
        const char *iso = NULL;
        const char *country = NULL;
        char label[96] = {0};

        if (!item || !json_object_is_type(item, json_type_object)) {
            continue;
        }
        if (!json_object_object_get_ex(item, "iso3166", &iso_obj) || !iso_obj) {
            continue;
        }

        iso = json_object_get_string(iso_obj);
        if (!iso || !iso[0]) {
            continue;
        }
        if (json_object_object_get_ex(item, "country", &country_obj) && country_obj) {
            country = json_object_get_string(country_obj);
        }

        snprintf(label, sizeof(label), "%s%s%s", iso, country && country[0] ? " - " : "", country && country[0] ? country : "");
        add_choice_object(countries, iso, label, 1, 0);
    }

    json_object_put(results);
    return countries;
}

static struct json_object *build_iwinfo_channel_list(const char *radio_name, const char *current_band)
{
    struct json_object *channels = NULL;
    struct json_object *results = NULL;
    int acs = wireless_acs_supported();
    int i = 0;

    channels = json_object_new_array();
    if (!channels) {
        return NULL;
    }
    if (acs) {
        add_choice_object(channels, "auto", "auto", 1, 0);
    }

    results = get_iwinfo_results("freqlist", radio_name);
    if (!results) {
        return channels;
    }

    for (i = 0; i < json_object_array_length(results); i++) {
        struct json_object *item = json_object_array_get_idx(results, i);
        struct json_object *band_obj = NULL, *channel_obj = NULL, *mhz_obj = NULL;
        struct json_object *restricted_obj = NULL, *no_ir_obj = NULL, *no_outdoor_obj = NULL;
        const char *band_key = NULL;
        char expected_band[8] = {0};
        char value[16] = {0};
        char label[48] = {0};
        int channel = 0, mhz = 0, restricted = 0, no_ir = 0, no_outdoor = 0;

        if (!item || !json_object_is_type(item, json_type_object)) {
            continue;
        }
        if (!json_object_object_get_ex(item, "band", &band_obj) || !band_obj ||
            !json_object_object_get_ex(item, "channel", &channel_obj) || !channel_obj) {
            continue;
        }

        snprintf(expected_band, sizeof(expected_band), "%dg", json_object_get_int(band_obj));
        band_key = current_band ? current_band : "";
        if (band_key[0] && strcmp(band_key, expected_band) != 0) {
            continue;
        }

        channel = json_object_get_int(channel_obj);
        json_object_object_get_ex(item, "mhz", &mhz_obj);
        mhz = mhz_obj ? json_object_get_int(mhz_obj) : 0;
        json_object_object_get_ex(item, "restricted", &restricted_obj);
        restricted = restricted_obj ? json_object_get_boolean(restricted_obj) : 0;
        json_object_object_get_ex(item, "no_ir", &no_ir_obj);
        no_ir = no_ir_obj ? json_object_get_boolean(no_ir_obj) : 0;
        json_object_object_get_ex(item, "no_outdoor", &no_outdoor_obj);
        no_outdoor = no_outdoor_obj ? json_object_get_boolean(no_outdoor_obj) : 0;

        snprintf(value, sizeof(value), "%d", channel);
        if (mhz > 0) {
            snprintf(label, sizeof(label), "%d (%d MHz)", channel, mhz);
        } else {
            snprintf(label, sizeof(label), "%d", channel);
        }
        add_choice_object(channels, value, label, !(restricted && no_ir), no_outdoor);
    }

    json_object_put(results);
    return channels;
}

static struct json_object *get_radio_status_iwinfo(const char *radio_name)
{
    struct json_object *status = NULL;
    struct json_object *radio = NULL;
    struct json_object *iwinfo = NULL;

    if (!valid_iwinfo_device_name(radio_name)) {
        return NULL;
    }

    status = get_command_json("ubus call network.wireless status 2>/dev/null");
    if (!status) {
        return NULL;
    }

    if (json_object_object_get_ex(status, radio_name, &radio) && radio &&
        json_object_is_type(radio, json_type_object) &&
        json_object_object_get_ex(radio, "iwinfo", &iwinfo) && iwinfo &&
        json_object_is_type(iwinfo, json_type_object)) {
        json_object_get(iwinfo);
        json_object_put(status);
        return iwinfo;
    }

    json_object_put(status);
    return NULL;
}

static struct json_object *get_radio_info_iwinfo(const char *radio_name)
{
    char cmd[192] = {0};

    if (!valid_iwinfo_device_name(radio_name)) {
        return NULL;
    }

    snprintf(cmd, sizeof(cmd), "ubus call iwinfo info '{\"device\":\"%s\"}' 2>/dev/null", radio_name);
    return get_command_json(cmd);
}

static struct json_object *build_iwinfo_htmode_list(const char *radio_name)
{
    struct json_object *list = NULL;
    struct json_object *iwinfo = NULL;
    struct json_object *htmodes = NULL;

    list = json_object_new_array();
    if (!list) {
        return NULL;
    }

    iwinfo = get_radio_status_iwinfo(radio_name);
    if (iwinfo) {
        json_object_object_get_ex(iwinfo, "htmodes", &htmodes);
    }
    if (!htmodes || !json_object_is_type(htmodes, json_type_array) || json_object_array_length(htmodes) == 0) {
        if (iwinfo) {
            json_object_put(iwinfo);
            htmodes = NULL;
        }
        iwinfo = get_radio_info_iwinfo(radio_name);
        if (iwinfo) {
            json_object_object_get_ex(iwinfo, "htmodes", &htmodes);
        }
    }

    add_htmode_choice(list, "", "auto", NULL);
    add_htmode_choice(list, "HT20", "20 MHz", htmodes);
    add_htmode_choice(list, "HT40", "40 MHz", htmodes);
    add_htmode_choice(list, "VHT20", "20 MHz", htmodes);
    add_htmode_choice(list, "VHT40", "40 MHz", htmodes);
    add_htmode_choice(list, "VHT80", "80 MHz", htmodes);
    add_htmode_choice(list, "VHT80+80", "80+80 MHz", htmodes);
    add_htmode_choice(list, "VHT160", "160 MHz", htmodes);
    add_htmode_choice(list, "HE20", "20 MHz", htmodes);
    add_htmode_choice(list, "HE40", "40 MHz", htmodes);
    add_htmode_choice(list, "HE80", "80 MHz", htmodes);
    add_htmode_choice(list, "HE80+80", "80+80 MHz", htmodes);
    add_htmode_choice(list, "HE160", "160 MHz", htmodes);
    add_htmode_choice(list, "EHT20", "20 MHz", htmodes);
    add_htmode_choice(list, "EHT40", "40 MHz", htmodes);
    add_htmode_choice(list, "EHT80", "80 MHz", htmodes);
    add_htmode_choice(list, "EHT160", "160 MHz", htmodes);
    add_htmode_choice(list, "EHT320", "320 MHz", htmodes);

    if (iwinfo) {
        json_object_put(iwinfo);
    }
    return list;
}

static struct json_object *build_iwinfo_string_array(const char *radio_name, const char *name)
{
    struct json_object *list = NULL;
    struct json_object *iwinfo = NULL;
    struct json_object *values = NULL;
    int i = 0;

    list = json_object_new_array();
    if (!list) {
        return NULL;
    }

    iwinfo = get_radio_status_iwinfo(radio_name);
    if (!iwinfo) {
        iwinfo = get_radio_info_iwinfo(radio_name);
    }
    if (!iwinfo) {
        return list;
    }

    if (json_object_object_get_ex(iwinfo, name, &values) && values &&
        json_object_is_type(values, json_type_array)) {
        for (i = 0; i < json_object_array_length(values); i++) {
            struct json_object *value = json_object_array_get_idx(values, i);
            const char *str = value ? json_object_get_string(value) : NULL;
            if (str && str[0]) {
                json_object_array_add(list, json_object_new_string(str));
            }
        }
    }

    json_object_put(iwinfo);
    return list;
}

static int parse_wireless_encryption(const char *value, char *base, size_t size)
{
    char *cipher;
    if (!value || strlen(value) >= size) {
        return -1;
    }
    snprintf(base, size, "%s", value);
    cipher = strchr(base, '+');
    if (cipher) {
        *cipher++ = '\0';
        if (strcmp(cipher, "ccmp") && strcmp(cipher, "aes") && strcmp(cipher, "tkip") &&
            strcmp(cipher, "tkip+ccmp") && strcmp(cipher, "ccmp+tkip") &&
            strcmp(cipher, "tkip+aes") && strcmp(cipher, "aes+tkip")) {
            return -1;
        }
        if ((!strcmp(base, "none") || !strcmp(base, "owe")) ||
            (!strncmp(base, "sae", 3) && strcmp(cipher, "ccmp") && strcmp(cipher, "aes"))) {
            return -1;
        }
    }
    if (!strcmp(base, "none") || !strcmp(base, "owe") || !strcmp(base, "psk") ||
        !strcmp(base, "psk2") || !strcmp(base, "psk-mixed") || !strcmp(base, "sae") ||
        !strcmp(base, "sae-mixed")) {
        return 0;
    }
    return -1;
}

static int valid_wireless_password(const char *base, const char *password)
{
    size_t len = strlen(password), i;
    if (is_open_encryption(base)) return 1;
    if (!strcmp(base, "sae")) {
        return len >= 1 && len <= 63;
    } else if (len != 64 || !strncmp(base, "sae", 3)) {
        return len >= 8 && len <= 63;
    }
    for (i = 0; i < len; i++) {
        if (!isxdigit((unsigned char)password[i])) return 0;
    }
    return 1;
}

static int valid_wireless_text(struct json_object *value, size_t min, size_t max)
{
    const unsigned char *text;
    size_t len, i;
    if (!value || !json_object_is_type(value, json_type_string)) {
        return 0;
    }
    text = (const unsigned char *)json_object_get_string(value);
    len = json_object_get_string_len(value);
    if (len < min || len > max || strlen((const char *)text) != len) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        if (text[i] < 32 || text[i] == 127) {
            return 0;
        }
    }
    return 1;
}

static int valid_wireless_bool_value(struct json_object *value)
{
    if (!value) return 1;
    if (json_object_is_type(value, json_type_boolean)) return 1;
    if (json_object_is_type(value, json_type_int)) {
        return json_object_get_int64(value) == 0 || json_object_get_int64(value) == 1;
    }
    if (json_object_is_type(value, json_type_string)) {
        const char *str = json_object_get_string(value);
        return str && json_object_get_string_len(value) == 1 && (*str == '0' || *str == '1');
    }
    return 0;
}


static section *lookup(struct uci_package *pkg, const char *name, const char *type)
{
    if (!name || !*name)
        return NULL;
    section *s = uci_lookup_section(pkg->ctx, pkg, name);
    return s && eq(s->type, type) ? s : NULL;
}

static bool enabled_flag(section *s, const char *key)
{
    return s && parse_hidden_value(opt(s, key));
}

static void put_bool(json *row, const char *key, bool value)
{
    json_object_object_add(row, key, json_object_new_boolean(value));
}

static bool supports_security(section *radio, const char *base, int features)
{
    if (!radio)
        return false;
    if (eq(opt(radio, "band"), "6g") && !eq(base, "sae") && !eq(base, "owe"))
        return false;
    if (eq(base, "none")) return true;
    if (eq(base, "owe")) return features & 4;
    if (!strncmp(base, "sae", 3)) return features & 2;
    return !strncmp(base, "psk", 3) && (features & 1);
}

static const char *encryption_of(section *s)
{
    const char *value = opt(s, "encryption");
    return *value ? value : "none";
}

static bool editable_ap(section *s, section *radio, int features)
{
    char base[64];
    return eq(opt(s, "mode"), "ap") && !enabled_flag(s, "wds") &&
           !parse_wireless_encryption(encryption_of(s), base, sizeof(base)) &&
           supports_security(radio, base, features);
}

static void radio_summary(json *row, section *radio, int features)
{
    static const char *const modes[] = {
        "psk2", "sae-mixed", "sae", "owe", "none", "psk", "psk-mixed", NULL
    };
    char label[24];
    put_text(row, "radio", radio->e.name);
    put_text(row, "band", format_band_label(opt(radio, "band"), opt(radio, "hwmode"), label, sizeof(label)));
    put_bool(row, "disabled", enabled_flag(radio, "disabled"));
    json *choices = array_field(row, "encryptions");
    for (int i = 0; modes[i]; i++)
        if (supports_security(radio, modes[i], features))
            append(choices, modes[i]);
}

static void radio_details(json *row, section *s)
{
    const char *name = s->e.name, *channel = opt(s, "channel"), *htmode = opt(s, "htmode");
    char family[24];
    put_text(row, "channel", *channel ? channel : "auto");
    put_text(row, "country", opt(s, "country"));
    put_text(row, "htmode", htmode);
    put_text(row, "hwmode", get_current_radio_hwmode(name, htmode, opt(s, "hwmode"), family, sizeof(family)));
    json_object_object_add(row, "channel_list", build_iwinfo_channel_list(name, opt(s, "band")));
    json_object_object_add(row, "country_list", build_iwinfo_country_list(name));
    json_object_object_add(row, "htmode_list", build_iwinfo_htmode_list(name));
    json_object_object_add(row, "hwmode_list", build_iwinfo_string_array(name, "hwmodes"));
    put_bool(row, "acs_supported", wireless_acs_supported());
}

static void interface_details(json *row, section *s, int features)
{
    const char *name = opt(s, "device");
    section *radio = lookup(s->package, name, "wifi-device");
    put_text(row, "section", s->e.name);
    put_text(row, "radio", name);
    put_text(row, "ssid", opt(s, "ssid"));
    put_text(row, "mode", opt(s, "mode"));
    put_text(row, "encryption", encryption_of(s));
    put_bool(row, "has_password", !is_open_encryption(encryption_of(s)) && *opt(s, "key") != 0);
    put_bool(row, "read_only", !editable_ap(s, radio, features));
    put_bool(row, "wds", enabled_flag(s, "wds"));
    put_bool(row, "disabled", enabled_flag(s, "disabled"));
    put_bool(row, "radio_disabled", enabled_flag(radio, "disabled"));
    put_bool(row, "isolate", enabled_flag(s, "isolate"));
    put_bool(row, "hidden", enabled_flag(s, "hidden"));
    json_object_object_add(row, "networks", values(s, "network"));
}

enum wifi_action {
    WIFI_LIST, WIFI_INFO, WIFI_ADD, WIFI_MOD, WIFI_DEL, RADIO_LIST, RADIO_MOD,
    WIFI_ACL_LIST, WIFI_ACL_ADD, WIFI_ACL_MOD, WIFI_ACL_DEL
};

static bool acl_active(const char *mode)
{
    return eq(mode, "allow") || eq(mode, "deny");
}

static bool editable_acl(section *s, int features)
{
    const char *mode = opt(s, "macfilter");
    section *radio = lookup(s->package, opt(s, "device"), "wifi-device");
    return editable_ap(s, radio, features) && !*opt(s, "macfile") &&
           (!*mode || eq(mode, "disable") || acl_active(mode));
}

static void acl_details(json *row, section *s, int features)
{
    put_text(row, "section", s->e.name);
    put_text(row, "radio", opt(s, "device"));
    put_text(row, "ssid", opt(s, "ssid"));
    put_text(row, "macfilter", opt(s, "macfilter"));
    json_object_object_add(row, "maclist", values(s, "maclist"));
    put_bool(row, "read_only", !editable_acl(s, features));
}

static const char *read_wireless(struct interface_config *cfg, enum wifi_action action,
                                 json *req, json *data, int features)
{
    struct uci_package *pkg = cfg->pkg[WIRELESS];
    struct uci_element *e;
    if (action == WIFI_INFO) {
        section *s = lookup(pkg, strval(req, "section"), "wifi-iface");
        if (!s) return "not_found";
        interface_details(data, s, features);
        return NULL;
    }

    json *radios = array_field(data, "radios");
    json *interfaces = action == RADIO_LIST ? NULL : array_field(data, "interfaces");
    uci_foreach_element(&pkg->sections, e) {
        section *s = uci_to_section(e);
        if (eq(s->type, "wifi-device")) {
            json *row = json_object_new_object();
            radio_summary(row, s, features);
            if (action == RADIO_LIST) radio_details(row, s);
            json_object_array_add(radios, row);
        } else if (interfaces && eq(s->type, "wifi-iface")) {
            if (action == WIFI_ACL_LIST && !eq(opt(s, "mode"), "ap")) continue;
            json *row = json_object_new_object();
            if (action == WIFI_ACL_LIST)
                acl_details(row, s, features);
            else
                interface_details(row, s, features);
            json_object_array_add(interfaces, row);
        }
    }
    if (action == WIFI_LIST) {
        json *networks = array_field(data, "networks");
        if (!cfg->pkg[NETWORK]) return "load_failed";
        uci_foreach_element(&cfg->pkg[NETWORK]->sections, e) {
            if (visible(uci_to_section(e)))
                append(networks, e->name);
        }
    }
    return NULL;
}

static bool input_allowed(json *req, const char *const *keys)
{
    if (!json_object_is_type(req, json_type_object))
        return false;
    json_object_object_foreach(req, key, value) {
        if (!value) return false;
        if (eq(key, "no_forward") || eq(key, "request_id"))
            continue;
        int i = 0;
        while (keys[i] && !eq(keys[i], key)) i++;
        if (!keys[i]) return false;
    }
    return true;
}

static const char *check_network(struct interface_config *cfg, section *s, json *req)
{
    if (s && !field(req, "network"))
        return NULL;
    if (!valid_wireless_text(field(req, "network"), 1, 255))
        return "bad_network";
    const char *name = strval(req, "network");
    if (s) {
        json *old = values(s, "network");
        bool multiple = count(old) > 1;
        json_object_put(old);
        if (multiple) return "network_locked";
    }
    section *network = lookup(cfg->pkg[NETWORK], name, "interface");
    return network && visible(network) ? NULL : "bad_network";
}

static const char *check_ap(section *s, section *radio, json *req, int features)
{
    char base[64];
    if (!radio) return "bad_radio";
    if ((!s || field(req, "ssid")) && !valid_wireless_text(field(req, "ssid"), 1, 32))
        return "bad_ssid";
    if (!valid_wireless_bool_value(field(req, "disabled")) ||
        !valid_wireless_bool_value(field(req, "isolate")) ||
        !valid_wireless_bool_value(field(req, "hidden")))
        return "bad_request";
    const char *enc = s ? encryption_of(s) : "";
    if (field(req, "encryption")) {
        if (!valid_wireless_text(field(req, "encryption"), 1, 63))
            return "bad_encryption";
        enc = strval(req, "encryption");
    }
    if (parse_wireless_encryption(enc, base, sizeof(base)) ||
        !supports_security(radio, base, features))
        return "bad_encryption";
    if (is_open_encryption(base))
        return field(req, "password") ? "bad_password" : NULL;

    const char *key = s ? opt(s, "key") : "";
    if (field(req, "password")) {
        if (!valid_wireless_text(field(req, "password"), 1, 64))
            return "bad_password";
        key = strval(req, "password");
    } else if (s && is_open_encryption(encryption_of(s))) {
        return "bad_password";
    }
    return valid_wireless_password(base, key) ? NULL : "bad_password";
}

static int write_flag(section *s, json *req, const char *key)
{
    json *value = field(req, key);
    if (!value) return 0;
    return set_opt(s, key, json_to_bool(value, 0) ? "1" : "0");
}

static int write_ap(section *s, json *req)
{
    if (field(req, "ssid") && set_opt(s, "ssid", strval(req, "ssid"))) return -1;
    if (field(req, "network") && set_opt(s, "network", strval(req, "network"))) return -1;
    if (write_flag(s, req, "disabled") || write_flag(s, req, "hidden") || write_flag(s, req, "isolate"))
        return -1;
    const char *enc = strval(req, "encryption");
    if (*enc) {
        if (!eq(enc, encryption_of(s)) && set_opt(s, "ieee80211w", NULL)) return -1;
        if (set_opt(s, "encryption", enc)) return -1;
        if (is_open_encryption(enc) && (set_opt(s, "key", NULL) || set_opt(s, "key1", NULL)))
            return -1;
    }
    return field(req, "password") ? set_opt(s, "key", strval(req, "password")) : 0;
}



static section *create_ap(struct uci_package *pkg, const char *radio)
{
    unsigned long long id;
    FILE *fp = fopen("/dev/urandom", "rb");
    if (!fp) return NULL;
    size_t n = fread(&id, sizeof(id), 1, fp);
    fclose(fp);
    if (!n) return NULL;
    char name[32];
    snprintf(name, sizeof(name), "fwx_ap_%016llx", id);
    struct uci_ptr ptr = { .p = pkg, .section = name, .value = "wifi-iface" };
    if (uci_lookup_section(pkg->ctx, pkg, name) || uci_set(pkg->ctx, &ptr) || !ptr.s)
        return NULL;
    if (set_opt(ptr.s, "device", radio) || set_opt(ptr.s, "mode", "ap"))
        return NULL;
    return ptr.s;
}

static const char *add_aps(struct interface_config *cfg, json *req, json *data, int features)
{
    static const char *const keys[] = {
        "radios", "ssid", "encryption", "password", "network", "hidden", "isolate", "disabled", NULL
    };
    struct uci_package *pkg = cfg->pkg[WIRELESS];
    json *radios = field(req, "radios");
    if (!input_allowed(req, keys) || !count(radios) || count(radios) > 64)
        return "bad_request";
    const char *error = check_network(cfg, NULL, req);
    if (error) return error;
    for (int i = 0; i < count(radios); i++) {
        if (!valid_wireless_text(json_object_array_get_idx(radios, i), 1, 255))
            return "bad_radio";
        const char *name = item(radios, i);
        for (int j = 0; j < i; j++)
            if (eq(name, item(radios, j))) return "bad_radio";
        error = check_ap(NULL, lookup(pkg, name, "wifi-device"), req, features);
        if (error) return error;
    }
    json *created = array_field(data, "interfaces");
    for (int i = 0; i < count(radios); i++) {
        section *s = create_ap(pkg, item(radios, i));
        if (!s || write_ap(s, req)) return "save_failed";
        json *row = json_object_new_object();
        interface_details(row, s, features);
        json_object_array_add(created, row);
    }
    return NULL;
}

static const char *update_ap(struct interface_config *cfg, enum wifi_action action,
                             json *req, json *data, int features)
{
    static const char *const keys[] = {
        "section", "ssid", "encryption", "password", "network", "hidden", "isolate", "disabled", NULL
    };
    static const char *const del_keys[] = {"section", NULL};
    if (!input_allowed(req, action == WIFI_DEL ? del_keys : keys) ||
        !valid_wireless_text(field(req, "section"), 1, 255))
        return "bad_request";
    struct uci_package *pkg = cfg->pkg[WIRELESS];
    section *s = lookup(pkg, strval(req, "section"), "wifi-iface");
    if (!s) return "not_found";
    section *radio = lookup(pkg, opt(s, "device"), "wifi-device");
    if (!editable_ap(s, radio, features)) return "read_only";
    if (action == WIFI_DEL) {
        struct uci_ptr ptr = { .p = pkg, .s = s };
        put_text(data, "section", s->e.name);
        return uci_delete(cfg->ctx, &ptr) ? "save_failed" : NULL;
    }
    bool changed = false;
    for (int i = 1; keys[i]; i++)
        if (field(req, keys[i])) changed = true;
    if (!changed) return "bad_request";
    const char *error = check_network(cfg, s, req);
    if (error) return error;
    error = check_ap(s, radio, req, features);
    if (error) return error;
    if (write_ap(s, req)) return "save_failed";
    interface_details(data, s, features);
    return NULL;
}

static bool normalize_acl_mac(json *value, char mac[18])
{
    if (!valid_wireless_text(value, 17, 17)) return false;
    const char *raw = json_object_get_string(value);
    for (int i = 0; i < 17; i++) {
        unsigned char c = raw[i];
        if (i % 3 == 2 ? c != ':' : !isxdigit(c)) return false;
        mac[i] = (char)toupper(c);
    }
    mac[17] = '\0';
    return !strchr("13579BDF", mac[1]) && !eq(mac, "00:00:00:00:00:00");
}

static const char *write_acl(section *s, json *req)
{
    const char *mode = strval(req, "macfilter");
    json *macs = field(req, "maclist");
    if (!valid_wireless_text(field(req, "macfilter"), 4, 5) || !acl_active(mode))
        return "bad_request";
    if (!count(macs)) return "empty_maclist";

    json *seen = json_object_new_object();
    if (!seen) return "save_failed";
    const char *error = NULL;
    if (set_opt(s, "macfilter", mode) || set_opt(s, "maclist", NULL))
        error = "save_failed";
    for (int i = 0; !error && i < count(macs); i++) {
        char mac[18];
        if (!normalize_acl_mac(json_object_array_get_idx(macs, i), mac))
            error = "bad_mac";
        else if (field(seen, mac))
            error = "duplicate_mac";
        else if (iface_add_list_value(s, "maclist", mac))
            error = "save_failed";
        else
            put_bool(seen, mac, true);
    }
    json_object_put(seen);
    return error;
}

static const char *clear_acl(section *s)
{
    return set_opt(s, "macfilter", NULL) || set_opt(s, "maclist", NULL) ? "save_failed" : NULL;
}

static const char *update_acl(struct interface_config *cfg, enum wifi_action action,
                              json *req, json *data, int features)
{
    static const char *const keys[] = {"section", "macfilter", "maclist", "new_section", NULL};
    static const char *const del_keys[] = {"section", NULL};
    if (!input_allowed(req, action == WIFI_ACL_DEL ? del_keys : keys) ||
        !valid_wireless_text(field(req, "section"), 1, 255))
        return "bad_request";
    struct uci_package *pkg = cfg->pkg[WIRELESS];
    section *s = lookup(pkg, strval(req, "section"), "wifi-iface");
    if (!s) return "not_found";
    if (!editable_acl(s, features)) return "read_only";
    bool active = acl_active(opt(s, "macfilter"));
    if (action == WIFI_ACL_ADD && active) return "acl_exists";
    if (action != WIFI_ACL_ADD && !active) return "not_found";
    if (action == WIFI_ACL_DEL) {
        put_text(data, "section", s->e.name);
        return clear_acl(s);
    }

    section *target = s;
    if (field(req, "new_section")) {
        if (action != WIFI_ACL_MOD || !valid_wireless_text(field(req, "new_section"), 1, 255))
            return "bad_request";
        target = lookup(pkg, strval(req, "new_section"), "wifi-iface");
        if (!target) return "not_found";
        if (!editable_acl(target, features)) return "read_only";
        if (target != s && acl_active(opt(target, "macfilter"))) return "acl_exists";
    }
    const char *error = write_acl(target, req);
    if (error) return error;
    put_text(data, "section", target->e.name);
    return target == s ? NULL : clear_acl(s);
}

static bool valid_choice(json *choices, const char *value)
{
    json *choice = find_by(choices, "value", value);
    bool allowed = choice && json_object_get_boolean(field(choice, "available"));
    json_object_put(choices);
    return allowed;
}

static const char *update_radio(struct interface_config *cfg, json *req, json *data)
{
    static const char *const keys[] = {"radio", "channel", "country", "htmode", "disabled", NULL};
    if (!input_allowed(req, keys) || !valid_wireless_text(field(req, "radio"), 1, 255) ||
        !valid_wireless_bool_value(field(req, "disabled")))
        return "bad_request";
    const char *name = strval(req, "radio");
    section *s = lookup(cfg->pkg[WIRELESS], name, "wifi-device");
    if (!s) return "not_found";
    bool any = field(req, "disabled") != NULL;
    for (int i = 1; i <= 3; i++) {
        const char *key = keys[i];
        if (!field(req, key)) continue;
        any = true;
        if (!valid_wireless_text(field(req, key), 0, 16)) return "bad_request";
        const char *value = strval(req, key);
        if (eq(value, opt(s, key))) continue;
        if (eq(key, "channel") && !valid_choice(build_iwinfo_channel_list(name, opt(s, "band")), value))
            return "bad_channel";
        if (eq(key, "htmode") && !valid_choice(build_iwinfo_htmode_list(name), value))
            return "bad_htmode";
        if (eq(key, "country") && *value && !eq(value, "00") &&
            !valid_choice(build_iwinfo_country_list(name), value))
            return "bad_country";
        if (set_opt(s, key, value)) return "save_failed";
    }
    if (!any) return "bad_request";
    if (write_flag(s, req, "disabled")) return "save_failed";
    put_text(data, "radio", name);
    return NULL;
}

static const char *process_wireless(struct interface_config *cfg, enum wifi_action action,
                                    json *req, json *data)
{
    const char *path = "/etc/config/wireless";
    if (action != WIFI_LIST && action != RADIO_LIST && action != WIFI_ACL_LIST &&
        !json_object_is_type(req, json_type_object))
        return "bad_request";
    if (action == WIFI_INFO && !valid_wireless_text(field(req, "section"), 1, 255))
        return "bad_request";
    cfg->ctx = uci_alloc_context();
    if (!cfg->ctx || stat(path, &cfg->original[WIRELESS]) ||
        uci_load(cfg->ctx, path, &cfg->pkg[WIRELESS]))
        return "load_failed";
    if ((action == WIFI_LIST || action == WIFI_ADD || (action == WIFI_MOD && field(req, "network"))) &&
        uci_load(cfg->ctx, "/etc/config/network", &cfg->pkg[NETWORK]))
        return "load_failed";

    int features = action == RADIO_MOD ? 0 : wireless_security_features();
    const char *error;
    switch (action) {
    case WIFI_LIST:
    case WIFI_INFO:
    case RADIO_LIST:
    case WIFI_ACL_LIST:
        return read_wireless(cfg, action, req, data, features);
    case WIFI_ADD:
        error = add_aps(cfg, req, data, features);
        break;
    case WIFI_MOD:
    case WIFI_DEL:
        error = update_ap(cfg, action, req, data, features);
        break;
    case WIFI_ACL_ADD:
    case WIFI_ACL_MOD:
    case WIFI_ACL_DEL:
        error = update_acl(cfg, action, req, data, features);
        break;
    case RADIO_MOD:
        error = update_radio(cfg, req, data);
        break;
    default:
        return "bad_request";
    }
    if (error) return error;
    return apply_wireless_config(cfg);
}

static json *wireless_request(enum wifi_action action, json *req)
{
    struct interface_config cfg = {0};
    json *data = json_object_new_object();
    const char *error = process_wireless(&cfg, action, req, data);
    if (cfg.ctx) uci_free_context(cfg.ctx);
    if (!error) return fwx_gen_api_response_data(API_CODE_SUCCESS, data);
    json_object_put(data);
    json *reply = fwx_gen_api_response_data(API_CODE_ERROR, NULL);
    put_text(reply, "message", error);
    return reply;
}


json *fwx_api_get_wireless_interface_list(json *req)
{
    return wireless_request(WIFI_LIST, req);
}

json *fwx_api_get_wireless_interface_info(json *req)
{
    return wireless_request(WIFI_INFO, req);
}

json *fwx_api_add_wireless_interface(json *req)
{
    return wireless_request(WIFI_ADD, req);
}

json *fwx_api_mod_wireless_interface(json *req)
{
    return wireless_request(WIFI_MOD, req);
}

json *fwx_api_del_wireless_interface(json *req)
{
    return wireless_request(WIFI_DEL, req);
}

json *fwx_api_get_wireless_radio_list(json *req)
{
    return wireless_request(RADIO_LIST, req);
}

json *fwx_api_mod_wireless_radio(json *req)
{
    return wireless_request(RADIO_MOD, req);
}

json *fwx_api_get_wireless_acl_list(json *req)
{
    return wireless_request(WIFI_ACL_LIST, req);
}

json *fwx_api_add_wireless_acl(json *req)
{
    return wireless_request(WIFI_ACL_ADD, req);
}

json *fwx_api_mod_wireless_acl(json *req)
{
    return wireless_request(WIFI_ACL_MOD, req);
}

json *fwx_api_del_wireless_acl(json *req)
{
    return wireless_request(WIFI_ACL_DEL, req);
}
