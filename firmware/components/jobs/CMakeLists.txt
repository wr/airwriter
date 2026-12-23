# SPDX-License-Identifier: GPL-3.0-or-later
# jobs_core.c is pure (tools/rip tests it on the host); jobs.c is the board's.
idf_component_register(SRCS "jobs_core.c" "jobs.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos esp_timer heap)
