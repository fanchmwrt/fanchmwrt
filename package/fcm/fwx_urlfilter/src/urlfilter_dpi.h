// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef URLFILTER_DPI_H
#define URLFILTER_DPI_H
int urlfilter_parse_host(const unsigned char *data, unsigned int length, char host[254]);
int urlfilter_payload_start(const unsigned char *data, unsigned int length);
#endif
