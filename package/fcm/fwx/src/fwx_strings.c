// SPDX-License-Identifier: GPL-2.0
/* From Linux v6.12 lib/string.c, Copyright (C) 1991, 1992 Linus Torvalds. */
#include "fwx_strings.h"

char *fwx_strncpy(char *dest, const char *src, size_t count)
{
	char *tmp = dest;

	while (count) {
		if ((*tmp = *src) != 0)
			src++;
		tmp++;
		count--;
	}
	return dest;
}
