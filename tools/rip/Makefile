# SPDX-License-Identifier: GPL-3.0-or-later
CC      ?= cc
CFLAGS  := -std=c11 -Wall -Wextra -Werror -O2 -g
COMP    := ../../firmware/components
INCS    := -I$(COMP)/ripjob/include \
           -I$(COMP)/printer_caps/include \
           -I$(COMP)/ps_page/include \
           -I$(COMP)/job_pipe/include \
           -I$(COMP)/bigmem/include \
           -I$(COMP)/laser/include \
           -I$(COMP)/urf_decode/include \
           -I$(COMP)/resample/include \
           -I$(COMP)/halftone/include \
           -I$(COMP)/imagewriter/include \
           -I$(COMP)/serial_out/include \
           -I$(COMP)/testpage/include \
           -I$(COMP)/stylewriter/include \
           -I$(COMP)/stylewriter \
           -I$(COMP)/testpage \
           -I$(COMP)/printers/include \
           -I$(COMP)/qdlaser/include \
           -I$(COMP)/ports/include \
           -I.
# serial_out is IDF-bound except for serial_writer.c and serial_clock.c, which are pure by
# design so the deadline loop and the clock's judging can be tested here. Name them, don't
# wildcard the dir.
SRCS    := $(wildcard $(COMP)/ripjob/*.c) \
           $(COMP)/printer_caps/printer_caps.c \
           $(wildcard $(COMP)/ps_page/*.c) \
           $(COMP)/job_pipe/job_pipe_rip.c \
           $(COMP)/laser/lw_query.c $(COMP)/laser/lw_status.c $(COMP)/laser/lw_caps.c \
           $(wildcard $(COMP)/urf_decode/*.c) \
           $(wildcard $(COMP)/resample/*.c) \
           $(wildcard $(COMP)/halftone/*.c) \
           $(wildcard $(COMP)/imagewriter/*.c) \
           $(wildcard $(COMP)/testpage/*.c) \
           $(COMP)/stylewriter/sw_model.c $(COMP)/stylewriter/sw_code.c $(COMP)/stylewriter/sw_page.c \
           $(COMP)/stylewriter/sw_session.c $(COMP)/stylewriter/sw_status.c \
           $(COMP)/stylewriter/sw_testpage.c \
           $(COMP)/printers/port_policy.c \
           $(COMP)/qdlaser/qd_model.c $(COMP)/qdlaser/qd_wire.c $(COMP)/qdlaser/qd_status.c \
           $(COMP)/qdlaser/qd_page.c $(COMP)/qdlaser/qd_session.c $(COMP)/qdlaser/qd_testpage.c \
           $(COMP)/serial_out/serial_writer.c $(COMP)/serial_out/serial_clock.c \
           $(COMP)/ports/port_detect_core.c
TESTSRC := $(wildcard test/test_*.c)
TESTBIN := $(patsubst test/%.c,build/%,$(TESTSRC))

.PHONY: all test clean scene
all: build/rip

build:
	@mkdir -p build

# The test page's picture, traced here once and stored deflated (W-1133): run
# `make scene` after changing tp_scene.c, ink_gray or the sizes in mkscene.c. It builds without
# the header it writes, so a size change can always be made.
build/mkscene: mkscene.c $(COMP)/testpage/tp_scene.c $(COMP)/ripjob/ink.c \
               $(COMP)/halftone/halftone.c $(COMP)/halftone/apple_tables.c \
               $(COMP)/halftone/apple_tables_lw.c | build
	$(CC) $(CFLAGS) $(INCS) -o $@ $^ -lm -lz

scene: build/mkscene
	./build/mkscene $(COMP)/testpage/tp_pictures.h

# Generated headers the sources take their numbers from: a new ribbon_tone.h or ribbon_black.h
# (tools/chart) has to rebuild the rip, or `make regress` passes on the old table.
GEN     := $(COMP)/ripjob/ribbon_tone.h $(COMP)/ripjob/ribbon_black.h

build/rip: main.c png_write.c $(SRCS) $(GEN) | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $(filter %.c,$^) -lm -lz

build/test_printer_state: test/test_printer_state.c ../../firmware/components/printer_state/printer_state_core.c | build
	$(CC) $(CFLAGS) $(INCS) -I../../firmware/components/printer_state/include -Itest -o $@ $^

build/test_led_grid: test/test_led_grid.c \
                      ../../firmware/components/led_grid/led_grid_core.c \
                      ../../firmware/components/led_grid/led_map.c \
                      ../../firmware/components/printer_state/printer_state_core.c | build
	$(CC) $(CFLAGS) $(INCS) -I../../firmware/components/led_grid/include \
	  -I../../firmware/components/printer_state/include -Itest -o $@ $^ -lm

build/test_test_button: test/test_test_button.c ../../firmware/components/test_button/test_button_core.c | build
	$(CC) $(CFLAGS) $(INCS) -I../../firmware/components/test_button/include -Itest -o $@ $^

# W-1301: a Mac's job for a shared LaserWriter 300, drawn from the pictures and fonts it sends.
QDP := $(wildcard $(COMP)/qdpict/*.c)
build/test_qdpict: test/test_qdpict.c $(QDP) $(COMP)/urf_decode/urf_decode.c | build
	$(CC) $(CFLAGS) $(INCS) -I$(COMP)/qdpict/include -Itest -o $@ $^ -lm

build/qdpview: qdpview.c $(QDP) | build
	$(CC) $(CFLAGS) $(INCS) -I$(COMP)/qdpict/include -o $@ $^ -lm

build/test_jobs: test/test_jobs.c ../../firmware/components/jobs/jobs_core.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/jobs/include -o $@ $^

build/test_computers: test/test_computers.c ../../firmware/components/computers/computers_core.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/computers/include -Itest -o $@ $^

build/test_job_gate: test/test_job_gate.c ../../firmware/components/job_gate/job_gate.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/job_gate/include -Itest -o $@ $^

build/test_ota_health: test/test_ota_health.c ../../firmware/components/ota_health/ota_health_core.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/ota_health/include -Itest -o $@ $^

build/test_known_good: test/test_known_good.c ../../firmware/components/ota_health/known_good_core.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/ota_health/include -Itest -o $@ $^

build/test_fw_update: test/test_fw_update.c ../../firmware/components/fw_update/fw_update_core.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/fw_update/include -Itest -o $@ $^

# W-1156: the password's core, and (below) the same no-writable-statics rule:
# its state is the caller's, so the board can hold it under one lock.
AU := ../../firmware/components/auth
build/test_auth: test/test_auth.c $(AU)/auth_core.c | build
	$(CC) $(CFLAGS) -I$(AU)/include -Itest -o $@ $^

build/auth_core.o: $(AU)/auth_core.c | build
	$(CC) $(CFLAGS) -I$(AU)/include -c -o $@ $<

build/test_pic_prog:test/test_pic_prog.c test/pic_sim.c ../../firmware/components/pic_prog/pic_prog_core.c | build
	$(CC) $(CFLAGS) -I../../firmware/components/pic_prog/include -Itest -o $@ $^

LT := ../../firmware/components/localtalk
# W-1193: lt_node.c calls the StyleWriter adapter, so each rule that links it links adsp.c and
# sw_adapter.c too.
build/test_localtalk: test/test_localtalk.c test/swa_mac.h $(LT)/lt_proto.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c $(LT)/lt_tashtalk.c \
                      $(LT)/adsp.c $(LT)/sw_adapter.c $(COMP)/serial_out/serial_writer.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -I$(COMP)/serial_out/include -Itest -o $@ $(filter %.c,$^)

build/test_ethertalk: test/test_ethertalk.c test/swa_mac.h $(LT)/et_proto.c $(LT)/et_link.c $(LT)/et_transport.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c $(LT)/lt_proto.c \
                      $(LT)/adsp.c $(LT)/sw_adapter.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $(filter %.c,$^)

build/test_pap_client: test/test_pap_client.c $(LT)/lt_proto.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c $(LT)/adsp.c $(LT)/sw_adapter.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $^

build/test_pap_relay: test/test_pap_relay.c $(LT)/lt_proto.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c $(LT)/pap_relay.c $(LT)/adsp.c $(LT)/sw_adapter.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $^

# W-1193: ADSP, the connections a Mac's StyleWriter driver makes. The engine keeps no state of
# its own (below): the owner allocates it, in PSRAM on the board.
build/test_adsp: test/test_adsp.c $(LT)/adsp.c $(LT)/lt_proto.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $^

build/adsp.o: $(LT)/adsp.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -c -o $@ $<

# W-1193: the adapter a Mac's StyleWriter driver prints through, on that engine. The same rule:
# its state, the engine in it, is the owner's.
build/test_sw_adapter: test/test_sw_adapter.c $(LT)/sw_adapter.c $(LT)/adsp.c $(LT)/lt_proto.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $^

build/sw_adapter.o: $(LT)/sw_adapter.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -c -o $@ $<

# W-1301: the far end of Apple's LaserWriter 300 driver, on that engine too, and the same rule.
build/test_lw_share: test/test_lw_share.c $(LT)/lw_share.c $(LT)/adsp.c $(LT)/lt_proto.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $^

build/lw_share.o: $(LT)/lw_share.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -c -o $@ $<

# W-1193: the pipe between that adapter and the port, and the pump's round. Its rings are the
# owner's too.
build/test_sw_pipe: test/test_sw_pipe.c $(LT)/sw_pipe.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -Itest -o $@ $^

build/sw_pipe.o: $(LT)/sw_pipe.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -c -o $@ $<

# W-1088: the printer list, beside the LaserWriter pieces it names records with.
build/test_printers: test/test_printers.c $(COMP)/printers/printers_core.c $(COMP)/laser/lw_caps.c \
                     $(COMP)/laser/lw_query.c $(COMP)/printer_caps/printer_caps.c $(LT)/lt_proto.c \
                     $(COMP)/stylewriter/sw_model.c $(COMP)/halftone/apple_tables.c \
                     $(COMP)/qdlaser/qd_model.c $(COMP)/qdlaser/qd_status.c \
                     $(COMP)/halftone/apple_tables_lw.c | build
	$(CC) $(CFLAGS) $(INCS) -I$(COMP)/printers/include -I$(COMP)/ipp_server/include -I$(LT)/include -Itest \
	      -DICON_DIR='"$(abspath $(COMP)/ipp_server/icons)"' -o $@ $^

build/test_lw_core: test/test_lw_core.c $(COMP)/laser/lw_core.c $(COMP)/laser/lw_status.c \
                    $(LT)/lt_proto.c | build
	$(CC) $(CFLAGS) -I$(LT)/include -I$(COMP)/laser/include -Itest -o $@ $^

# The board's LaserWriter side on the host, for test_interop.py (W-1082).
build/lwhost: lwhost.c $(LT)/et_proto.c $(LT)/et_link.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c \
              $(LT)/lt_proto.c $(LT)/adsp.c $(LT)/sw_adapter.c $(COMP)/laser/lw_query.c \
              $(COMP)/imagewriter/imagewriter.c | build
	$(CC) $(CFLAGS) $(INCS) -I$(LT)/include -o $@ $^

# The board's StyleWriter adapter on the host, for test_sw_adapter_interop.py (W-1193): the
# link, the adapter, the pipe and a pump thread, the port swfake.py's pty. sw_reset is the
# session's, so the StyleWriter's sources come with it.
build/swahost: swahost.c $(LT)/et_proto.c $(LT)/et_link.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c \
               $(LT)/lt_proto.c $(LT)/adsp.c $(LT)/sw_adapter.c $(LT)/sw_pipe.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -I$(LT)/include -o $@ $^ -lm -lz -lpthread

# The board's shared LaserWriter on the host, for a Mac in Basilisk II to print to (W-1301): the
# link, the far end of Apple's driver, and the drawing.
build/lwshost: lwshost.c $(LT)/et_proto.c $(LT)/et_link.c $(LT)/lt_node.c $(LT)/lw_share.c \
               $(LT)/pap_client.c $(LT)/lt_proto.c $(LT)/adsp.c $(LT)/sw_adapter.c \
               $(wildcard $(COMP)/qdpict/*.c) | build
	$(CC) $(CFLAGS) $(INCS) -I$(LT)/include -I$(COMP)/qdpict/include -o $@ $^ -lm

CT := ../../firmware/components/cable_test
build/test_cable: test/test_cable.c $(CT)/cable_core.c $(LT)/lt_proto.c | build
	$(CC) $(CFLAGS) -I$(CT)/include -I$(LT)/include -Itest -o $@ $^

build/%: test/%.c $(SRCS) $(GEN) | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $(filter %.c,$^) -lm -lz

# The board's StyleWriter glue, the real stylewriter.c, against stand-ins for the ESP-IDF headers
# (test/shim) and a printer scripted in the test (W-1103).
build/test_stylewriter_board: test/test_stylewriter_board.c $(COMP)/stylewriter/stylewriter.c \
                              $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -Itest/shim -Itest -o $@ $^ -lm -lz

# The board's Personal LaserWriter 300 glue, the real qdlaser.c, the same way (W-1102).
build/test_qd_board: test/test_qd_board.c $(COMP)/qdlaser/qdlaser.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -Itest/shim -Itest -o $@ $^ -lm -lz

# The board's AppleTalk printers, the real laser.c with its task, its PAP client and its relay
# over two cables of real nodes, on stand-ins for FreeRTOS whose tasks run (test/shim_rtos).
build/test_laser_board: test/test_laser_board.c test/shim_rtos/rtos.c $(COMP)/laser/laser.c \
                        $(COMP)/laser/lw_core.c $(LT)/lt_proto.c $(LT)/lt_node.c $(LT)/lw_share.c $(LT)/pap_client.c \
                        $(LT)/pap_relay.c $(LT)/adsp.c $(LT)/sw_adapter.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -I$(LT)/include -I$(COMP)/ipp_server/include -I$(COMP)/ipp_attrs/include \
	      -Itest/shim_rtos -Itest/shim -Itest -o $@ $^ -lm -lz -lpthread

# The page stage's memory, counted through bigmem.h (BIGMEM_COUNT): it holds no page or band.
build/test_sw_page_mem: CFLAGS += -DBIGMEM_COUNT
build/test_sw_page_mem: test/test_sw_page_mem.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $^ -lm -lz

# The 300's page stage (W-1102) is counted the same way: it keeps rows, not a page.
build/test_qd_page: CFLAGS += -DBIGMEM_COUNT
build/test_qd_page: test/test_qd_page.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $^ -lm -lz

# So is the test page's (test_testpage.c): what it holds, once, is in PSRAM.
build/test_testpage: CFLAGS += -DBIGMEM_COUNT
build/test_testpage: test/test_testpage.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $^ -lm -lz

# And the 300's (W-1102), the same page at 300 dpi through its page stage.
build/test_qd_testpage: CFLAGS += -DBIGMEM_COUNT
build/test_qd_testpage: test/test_qd_testpage.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $^ -lm -lz

# W-1088 review: the printer list's core takes none of the board's internal
# RAM of its own (docs/traps.md): no writable statics, its buffers are the
# caller's (the board's are in PSRAM).
build/printers_core.o: $(COMP)/printers/printers_core.c | build
	$(CC) $(CFLAGS) $(INCS) -I$(COMP)/printers/include -I$(LT)/include -c -o $@ $<

# W-1161: the statistics core, beside the printer list's so a test can hold that no record's
# name reaches a report; and the same no-writable-statics rule (below).
ST := $(COMP)/stats
build/test_stats: test/test_stats.c $(ST)/stats_core.c $(COMP)/printers/printers_core.c $(COMP)/laser/lw_caps.c \
                  $(COMP)/laser/lw_query.c $(COMP)/printer_caps/printer_caps.c $(LT)/lt_proto.c \
                  $(COMP)/stylewriter/sw_model.c $(COMP)/halftone/apple_tables.c \
                  $(COMP)/qdlaser/qd_model.c $(COMP)/qdlaser/qd_status.c \
                  $(COMP)/halftone/apple_tables_lw.c | build
	$(CC) $(CFLAGS) $(INCS) -I$(ST)/include -I$(COMP)/printers/include -I$(COMP)/ipp_server/include -I$(LT)/include -Itest \
	      -DICON_DIR='"$(abspath $(COMP)/ipp_server/icons)"' -o $@ $^

build/computers_core.o: $(COMP)/computers/computers_core.c | build
	$(CC) $(CFLAGS) -I$(COMP)/computers/include -c -o $@ $<

build/stats_core.o: $(ST)/stats_core.c | build
	$(CC) $(CFLAGS) -I$(ST)/include -c -o $@ $<

# The port policy (W-1103) is the same: pure, no state of its own, the caller passes the clock.
build/port_policy.o: $(COMP)/printers/port_policy.c | build
	$(CC) $(CFLAGS) $(INCS) -c -o $@ $<

# The log's core (W-1136): the same rule, because it runs on whichever task logged.
LB := $(COMP)/logbook
build/test_logbook: test/test_logbook.c $(LB)/logbook_core.c | build
	$(CC) $(CFLAGS) -I$(LB)/include -Itest -o $@ $^

build/test_webui_paths: test/test_webui_paths.c $(COMP)/webui/include/webui_paths.h | build
	$(CC) $(CFLAGS) -I$(COMP)/webui/include -Itest -o $@ $<

build/logbook_core.o: $(LB)/logbook_core.c | build
	$(CC) $(CFLAGS) -I$(LB)/include -c -o $@ $<

# The StyleWriter's model table, run coder, page stage, session and test page geometry are held to the same rule
# as the printer list's core (W-1103): no writable statics; the page stage's block and the
# session's frame buffer come from the board's PSRAM allocator (bigmem.h).
SW_OBJS := build/sw_model.o build/sw_code.o build/sw_page.o build/sw_session.o build/sw_status.o \
           build/sw_testpage.o
build/sw_%.o: $(COMP)/stylewriter/sw_%.c | build
	$(CC) $(CFLAGS) $(INCS) -c -o $@ $<

# The test page every printer prints (W-1140), and the ImageWriter's stage it prints through.
TP_OBJS := build/testpage.o build/tp_iw.o build/tp_unpack.o build/iw_stage.o
build/testpage.o build/tp_iw.o build/tp_unpack.o: build/%.o: $(COMP)/testpage/%.c | build
	$(CC) $(CFLAGS) $(INCS) -c -o $@ $<
build/iw_stage.o: $(COMP)/ripjob/iw_stage.c | build
	$(CC) $(CFLAGS) $(INCS) -c -o $@ $<

# The QuickDraw LaserWriters' cores (W-1102), held to the same rule.
QD_OBJS := build/qd_model.o build/qd_wire.o build/qd_status.o build/qd_page.o build/qd_session.o build/qd_testpage.o
build/qd_%.o: $(COMP)/qdlaser/qd_%.c | build
	$(CC) $(CFLAGS) $(INCS) -c -o $@ $<

test: $(TESTBIN) build/printers_core.o build/port_policy.o build/logbook_core.o build/auth_core.o build/stats_core.o build/adsp.o build/sw_adapter.o build/lw_share.o build/sw_pipe.o build/computers_core.o $(SW_OBJS) $(QD_OBJS) $(TP_OBJS)
	@fail=0; for t in $(TESTBIN); do ./$$t || fail=1; done; \
	for o in printers_core port_policy logbook_core auth_core stats_core adsp sw_adapter lw_share sw_pipe computers_core $(basename $(notdir $(SW_OBJS) $(QD_OBJS) $(TP_OBJS))); do \
	  if nm build/$$o.o | grep -E ' [bBdD] ' | grep -v ' ltmp'; then \
	    echo "FAIL $$o: writable statics (above)"; fail=1; \
	  else echo "ok  $$o: no writable statics"; fi; \
	done; \
	if grep -nE '(^|[^_a-z])(malloc|calloc|realloc)\(' $(COMP)/testpage/testpage.c $(COMP)/ripjob/iw_stage.c; then \
	  echo "FAIL testpage: a buffer not through bigmem.h (above)"; fail=1; \
	else echo "ok  testpage: every buffer through bigmem.h"; fi; \
	if grep -rnE 'ESP_LOG[EWID]\(.*(requesting_user|job \\"%s\\"|s_last_job[^_]|p->name)' $(COMP) ../../firmware/main --include=*.c; then \
	  echo "FAIL a document or person's name in a log line (above)"; fail=1; \
	else echo "ok  no document or person's name in a log line"; fi; \
	exit $$fail

clean:
	rm -rf build

FIX  := ../../fixtures
IOS  := ios-20260804-232652

.PHONY: regress
regress: build/rip
	@python3 test/make_fixture.py /tmp/checker.urf >/dev/null
	@./build/rip --in /tmp/checker.urf --out-stream /tmp/checker.bin 2>/dev/null
	@cmp /tmp/checker.bin $(FIX)/checker.expected.bin \
	  && echo "ok  regression: synthetic stream.bin unchanged" \
	  || (echo "FAIL regression: synthetic stream.bin changed"; exit 1)
	@./build/rip --in $(FIX)/$(IOS).urf --out-stream /tmp/ios.bin 2>/dev/null
	@cmp /tmp/ios.bin $(FIX)/$(IOS).expected.bin \
	  && echo "ok  regression: iOS stream.bin unchanged" \
	  || (echo "FAIL regression: iOS stream.bin changed"; exit 1)
	@python3 test/make_colour_fixture.py /tmp/colour.urf >/dev/null
	@./build/rip --in /tmp/colour.urf --colour --out-stream /tmp/colour.bin 2>/dev/null
	@cmp /tmp/colour.bin $(FIX)/colour.expected.bin \
	  && echo "ok  regression: colour stream.bin unchanged" \
	  || (echo "FAIL regression: colour stream.bin changed"; exit 1)
	@./build/rip --in /tmp/colour.urf --out-stream /tmp/colour.gray.bin 2>/dev/null
	@cmp /tmp/colour.gray.bin $(FIX)/colour.gray.expected.bin \
	  && echo "ok  regression: colour-as-gray stream.bin unchanged" \
	  || (echo "FAIL regression: colour-as-gray stream.bin changed"; exit 1)

# The LaserWriter's PostScript held to Ghostscript dot for dot (W-1082). Needs
# Ghostscript (brew install ghostscript), a host test tool only.
.PHONY: pscheck
pscheck: build/rip build/test_lw
	@python3 test/pscheck.py

# The StyleWriter's page stage held to swfake.py's reading of its stream and to a
# second coder, lpstyl's (W-1103). Needs python3.14 with numpy (tools/stylewriter).
LPSTYL := test/lpstyl_encode.c test/lpstyl_stream.c

build/lpstyl_stream: $(LPSTYL) $(COMP)/stylewriter/sw_model.c $(COMP)/halftone/apple_tables.c | build
	$(CC) $(CFLAGS) $(INCS) -Itest -o $@ $^

.PHONY: swcheck
swcheck: build/rip build/lpstyl_stream
	@python3.14 test/swcheck.py

# The PAP client, built for the host, printing to etpeer.py's fake
# LaserWriter over a pipe (W-1082). Ghostscript renders what it gets when
# installed; the test does not need it.
.PHONY: interop
interop: build/lwhost build/rip
	@python3 ../ethertalk/test_interop.py

# The firmware's StyleWriter session, page stage and rip on the host (W-1103): swhost prints a
# page to a serial device, which is swfake.py's pty here and a real printer's adapter for an
# owner (swprint, tools/stylewriter/README.md). Reads PNG pages through zlib.
build/swhost: swhost.c png_read.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -o $@ $^ -lm -lz

# The owner's name for it (tools/stylewriter/README.md); the program names itself by it.
build/swprint: build/swhost
	ln -sf swhost $@

.PHONY: swinterop
swinterop: build/swhost build/rip
	@python3.14 ../stylewriter/test_swinterop.py

# A software Mac printing as Apple's StyleWriter driver does, through the firmware's adapter
# on the host (swahost) to swfake.py, held to the rip's dots (W-1193). About 2.5 minutes.
.PHONY: swainterop
swainterop: build/swahost build/rip
	@python3.14 ../ethertalk/test_sw_adapter_interop.py

# The Personal LaserWriter 300 on the host (W-1102). qdcheck holds the page stage and session's
# packets and line image, decoded by tools/qdlaser/qdfake.py, to the rip's dots; qdhost prints
# through the firmware's session to qdfake.py over a pty, and qdinterop runs it through every
# fault the printer has.
build/qdhost: qdhost.c png_read.c $(SRCS) | build
	$(CC) $(CFLAGS) $(INCS) -o $@ $^ -lm -lz

.PHONY: qdcheck qdinterop
qdcheck: build/rip
	@python3.14 test/qdcheck.py

qdinterop: build/qdhost build/rip
	@python3.14 ../qdlaser/test_qdinterop.py

# Apple's StyleWriter drivers' captures held to the firmware's session and rip (W-1103).
# The captures are logs from the emulated-Mac rig (tools/stylewriter/capture.md), kept in
# ~/.config/airwriter/sw-captures/ and never committed; without them this prints a skip line
# and passes. `make swcaptures-selftest` runs the same checks on the firmware's own
# conversations, to show they work.
.PHONY: swcaptures swcaptures-selftest
swcaptures: build/swhost build/rip
	@python3.14 test/swcaptures.py

swcaptures-selftest: build/swhost build/rip
	@python3.14 test/swcaptures.py --selftest --no-png
