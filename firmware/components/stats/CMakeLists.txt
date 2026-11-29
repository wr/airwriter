# SPDX-License-Identifier: GPL-3.0-or-later
# stats_core.c is pure (tools/rip tests it on the host); stats.c is the board's.
idf_component_register(SRCS "stats_core.c" "stats.c"
                       INCLUDE_DIRS "include"
                       REQUIRES nvs_flash freertos log)
