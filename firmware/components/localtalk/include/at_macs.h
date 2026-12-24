// SPDX-License-Identifier: GPL-3.0-or-later
// The computers a link has heard in the last LT_SEEN_MS, copied out for the settings page's list
// (W-1299): calling them sends nothing. localtalk_macs and ethertalk_macs take their own lock.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "lt_node.h"

#define AT_MACS_MAX LT_SEEN_SLOTS

typedef struct {
    uint16_t net;                           // EtherTalk only
    uint8_t  node;
    uint8_t  hw[6];                         // EtherTalk only: its MAC
    uint8_t  iigs;                          // it looked for the type Apple IIgs
    uint8_t  printer;                       // it turned out to be a printer
    lt_about_t about;                       // its model, and whether it answers
    uint32_t ago_s;
    char     name[3 * NBP_NAME_MAX + 1];    // its Macintosh name, UTF-8, "" for none
} at_mac_t;

// Newest first, then the printers, each with only its address and `printer`; 0 for a side or link that isn't running.
size_t localtalk_macs(int sock, at_mac_t *out, size_t max);
size_t ethertalk_macs(int link, at_mac_t *out, size_t max);     // at_link_t
