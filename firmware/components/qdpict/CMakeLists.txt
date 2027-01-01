# SPDX-License-Identifier: GPL-3.0-or-later
idf_component_register(SRCS "qdp_rsrc.c" "qdp_font.c" "qdp_draw.c" "qdp_pict.c" "qdp_spool.c" "qdp_recv.c" "qdp_slim.c" "qdp_pics.c" "qdp_gray.c"
                       INCLUDE_DIRS "include"
                       REQUIRES bigmem)
# As the rip's own per-row code (W-1143): built for speed, as tools/rip builds it.
set_source_files_properties(qdp_font.c qdp_draw.c qdp_pict.c qdp_spool.c PROPERTIES COMPILE_OPTIONS -O2)
