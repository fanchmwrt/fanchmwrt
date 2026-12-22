// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef FWX_OUI_H
#define FWX_OUI_H

/* Returns a static brand name or NULL for an unknown or ineligible MAC. */
const char *lookup_oui_brand(const char *mac);

#endif
