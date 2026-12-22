// SPDX-License-Identifier: GPL-2.0-or-later
#include <linux/ctype.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include "urlfilter_dpi.h"

static int copy_host(const unsigned char *data, unsigned int length, char host[254], int http)
{
    unsigned int i, end = length;
    if (http) {
        for (i = 0; i < length; i++) {
            if (data[i] == ':') {
                unsigned int port;
                if (i + 1 == length) return -1;
                for (port = i + 1; port < length; port++)
                    if (!isdigit(data[port])) return -1;
                end = i;
                break;
            }
        }
    }
    if (end && data[end - 1] == '.') end--;
    if (!end || end > 253) return -1;
    for (i = 0; i < end; i++) {
        if (!isalnum(data[i]) && data[i] != '-' && data[i] != '.') return -1;
        host[i] = tolower(data[i]);
    }
    host[end] = 0;
    return 0;
}

int urlfilter_payload_start(const unsigned char *data, unsigned int length)
{
    static const char * const methods[] = {
        "GET ", "POST ", "HEAD ", "PUT ", "DELETE ", "OPTIONS ", "PATCH ", "CONNECT ", "TRACE "
    };
    unsigned int i;
    if (!length) return 0;
    if (data[0] == 0x16) return 1;
    for (i = 0; i < ARRAY_SIZE(methods); i++)
        if (!memcmp(data, methods[i], min_t(unsigned int, length, strlen(methods[i])))) return 1;
    return 0;
}

static int parse_tls(const unsigned char *p, unsigned int length, char host[254])
{
    unsigned int pos, end, size, ext_end, name_end, name_len, type;
    if (length < 9) return 1;
    if (p[0] != 0x16 || p[1] != 3 || p[5] != 1) return -1;
    end = 5 + ((p[3] << 8) | p[4]);
    if (end < 9) return -1;
    if (end > length) return 1;
    size = (p[6] << 16) | (p[7] << 8) | p[8];
    if (size < 35 || size > end - 9) return -1;
    end = 9 + size;
    pos = 43;
    size = p[pos++];
    if (size > 32 || size > end - pos) return -1;
    pos += size;
    if (end - pos < 2) return -1;
    size = (p[pos] << 8) | p[pos + 1];
    pos += 2;
    if (size < 2 || (size & 1) || size > end - pos) return -1;
    pos += size;
    if (pos >= end) return -1;
    size = p[pos++];
    if (!size || size > end - pos) return -1;
    pos += size;
    if (end - pos < 2) return -1;
    size = (p[pos] << 8) | p[pos + 1];
    pos += 2;
    if (size != end - pos) return -1;
    while (end - pos >= 4) {
        type = (p[pos] << 8) | p[pos + 1];
        size = (p[pos + 2] << 8) | p[pos + 3];
        pos += 4;
        if (size > end - pos) return -1;
        ext_end = pos + size;
        if (type != 0) { pos = ext_end; continue; }
        if (size < 5 || ((p[pos] << 8) | p[pos + 1]) != size - 2) return -1;
        pos += 2;
        name_end = ext_end;
        while (name_end - pos >= 3) {
            type = p[pos];
            name_len = (p[pos + 1] << 8) | p[pos + 2];
            pos += 3;
            if (!name_len || name_len > name_end - pos) return -1;
            if (type == 0) {
                if (pos + name_len != name_end) return -1;
                return copy_host(p + pos, name_len, host, 0);
            }
            pos += name_len;
        }
        return -1;
    }
    return -1;
}

static int parse_http(const unsigned char *data, unsigned int length, char host[254])
{
    unsigned int i, start = 0;
    if (!urlfilter_payload_start(data, length)) return -1;
    for (i = 0; i + 1 < length; i++) {
        unsigned int begin, end;
        if (data[i] != '\r' || data[i + 1] != '\n') continue;
        if (!start) {
            if (i < 10 || (memcmp(data + i - 9, " HTTP/1.0", 9) &&
                           memcmp(data + i - 9, " HTTP/1.1", 9))) return -1;
        } else if (i == start) {
            return -1;
        } else if (i - start > 5 && !strncasecmp((const char *)data + start, "Host:", 5)) {
            begin = start + 5;
            end = i;
            while (begin < end && (data[begin] == ' ' || data[begin] == '\t')) begin++;
            while (end > begin && (data[end - 1] == ' ' || data[end - 1] == '\t')) end--;
            return copy_host(data + begin, end - begin, host, 1);
        }
        start = i + 2;
        i++;
    }
    return 1;
}

int urlfilter_parse_host(const unsigned char *data, unsigned int length, char host[254])
{
    if (!length) return 1;
    return data[0] == 0x16 ? parse_tls(data, length, host) : parse_http(data, length, host);
}
