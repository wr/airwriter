# SPDX-License-Identifier: GPL-3.0-or-later
# computers_core.c is pure (tools/rip tests it on the host); computers.c is the board's.
idf_component_register(SRCS "computers_core.c" "computers.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos esp_timer heap nvs_flash localtalk)
