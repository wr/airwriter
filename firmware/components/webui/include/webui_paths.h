// SPDX-License-Identifier: GPL-3.0-or-later
//
// The settings page's own addresses, so that a reload of /about or /printers/2 finds the page.
#pragma once

#include <stddef.h>
#include <string.h>

static inline int webui_is_page(const char *uri)
{
    static const char *const names[] = {
        "/printers", "/computers", "/jobs", "/sharing", "/wifi", "/about", "/about/log", "/setup",
        "/airprint", "/appletalk",                  // the panes Printer Sharing took in, for saved links
    };
    size_t len = strcspn(uri, "?");
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strlen(names[i]) == len && !memcmp(names[i], uri, len)) return 1;

    static const char *const heads[] = { "/printers/", "/computers/" };   // one's own page: /printers/2
    for (size_t h = 0; h < sizeof heads / sizeof heads[0]; h++) {
        size_t i = strlen(heads[h]);
        if (len <= i || memcmp(uri, heads[h], i)) continue;
        while (i < len && uri[i] >= '0' && uri[i] <= '9') i++;
        return i == len;
    }
    return 0;
}
