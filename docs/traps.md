# Traps

Gotchas that are still true, each of which cost real time at least once. Edit in place: when
a trap is fixed in code, delete it here (or move the reason into a comment at that code).
Traps already explained in a code comment are listed only when the comment is easy to miss.

## Firmware, FreeRTOS, ESP-IDF

- **An eFuse burn can't be undone.** `bench.py burn` writes the user block (BLOCK3) once and
  for good (W-1156). Never point it at board 1 or a dev board: test a password with
  `CONFIG_AIRWRITER_TEST_PASSWORD` instead. Bytes 25–31 are the S3's custom-MAC field; keep
  them zero.
- **A new Kconfig option doesn't reach an existing build directory by itself.** After an edit
  to `main/Kconfig.projbuild`, `idf.py build` in a build directory configured before it can
  compile with the old `sdkconfig.h`: a new `CONFIG_` reads as undeclared (W-1109's job buffer
  size). `idf.py reconfigure build` brings it in. Each board's build directory (`build/`,
  `build-2026.11/`) needs it once.
- **A Personal LaserWriter 300's page on rev A has about 115 KB of PSRAM.** Once the job's
  512 KB copy of the printer's pages is made (W-1144), about 115 KB is left for everything a
  page allocates. W-1174's first build asked 81 KB more for its text-and-lines pass and board 1
  failed the job at its first page (`mem job done: … 2 failed allocations`, the job ended as
  cancelled, -5). A new per-page buffer on the 300's path counts against that; read the `mem`
  lines of a 300 job on board 1 before shipping one.
- **An array sized for 32 printers is PSRAM every rev A board pays for.** Going from 6 to 32
  first took 170 KB more on board 1 with its four printers, and the LaserWriter 300's 512 KB copy
  no longer fitted, so a jam after a job's first page would have stopped it. A printer's block
  (`laser.c`'s `tg`, `ipp_server.c`'s `s_p`, `printers.c`'s `want` and `now`) is made when a
  printer first needs it and kept, and the web page's JSON replies share one buffer. Before
  raising a limit or adding a per-printer field, compare PSRAM free with a few printers and
  with 32: the log's `copy of the printer's pages` line gives it on board 1.
- **`make -C tools/rip build/rip` doesn't rebuild when only a header changed.** Its rule lists
  the `.c` files alone, so after an edit to a header (`qd_page.h`, `tools/rip/sw_rip.h`) the
  old binary runs on. `rm tools/rip/build/rip` first, or `make -B`. W-1174 read a colour preview
  from a stale one once.
- **The bootloader doesn't see main's Kconfig.** Its hook (`bootloader_components/airwriter_boot`)
  can't read `CONFIG_AIRWRITER_*`, so it tells rev 2026.11 from rev A by
  `CONFIG_ESPTOOLPY_FLASHSIZE_16MB`, and main.c ties each board's build to its flash size. Its
  pins are numbers, checked against main's in main.c.

- **A held TLS session in internal RAM starves Wi-Fi.** With mbedTLS on internal RAM, Infinite
  Mac's relay (W-1076) took ~45 KB and left 4-13 KB (91 bytes at a handshake's worst): the
  settings page stalled 25 s at a time and every reconnect failed. `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC`
  in `sdkconfig.defaults.esp32s3` fixed it (~42 KB free with the relay up). `/api/et`
  `internal_ram` shows free, largest block and the low mark without a console; `/api/status`
  `internal` shows free and the low mark in a reply small enough to fetch when it is short.
  `/api/mem` (W-1094) shows what held it at its lowest: blocks by size, each task's stack and
  spare, failed allocations; `POST /api/mem/reset` starts a new low. The console's `mem:` lines
  give the low between marks (a relay connect, a job).
- **Every static buffer is Wi-Fi's loss.** `.bss`, `.data` and task stacks are internal RAM,
  which Wi-Fi and lwIP buffer in. W-1082's first build added ~15 KB of statics: every reply
  over one TCP segment (~1.4 KB) crawled or stalled, on ports 80 and 631 alike, with no error
  but `httpd_sock_err ... 104`, while pings and small replies were fine. Put big state in
  PSRAM (`heap_caps_calloc(..., MALLOC_CAP_SPIRAM)` at start); a static with an initialiser
  goes to `.data` whole. Keep internal only what must be: a stack whose task writes NVS, and
  what an interrupt or DMA touches. Statics crept back to 72 KB by W-1088 (the three EtherTalk
  links alone 22 KB); W-1094 moved 60 KB of them to PSRAM: state used before its owner starts
  is a block a constructor makes (`et_mem_t`, `lt_mem_t`), reply buffers are made at first
  use. On board 1 idle free went from ~26 KB to 86.6 KB, and an iPhone job's low from 107
  bytes to 68 KB. Check with `idf.py size-components` (`liblocaltalk.a` `.bss` was 48 KB).
  Any `malloc` under 16 KB (`SPIRAM_MALLOC_ALWAYSINTERNAL`) lands internal too: a 300 dpi
  page's rip rows (~30 KB) took it to 923 bytes, so row buffers come from `bigmem.h`.
- **An unread TCP upload holds internal RAM.** Received frames stay in Wi-Fi's internal
  buffers until the socket is read, and more than the 5.7 KB window's worth. An AirPrint job
  left waiting for the job lock with its body unread took internal RAM from 26 KB to 6.8 KB
  in 25 s. Then it could not start its rip task and was aborted (W-1076 bench). A Print-Job
  that cannot have the printer now is told busy (the sink's `claim`). Never leave a socket
  unread for long.
- **A failed UDP send is usually only a full queue.** Wi-Fi's TX buffers come from internal RAM
  one per frame, so a burst (a PAP reply is eight frames) on top of an upload and a rip makes
  `sendto` fail with ENOMEM. Dropped, each lost PAP reply cost the printer a 2 s retry, and a
  photo page took 9 minutes at -86 dBm (W-1086). The tunnel and the Wi-Fi link wait 10 ms and
  try again (`et_send_patiently`); `/api/et` `tunnel_retries` counts the waits.
- **Broadcasts at boot starve a TLS handshake.** W-1088's first build sent six AppleTalk
  lookups the moment the laser task started, beside Infinite Mac's TLS handshake: esp-aes failed
  to allocate, mDNS dropped what it received, the relay's connect failed, and internal RAM's low
  mark was 23 bytes. The first look now waits 10 s and its lookups go 300 ms apart (low mark
  ~6.6 KB). Anything that bursts frames should wait for the handshakes, or space itself.
- **With internal RAM short, a task cannot be made, and an ignored `xTaskCreate` fails
  silently.** The OTA that installed W-1094's build (internal low 23 bytes on the old one)
  answered "ok" and never restarted: `/api/update` sat at "restarting" for 3+ minutes until
  `/api/restart`, because `fw_update_restart` dropped the failed create of its reboot task.
  It, and the Wi-Fi save's, now restart from the caller's task instead. Check every
  `xTaskCreate` whose task must run.
- **`SPIRAM_TRY_ALLOCATE_WIFI_LWIP` is not the cure.** It forces Wi-Fi to 16 static TX buffers in
  internal RAM: idle free fell from 29 KB to 13 KB with a 5 KB largest block, no job could
  start its rip task, and board 1 fell off Wi-Fi until replugged.
- **ESP-IDF's defaults are slow: 160 MHz and `-Og`.** `sdkconfig.defaults.esp32s3` sets 240 MHz
  (W-1143), but a local sdkconfig made before keeps 160 until it gets
  `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y`. The whole firmware stays at ESP-IDF's debug
  optimisation; the rip's components ask for `-O2` in their own CMakeLists (SPEC §3.7), which a
  new per-row component should do too.
- **The rip task's stack is internal and tight.** A task that may write flash (the rip's
  `done` keeps the known-good record) needs an internal stack, and 8 KB in one piece is often
  not free when a job starts: raising `PIPE_STACK` made jobs fail at once. Keep big state off
  it: `pipe_t` (ImageWriter encoder, ink screens, ~3.8 KB) is `big_calloc`'d; a LaserWriter job
  then leaves ~4.2 KB of 7 KB spare.
- **A log line costs about 2 KB of its task's stack**, nearly all of it newlib's `vprintf`, which
  GCC's count leaves out. With 32 printers an AirPrint job to a LaserWriter logged from 3.1 KB
  down its worker's 5 KB stack: 5,112 of 5,120 bytes, and the next interrupt crashed the board
  (2027-01-02). `tools/stackcheck` counts it for AirWriter's own lines, and follows the worker
  into `main.c`, where a refused job ends on it, `printers_apply` included. Keep anything with an
  entry per printer, and the request itself, off it: in the component's PSRAM block or `work_t`.
- **`esp_websocket_client` holds its lock while it runs your event handler.** A handler that
  takes a lock your own task holds while calling `esp_websocket_client_send_text` deadlocks. The
  relay handler only queues and sets flags; sends happen outside the EtherTalk lock.
- **`esp_websocket_client` keeps the last handshake's status after a failed attempt.** An
  `ERROR` event reads "101" (the previous success) when the real failure is TLS or a socket;
  report the TLS error first. And the event comes before the client records the error's type,
  so a connection that drops reads "type 0" with no TLS error: the client's own text ("...
  failed with -1, ... errno=104", "no PONG received") is the event's `data_ptr`. `/api/et`
  `relay` `why` keeps it (W-1094).

- **A semaphore taken on one task and given on another must be binary, not a mutex.** A mutex
  given by a non-holder trips `xTaskPriorityDisinherit` and panics the board after every job.
  Both carry the comment now. Bit `s_job_lock`
  (`W-1033 Test button reboots the board after the test page prints`) and `s_print_lock`
  (`W-1042 Buffer the whole job in PSRAM and reply when the upload is done`).
- **`pdMS_TO_TICKS()` rounds down at 100 Hz.** 3 and 6 ms become 0 ticks, so a "wait" ends at
  the next tick, 0–10 ms later. Round up to whole ticks plus one (`pic_sleep_ticks()`); the PIC
  config write failed verify until it did
  (`W-1035 PIC flash: config word verify fails because ms waits round to one tick`).
- **`uart_get_tx_buffer_free_size` is not a capacity probe, and `uart_write_bytes` has no
  timeout.** The probe sees only the ring item in service. That is why `serial_out` has no TX
  ring and writes FIFO-direct (comment in `serial_out.c`).
- **`sdkconfig.defaults*` only seed a new `sdkconfig`.** A value added there (the lwIP
  `CONFIG_LWIP_MAX_SOCKETS=16` and `CONFIG_LWIP_TCP_ACCEPTMBOX_SIZE=8`, for one) must also be
  set in an existing `sdkconfig`, or the build silently keeps the old one.
- **Floating pins from power-on until firmware claims them.** IO48 (U9's input, no pull) and IO35
  (SP3232 T1IN, a driver input with no pull) are driven low as the first statements of
  `app_main()`. IO48 floating can brownout-loop the board on a 500 mA port, not just flicker the
  LEDs. Keep the clamps first; rev B adds the resistors (`docs/hardware-rev-a.md`).
- **The LED chain needs RMT DMA.** 37 SK6812s are an 888-bit frame; without DMA the RMT driver
  refills a 48-symbol block from an interrupt every ~30 us, and that interrupt is masked while
  the flash cache is off. A Wi-Fi join (scan, handshake, NVS writes) delayed it and sent stale
  bits: the boot Spin stuttered. `led_grid.c` sends each frame from one DMA buffer (the S3's only
  DMA TX channel, so nothing else may ask for RMT DMA).
- **The LED task belongs on core 1.** Unpinned, it ran every frame on core 0 with the Wi-Fi task,
  and the WPA3 handshake starved it for about a second during the join (frames up to 316 ms
  apart, W-1060's frame log). It is pinned to core 1 and creates the strip there, so the RMT
  interrupt is on core 1 too. An unpinned task is not "free to use the idle core".
- **Rev A has no hardware LED current limit.** `LG_BRIGHTNESS_CAP` and friends in
  `led_grid_core.h` are the only limit on 37 SK6812s; raise them knowingly. All 37 lit at
  about the boot animation's heaviest draw (the Spin's then; the boot wave is held under it)
  measured 5.2 V, 0.461 A for the whole board at 160 MHz. At 240 MHz (W-1143) the boot spin
  peaked at 0.45 A, and a Personal LaserWriter 300 job drew about 0.19 A with a half-second
  peak near 0.22 A (board 1, 2026-11-13), under USB's 0.5 A.
- **Dithering one or two counts flickers.** There a dot can show only a few colours, and temporal
  dithering between them reads as flicker even at 400 fps: a rev A board's embers hopped red, yellow,
  white (W-1115). No dot rests below `LG_GLOW`, and only dots over `LG_BLEND` are dithered. A new
  dim floor goes through `glow_at` or `rest()`; a fade to or from dark may pass through.
- **`LG_MAP` is in the board's rows and columns; the lights are drawn from the front** (W-1153).
  Every effect reads an LED's place through `lg_row(i)` and `lg_col(i)`: row 0 farthest from you,
  the sockets at the back, the test button at (4, 3). An effect that reads `LG_MAP[i].r` runs
  upside down from the front. The socket anchors are front positions too (`PORT_ROW` −1.6).
- **The panel is not true RGB.** Through the FR4, blue reads cyan except at hue 240 (sky blue),
  270 is pale lavender, 285 onward pink, and there is no purple; under the mask white turns
  mint. Pick colours from the measured map (`tools/lights/panel_colours.json`, the
  status-language spec's material table), not from a screen.
- **A raw pyserial open on macOS drops the S3 into download mode** (the driver asserts DTR at
  open). Read the console only with `idf.py monitor` under `script` (AGENTS.md, On a real board).
- **Rev A can power up into download mode: D3 lit, panel dark, no Wi-Fi, console silent.** IO0
  has C7 (100 nF) to GND and only the S3's ~45 k internal pull-up, so it races EN's 10 k / 1 µF
  and sometimes is still low when the straps latch (board 1, 2026-10-28: `GPIO_STRAP` 0x23,
  bit 3 clear, after a power-on reset; IO0 read high once it had charged). No firmware runs, so
  none can help. An `idf.py monitor` reset and esptool's RTS reset leave it there (USB resets
  don't re-latch the straps); `esptool.py -p /dev/cu.usbmodem* --before no_reset --after
  watchdog_reset read_mac` does re-latch them, and so do SW1 or unplugging. Lifting C7 fixes
  it, and the BOOT button works without it: board 1 started normally in 50 plug-ins after
  (2026-10-29). Rev 2026.11 has a 10 k pull-up on IO0 and no C7.
- **An image built without W-1046 is rolled back at its next reboot** when a W-1046 image
  installs it over the air: the installer marks it on trial, and nothing in it ever keeps
  itself. It runs fine until then. Rebase a branch on W-1046 before OTAing it to a W-1046 board,
  or USB-flash it (which also puts the old bootloader and table back).
- **An image without W-1059 OTA'd onto a W-1059 board can overwrite the known-good slot.** It
  updates into IDF's next slot, which may be the known-good one, and never promotes itself. The
  record then vouches for nothing and the power-up reset boots the newest kept image instead.
  It also logs "no factory slot". Rebase a branch on W-1059 before OTAing it to board 1.
- **The bootloader hook (`bootloader_components/airwriter_boot`) cannot be updated over the
  air.** A bug there needs a USB flash on every board. Bench every reset path after changing it
  (`docs/superpowers/specs/2026-10-16-known-good-slot-design.md`), and keep it inside the
  bootloader's 9 s watchdog: the 5 s hold, the image checks and the app's start all count.
- **`esp_image_verify` in the app checks the RSA signature too** (signed updates), at least
  3.4 KB of stack, and that overflows `app_main`'s stack: the board crash-loops at boot. Board 1
  did twice, from a status check on the known-good slot (W-1059) and, after a failed update, from
  `esp_ota_get_last_invalid_partition()` (W-1108), which calls it out of sight; so do
  `esp_ota_check_rollback_is_possible()` and with it `esp_ota_mark_app_invalid_rollback*()`. The
  overflow lands on the other core's IPC task, so the panic names `ipc_task`, not the culprit.
  The bootloader's check has no such cost; leave whole-image checks to it, or run them on a task
  with a large stack, and run `tools/stackcheck` after adding one.
- **`idf.py app-flash` writes ota_0 and nothing else.** otadata may boot another slot, so the
  board can keep running the old image, and ota_0 may be the known-good slot. Use `idf.py flash`,
  which also blanks otadata and the record.
- **A board running a signed image refuses every image not signed with the same key**
  (`W-1048 OTA updates from GitHub releases: signed, verified, optional auto-update`), and
  `/update` says "not signed with this board's key, or damaged". A branch without W-1048 needs
  no rebase to OTA board 1: the five `CONFIG_SECURE_*` lines of `sdkconfig.defaults`, with the
  key's absolute path, in its own sdkconfig sign its build. An image running unsigned (one
  flashed as `airwriter-unsigned.bin`) refuses everything; USB-flash a signed one.
- **Never publish an image built with `idf.py` by hand.** The local sdkconfig may carry Wi-Fi
  credentials and bench options. `tools/release/release.sh` builds from `sdkconfig.defaults`
  alone and checks the image before it tags. Never rebase a branch after a release tag lands
  on it.
- **W-1048's TLS client and certificate bundle cost flash:** the S3 image leaves 37% of its 2 MB
  slot free. Check the size when adding anything large.
- **Any reboot while an OTA image is on trial rolls it back** (up to 2 min after it boots;
  `/api/status` `trial`): a crash, a Wi-Fi change from the web UI, the long-press reset, and
  `idf.py monitor` without `--no-reset`, which resets the chip when it attaches.
- **`idf.py flash` over USB leaves the printer not-ready until SELECT is toggled.** The S3 sits
  ~10 s in download mode with IO17 (UART1 TX → U2 DI) floating. Power-cycling does not do it.
  Dev-only; rev B candidate pull-up on IO17.
- **The Wi-Fi library logs one line in three calls** (prefix, message, newline), each through the
  `esp_log_set_vprintf` hook. A hook that takes each call for a line records blanks. `lb_feed`
  joins them per task.
- **The job lock is held for moments with nothing printing** (the port task's checks on the
  printer). Reading it twice in one operation can give two answers, so decide once. A request for
  the newest log lines that asked twice came back nearly empty about one time in ten. And a failed
  take is not a job: an update was refused with "a job is printing" on an idle board (2026-12-15).
  `real_job_on` in main.c says whether one is, and `job_gate_take` waits out the rest; only a
  print job may take a failed `xSemaphoreTake(s_job_lock, 0)` for busy, as its client asks again.
  To watch the lock on an idle board, read
  `/api/log?after=S` with S a little older than the oldest line in RAM: while it is held the
  answer starts later, because flash is left out.
- **PSRAM keeps its contents through a panic and a software restart** on rev A's N8R2, in the
  noinit segment (`CONFIG_SPIRAM_ALLOW_NOINIT_SEG_EXTERNAL_MEMORY`). A power cut loses it.

## Printer self-ID (W-1064)

- **`ESC ?` answers at once on board 1's ImageWriter II:** `49 57 31 30 43 0d` ("IW10C" and a
  CR; no F, no SheetFeeder), within ~150 ms, with RX at normal polarity. The CR fallback in
  `ribbon_check` was not needed. It needs the printer selected and between commands.
- **The colour ribbon is reported as C straight after the width.** `iw_self_id_ribbon` takes C
  only there, so noise read out after a black reply cannot flip the board to colour.
- **A cut-short job leaves the link dirty, and the idle `ESC ?` is then skipped** until a job
  resyncs the printer (`ribbon_ask`, `s_link.dirty`). Since W-1116 an ImageWriter record reads
  Ready only once `ESC ?` has named it since its line came up (`s_iw_named`), so a line-up
  while the link is dirty must keep the record it named, or the printer reads Offline until
  the next job (ruling R17, 2026-10-30). The plain question still runs every 5 s while the
  printer isn't answering.
- **A restart forgets the port's last answer and its dirty link.** Until a printer answers, the
  record on the port is the oldest port record, whatever is plugged in, and a printer left
  mid-command by a job cut short just before the restart gets a plain `ESC ?` with no resync.
  On board 1 (2026-11-20) a test page cut short, then an OTA, left the ImageWriter II silent to
  its start-up `ESC ?` with the Personal LaserWriter 300 as the oldest record; before W-1175 it
  was never asked again until Look for Printers. An IPP Cancel-Job 1 s into a page, then
  `/api/restart`, recreated it the same day (the restart itself waits for a printing page to
  finish, so it can't cut one).

## IPP, iOS, macOS, mDNS

- **iOS keys a printer on `printer-uuid`, cached capabilities included.** Changing
  `operations-supported` under the same UUID left every iPhone job at "Waiting"; a per-boot UUID
  (dev mode) left two "ImageWriter II" entries. Bump `CONFIG_AIRWRITER_UUID_EPOCH` only when
  advertised values change: a new UUID orphans the Mac's CUPS queue, whose device-uri pins
  `uuid=` (Kconfig help has the detail). The colour attributes are the exception (W-1064):
  turning `color-supported`, `print-color-mode-*` and `SRGB24` on under the same UUID, after
  the iPhone had the printer cached black-only, gave a colour option and a colour print with no
  "Waiting" (board 1, 2026-10-17). The TXT record's old copy (`Color=F`) still showed beside
  the new one on the Mac for a while.
- **Stale UUIDs linger as twins.** ESP mDNS does not cache-flush the previous boot's TXT record,
  so a UUID or name change shows two printers until client caches expire (~75 min).
- **`espressif/mdns` 1.16.1 drops browse answers past one packet.** A PTR answer carries a
  second record for each subtype, so an iPhone, which asks for `_universal._sub._ipp._tcp`,
  found 24 of 32 printers, or 19 with longer names, and never the rest. `firmware/CMakeLists.txt`
  builds a copy of `mdns_send.c` with `firmware/patches/mdns-1.16.1-split-ptr-answers.patch`,
  offered upstream; the version is pinned in `main/idf_component.yml`, because a clean build
  took the newest 1.x before. Moving the pin: the build stops if the patch no longer applies.
  Drop it once a release has the fix.
- **A printer's whole answer must fit `RESP_MAX`.** Get-Printer-Attributes is encoded into one
  buffer per IPP worker (`ipp_server.c`); an answer that does not fit fails on the board and
  nowhere else. The largest is a Personal LaserWriter 300's six sheets asked for as `all` with
  `media-col-database`, 6,688 bytes (W-1102), so `RESP_MAX` is 7,680. The four workers' scratch
  (~67 KB) is in PSRAM. `tools/ipp`'s `test_qd_caps` and `test_sw_caps` print each printer's
  size; a printer with more sheets or sources raises it, in the tests too.
- **A Mac's print job carries about 50 settings of its own.** The print dialog adds
  `com.apple.print.*` attributes to every Print-Job: a one-page job to a Personal LaserWriter 300
  had a 2,082-byte attribute section (W-1102, 2026-11-13), past the 2,048 the board then read.
  The board answered 400 and macOS paused the queue ("Print job was not accepted"). The section
  must fit `HDRBUF_MAX`, now 8,192, in the same PSRAM scratch as `RESP_MAX`.
- **A Mac's print dialog sends no `media-col`.** Its job carries `media` "Letter",
  `PageSize` "Letter" and the PPD option `InputSlot` "Manual" (capitalised, nameWithoutLanguage)
  as Job attributes of their own (macOS, board 1, 2026-11-13). `ipp_req` reads `InputSlot` as
  well as media-col's `media-source`, or a Mac's manual-slot page feeds from the cassette.
- **iOS offers a roll only when it is listed as loaded** (W-1173). A roll in
  `media-col-database` and `media-size-supported` but not `media-col-ready` was ignored: no
  cut-length call, Letter only. The print sheet's Paper Size row reads "US Letter" even for a
  banner on the roll; only its preview shows the strip.
- **The iPhone simulator never sends a print job** (iOS 26.5, 2026-11-20). It renders the job,
  logs "Opening output stream" and stops, even to a plain Letter printer, so test what a job
  carries on a phone. It also sees only printers advertised on the network, not `dns-sd -lo`
  or `-i lo0` ones, and a test server must listen on IPv6 too or the print sheet's printer
  reads "no longer available".
- **A Mac's queue keeps the paper sizes it was added with.** Its PPD is made once, when the
  printer is added, like the icon: a printer that gains a paper size (W-1173's custom sizes)
  shows it on a Mac only after the printer is removed and added again.
- **Never advertise Create-Job / Send-Document.** With them in `operations-supported` the
  iPhone held every job at "Waiting" (SPEC §3.4).
- **iOS and macOS open 25–50 parallel Get-Printer-Attributes connections.** Workers parked on
  idle keep-alives starved them and prints timed out before Print-Job. Fixed in `ipp_server.c`
  (4 workers, backlog 8, 300 ms idle close when no worker is free); keep it when touching workers.
- **`make -C tools/ipp test` can run stale binaries.** After a `git checkout` the build folder
  may be newer than the sources; use `make -B -C tools/ipp test`.
- **macOS's `get-printer-attributes-suite.test` has a broken fifth test** (asks for `all`,
  expects only `media-col-database`). No printer passes it (SPEC §3.5).
- **A slow upload is usually the link, not the firmware.** Read the per-job `rssi` (`doc_begin`)
  and `run_document`'s upload-time / longest-wait / longest-push logs before debugging code.
  At rssi −80 an upload crawled at 270 B/s and a cut was seen 16 s late.
- **Killing `ipptool` does not cut a transfer on macOS.** The kernel delivers the buffered file,
  and with the PSRAM job buffer a small upload is already in. To cut mid-document use Cancel-Job, starve
  `ipptool` through a FIFO, or `curl --limit-rate` with a hand-built IPP request.
- **`ipptool` does not retry `server-error-busy`.** CUPS and iOS ask again; `ipptool` reports
  the busy and stops. A bench job sent while the printer is taken needs a loop around it.
- **Documents over 1 MB bypass the PSRAM buffer** and stream with TCP backpressure (an iPhone
  photo page is 6.4 MB of URF). For those a dropped upload during a pause still looks like a
  healthy pause until paper returns: the client's FIN waits behind its unsent data.
- **macOS's Supply Levels panel has a fixed layout (W-1137).** A row is a name and, on the
  right, a bar or macOS's own words: any negative level is "Level is unknown", except -3, "Level
  is OK". Nothing leaves the right side blank (a bar in the panel's colour draws as an empty
  outline), and level 0 always gets the warning triangle, whatever the low level. Names are forced
  to title case and inner capitals lowered ("AirWriter" shows as "Airwriter", "3 of 6" as "3 Of
  6"), and a newline ends the name. Colours run together stripe one bar. The type and high level
  change nothing, and a level over 100 is a full bar.
- **Testing that panel needs an AirPrint queue.** A queue added with `lpadmin -m everywhere` never
  asks the printer and shows "Information Not Available"; one whose PPD has `*APAirPrint: True`
  asks when the tab opens, and again only when the sheet is reopened.
- **`fixtures/checker.urf` cannot show printer desync.** Its 0x00/0xFF bytes print nothing when
  read out of sync; test resync with a mid-gray band.

## Wi-Fi and network

- **The setup network's password must be 8 to 63 printable ASCII.** WPA2 takes nothing else,
  so a set or changed password follows those rules even though signing in never needs them
  (W-1156).
- **The settings page gets no `crypto.subtle`:** plain http isn't a secure context. It carries
  its own SHA-256 (`crypto.js`). Keep the round constants in a closure: read as a global on
  every round, 100000 PBKDF2 rounds took ten times as long.
- **The home mesh: a fast scan joins the first node that answers.** It took a far node on
  channel 1 (−80 to −87 dBm) over a −46 dBm node in the same room; uploads ran at ~6 KB/s and an
  OTA failed. Firmware now scans all channels and joins the strongest AP; don't revert that.
- **One failed join sends the Wi-Fi driver to the next access point, and it stays there.** The
  driver moves on inside one connect, with no disconnect event, so the log shows only a join.
  Board 1 heard its room's node at −55 dBm, timed out in the key handshake with it (reason 15)
  three joins in four, and settled each time on one at −83 dBm (W-1244). `failure_retry_cnt`
  gives the strongest three more tries first. The log's `associated on channel N at M dBm` says
  which node a join landed on: the driver's own line has the address, which the log takes out.
  Why the handshake timed out is not known; the network ran WPA2/WPA3 with 802.11r on.
- **The ESP32's Wi-Fi hands EtherTalk frames over with an 802.3 length of 0.** Seen from a
  BlueSCSI's DaynaPORT (W-1078): the SNAP header and the DDP datagram are intact, the length
  field is not. `et_radio_normalize` rebuilds it from the DDP header; don't trust it.
- **Infinite Mac's emulators send unicast only to MACs starting `B2`.** Theirs all do
  (`ether_js.cpp`); any other destination is dropped, so a board with another MAC answers the
  Chooser's lookup and never gets the OpenConn. The zone MAC is `B2` and the station MAC's rest.
- **An OTA refused as "not signed with this board's key, or damaged" can be a cut upload.** Seen
  once on W-1076's bench with a correctly signed image (`python -m espsecure verify_signature
  --version 2 --keyfile firmware/keys/airwriter-release.pub.pem build/airwriter.bin` passed); the
  same file went in on the next try. Verify the image, then retry once.

## Serial, printer, LocalTalk

- **J2 needs Apple's crossover cable (590-0552-A / M0197).** Many reproduction "ImageWriter II"
  cables are wired straight and give a false "out of paper"; buzz pin 1 → pin 2 first (SPEC §2.4),
  or plug it from J2 to J4 and press test (the cable test, W-1055). The test can't reach pins 1/2
  (J4's are not connected), so a cable crossed on data but straight on the handshake passes.
- **AppleTalk sent into an ImageWriter prints junk, selected or not** (board 1, 2026-11-21,
  W-1179). 20 ENQs at a restart, a look and 520 echoes into an ImageWriter II on rev A's
  AppleTalk port fed about 3 sheets, junk every 8 or 9 lines with line feeds and form feeds. With
  SELECT off it took 20 echoes with nothing on paper and printed them when SELECT was pressed:
  a deselected ImageWriter keeps what it is sent, and looks like an empty socket (not ready).
  Nothing is sent on a rev 2026.11 socket until its port sense reads clear or LocalTalk is heard
  there, and nothing while the sense holds a printer (SPEC 3.19, Listening first); don't add a
  send that bypasses `localtalk_set_hold`.
- **A test cable from port 1 to port 2 makes the port sense read a printer** (rev 2026.11, by
  the circuit's numbers; W-1185). A socket on the printer job idles its driver at mark, about
  3 V on the other socket's pin 8, over Qa's threshold (1.8 to 2.9 V over parts and
  temperature); with DE off the TX pair's 4.7 k bias still holds it near 2.7 V, inside that
  spread. Anything that refuses on a low sense must tell a test cable apart: the cable test
  does it by the handshake (`cable_into_printer`).
- **TashTalk can go deaf to a fresh UART2 link with the node off** (seen once on board 1, W-1055):
  no transmit and no relay, while its CTS read ready and it took the 1024-NUL sync. A node-mode
  boot in between cleared it; the PIC is never reset by an ESP32 reboot. The cable test retries
  from a reset TashTalk (MCLR low 2 ms); its `dbg.reset` is 2 when the reset is what passed.
- **An empty U7 never answers, so silence looks like a free network.** With no PIC (or one not
  running TashTalk) CTS floats up through `uart_set_pin`'s pull-up and the node's bytes wait in
  UART2's ring; before W-1081 the node took 20 unanswered ENQs as a free node ID, went "online"
  and the panel played "LocalTalk on". `localtalk_start` now refuses (`ESP_ERR_NOT_FOUND`) unless
  TashTalk drains the 1024-NUL sync within 100 ms. A TashTalk that stops answering after the start
  still leaves the node running: anything sending through it must check `localtalk_tt_alive()`
  first (the cable test does, W-1063) or it fills the 2 KB ring and blocks with the nodes' lock
  held.
- **On rev 2026.11 a socket's UART has one driver at a time** (W-1186): the printer line's
  (`serial_out`) or its LocalTalk node's, never both. `serial_out_park(port, 1)` deletes the
  printer's; park the node (`localtalk_park`) before unparking the port, or the install fails
  and the port stays parked. A parked port's `serial_out` calls do nothing, so nothing reaches
  TashTalk at 9600.
- **Lock order for a socket's job: the job lock, then `s_lt_mx`** (W-1186). `sock_job_move`
  holds both while a socket changes hands, and `lt_go` (every node start and probe) holds
  `s_lt_mx` alone and checks the socket's job under it. Never take the job lock with `s_lt_mx`
  held. Without it a node could start between its park and the printer line's unpark and take
  the UART, leaving the port parked with its job reading printer.
- **The LocalTalk task must never wait inside a UART driver** (W-1186). One task serves both
  sockets' nodes, and a socket that takes the printer job has its driver deleted under the
  nodes' lock, so every read is `uart_read_bytes(…, 0)` under that lock; the task sleeps on a
  notification the drivers' receive interrupts give (`uart_set_select_notif_callback`). A read
  with a timeout outside the lock would run into a deleted driver.
- **An empty U7 and a PIC with LVP off both read device ID 0x0000** (DAT is pulled down). Only
  with TashTalk silent too does 0x0000 mean no chip (rev A's empty socket, the LC's missing U7); a chip flashed with stock TashTalk
  elsewhere answers on the UART and reads 0x0000 over ICSP.
- **`uart_set_pin` releases every pin the UART had, CTS included, before routing new ones.**
  Re-routing TX and RX alone (after lending them to RMT, which also moves IO18 off the IOMUX)
  leaves CTS tied to "clear" and overruns the printer; `serial_out_lend(0)` passes all three.
- **An aborted mid-strip write leaves the printer counting `ESC G` bytes**, so it prints the next
  job's header as dots. The next job resyncs with 1280 NULs, a period (it ends a list of tab
  stops, which takes NULs and CTRL-X for more of itself) and CTRL-X (`iw_resync`,
  `W-1041 Resync the printer after an aborted job so the next job doesn't print garbage`).
  **A new PAP connection doesn't start the printer afresh**: the Option Card passes each
  connection's bytes into the one stream, so an AppleTalk ImageWriter needs the resync too
  (`laser.c`'s `iw_take`, `iw_first`, `iw_give`; SPEC §3.14). Not covered: a board reboot
  mid-strip, and a Mac that prints straight to the card after AirWriter's job was cut.
- **No command empties an ImageWriter's memory; only its power switch does.** `ESC c` and
  CTRL-X are read through the same 2 KB as the data, so they wait behind what is already there:
  a job stopped while the printer is paused still prints its last strip or two at SELECT. A
  printer switched off and on has forgotten it, and a job carried on into it prints the rest of
  a strip as text. Rev 2026.11's port sense sees the power go and ends the job
  (`sock_power_lost`); rev A's handshake line reads 0 V off and -4.8 V deselected, both not
  ready, and its receive pin stays high through both (board 1, 2026-12-04: sampled every
  100 ms through 12 s deselected and 25 s switched off, no low and no break), so it waits out
  the stall limit and carries on if the printer returns inside it.
- **Never place the print head with `ESC F`.** On board 1's ImageWriter II (test page, round 1,
  2026-10-20) lines near one landed inches to the right, whole strips and single colour passes,
  while AirPrint streams, which never use it, print right. Skip blank columns with zeros (or
  `ESC V nnnn` + a zero byte, as Ghostscript's driver does) and place text with spaces in a fixed
  pitch.
- **A line that runs past 8 in wraps:** its overflow prints from the left margin on the same row
  (an `ESC F1144` "8" in proportional type landed at 0 in). A line of exactly 1152 dots prints.
- **Nothing prints above where the head sat at power-on.** The board can add paper ahead of a
  page or drop its top rows, never roll the sheet back, so paper loaded at the tear edge (about
  2 3/16 in above the head) loses that much of every page whatever the top margin. Load it under
  the paper bail. The printer can pull paper back (`ESC r`, LFs, `ESC f`: 1 3/8 in of fanfold
  went back cleanly on board 1, 2026-10-20), but it counts its page from its top of form: pulled
  back past it, a form feed only returns to it. `ESC v` sets top of form where the head is.
- **Board 1's ImageWriter has a dead top pin.** Every strip's first row is blank, so a one-dot
  rule on bit 0 does not print at all. The test page (W-1140) draws its rules a row thick
  wherever they fall, as a phone's page does, so on board 1 a rule on that row is missing: the
  printer, not the page.
- **`LT_DE` floats whenever the PIC is not driving it** (no PIC, or PIC held in reset, which
  tristates it). Tack 10 k across U6 pins 3–5 before connecting a LocalTalk network.
- **Never high-voltage program a PIC on the board.** VPP (~9 V) lands on ESP32 IO2
  (`LT_RESET`; through rev A's 1 k, straight on rev 2026.11) or, for rev 2026.11's U10, on IO42. The
  ESP32 flashes them over LVP and keeps CONFIG2.LVP set so they stay reprogrammable without
  high voltage (`pic_prog.h`).
- **TashTalk never says whether a frame went out.** It does the RTS/CTS handshake itself and
  drops a frame silently after 32 failed attempts, and it relays every frame but its own. Prove
  the transmit path with `POST /api/lt/echo` (body: a Mac's node number) and look for the echo
  reply in `GET /api/log`.
- **TashTalk's CTS (RA2 → IO6) is low when it can take bytes**, the ESP32 UART's own CTS
  polarity: no inversion. Its queue is 128 bytes and a frame can be 605, so flow control is not
  optional.
- **A LocalTalk job with no printer on J2 cannot finish.** The line reads off line and the status
  word says so; whatever the Mac sends fills the spool and holds its reads, and after
  `CONFIG_AIRWRITER_STALL_ABORT` the job is aborted (CloseConn). To take a job on the bench without
  a printer, build with `CONFIG_AIRWRITER_UART_LOOPBACK`: the line reads ready and the log checks
  the job's bytes as they come back (never on a board that should print).
- **The LocalTalk node owns IO4/IO5, which are also the PIC's ICSP lines.** The web UI's
  TashTalk flash refuses while the node runs: switch the AppleTalk Port off on the page (and
  build without `CONFIG_AIRWRITER_LT_BENCH`), restart, then flash. A chip without TashTalk never starts the node (W-1081), so it flashes
  straight from the AppleTalk Port card.
- **The Option Card's PAP status is a two-byte word, low byte first, not a string** (Apple TN
  NW20; `LT_IW_*` in `lt_node.h`). A LaserWriter-style `%%[ status: ... ]%%` string is wrong here.
- **Never report busy (bit 15) to a Mac about its own connection.** Mac OS 8.1's AppleTalk
  ImageWriter 7.0.1 opened PAP, read 0x8008 (busy + off line) and sent nothing until the
  connection timed out. Busy is only for the board printing someone else's job.
- **AppleTalk ImageWriter 7.0.1 ends a job with CloseConn, never PAP EOF**, after its last Data.
  So a CloseConn is the job's end and everything before it prints, on the port and through the
  relay alike; only a connection that times out or drops is a job cut short.
  It never reads back (no SendData to us), polls SendStatus about twice per chunk, writes ~88
  bytes per read with a flow quantum of 1, and sends the same native ImageWriter stream as serial
  (one short page: 11968 bytes, identical across prints). Once, the Mac sent a whole page and
  then tickled the connection for 10+ minutes without closing. Cause not found. Its next job's
  OpenConn now supersedes a connection silent for 10 s (`LT_PAP_STALE_MS`), and a job that has
  owed data for 5 min with the printer ready is closed (`LT_PAP_QUIET_MS`), so the printer is
  never held indefinitely.
- **A real Option Card reads one 512-byte packet per SendData** (flow quantum 1; W-1090, board
  1), about 1 KB/s: the test page takes about 90 s. It sends its own EOF straight after ours.
- **The card's 0x80 is the printer's colour-cartridge sensor, read only while selected.** A
  black ribbon and no ribbon both read clear: lift the colour ribbon out and press SELECT and
  it reads black until the ribbon is back and SELECT pressed again. `lwc_iw_ribbon` takes
  colour at once and waits 15 s for black after colour.
  On board 1 paper out read only as off line (0x08); 0x20 never showed.
- **The bench Mac's 8.1 install had no AppleTalk ImageWriter driver**, and the plain
  "ImageWriter" Chooser driver is serial only.
  Apple's `AppleTalk_ImageWriter_7.0.1.sea.bin` (Wayback copy of download.info.apple.com) works.
- **Rev A: U8's ~RE rides `LT_DE`, so U8 shuts down while the PIC transmits.** Deliberate: wake
  is ≤ 1.8 µs against LocalTalk's ~200 µs inter-dialogue gap. It mirrors the U6 bug fixed on
  08-22 but is not that bug; don't "fix" it. Rev 2026.11 has no U8: its THVD1452s wake in up to
  14 µs, so their ~RE is tied low and the receiver never sleeps; its output reaches the PIC's
  data pin through 2.2 k, which the PIC's own drive overrides while it transmits (W-1176).
- **A port record and the printer on the port can be of different families** (W-1103, W-1116). A
  StyleWriter answering on a port whose records are ImageWriters, or the reverse, is a record of
  its own once it has answered twice (`pr_port_seen_sw`, `pr_port_seen`: one answer is
  `PR_SEEN_AGAIN`), never a notice; meanwhile nothing in a record's language goes out to the
  other family's printer, by what is on the port now and what the work's own questions got,
  never the list's last answer (`pr_port_other_family` is in the core and host-tested; nothing
  on the board reads it). What phones are told follows the printer on the port (`pr_port_say`,
  `port_push`); jobs, the test page and cleaning follow the record they are for (W-1116's job
  commit): a job, test page or cleaning for a port record that is not the one on the port --
  another port record's printer is -- is answered busy or 409 "Connect <name> to the printer
  port first." (`pr_port_absent`, the port sink's `port_claim`, `port_page_refused`,
  `clean_head`); a job or test page takes its family, model and screen from its own record
  (`printers_record_*`), not the port's; an ImageWriter job on a quiet port sends no page byte
  until its own model answers `ESC ?` (`colour_ok` on `pr_job_gate`). **The gate is fed only
  what the job's own questions got (`s_job_heard`), never the list's `heard`**: the list's last
  answer is history (a StyleWriter that answered and was unplugged stays `pr_port_current`), and
  a gate read from it ended a quiet-port ImageWriter job at once with "Another printer was
  connected" (task 6 review, I1). For the same reason the job's wait in `ribbon_ask` is not
  guarded on the current record's mode; `lt_print_begin` reads `s_port_sw` (a StyleWriter now)
  or a StyleWriter sighting whose repeat is pending (`s_port_confirm`, the 500 ms the port task
  lets the lock go between the two answers, R16), not `pr_port_other_family`; and `sw_swapped`
  is an ImageWriter on the port now (`printers_port_on_is_imagewriter`), not the list's last
  answer. **A job's or test page's plain question goes before any ImageWriter byte whenever the
  line is up** (the wait's 5 s question too), and a StyleWriter answering ends the call with
  nothing else sent: a StyleWriter that raises its line and hears `ESC ?` first goes deaf until
  a reset, and an original ImageWriter record would then take its silence for its own line (task
  6 re-review, N2/N3). **A job's or test page's settle is its own**: `ribbon_ask`'s wait and
  serial_out's line task poll the same pin every 100 ms, so `s_ribbon_want`/`s_ribbon_due`
  (`printer_line_changed`, on the line task) may not be set yet when the wait sees the line up;
  keyed off them alone, a II switched on mid-wait would get its first `ESC ?` ~0.3 s after the
  line-up, too soon to answer, and with an original ImageWriter record listed its silence would
  read as the original's. The wait holds 2 s from its own first sighting of the line up (or to
  `s_ribbon_due`, whichever is later), never more than 2.5 s. `s_port_sw` flips only under the
  job lock (`port_sw_sync`): read it with the lock held wherever a decision sends bytes; the
  unlocked reads (`port_live`, `box_ready`, `status_json`, `printer_line_changed`) only show
  state and may be one flip behind. And a StyleWriter-first port
  (`port_policy.h`) gets `ESC ?` only after the plain question got nothing: `swfake.py` takes
  `ESC ?` for a letter it does not know and stops listening until a reset.
- **A StyleWriter's bytes at 57600 print nothing on an ImageWriter II at 9600** (board 1,
  2026-10-27): 300 plain questions a second apart, then the full sequence (`00 FF FF FF 49`, 2 s,
  `?`) once, each followed by a CR LF at 9600, left the paper blank but for the line feeds. So a
  look or a swapped port's question costs an ImageWriter nothing; the bytes that can mark paper
  go the other way, an ImageWriter's stream to a StyleWriter.
- **A StyleWriter's rect is as wide as its rows' whole bytes** (board 1's Color StyleWriter 2500,
  2026-11-02). Letter's printable width on the 2200, 2400 and 2500 is 2916 dots, and a rect that
  wide over 365-byte rows stopped the 2500 before its first row: `1` read busy for about 6 s after `L`,
  then `1` 00 and `2` 80, with `B` never rising. It counts a row's bytes from the rect's width
  rounded down. A 2920-dot rect printed the page. The session once read that `2` 80 as spurious
  (lpstyl's testers saw 80 with nothing wrong), so the page sat in `wait_room` to the 600 s
  stall limit with the phone showing Printing; now 80 with `1` not busy and nothing draining
  ends it after 10 s. TailTalk's rects are the printable width (fine on A4's 2832); lpstyl's
  are always 2920.
- **A Color StyleWriter 2500 goes dark on its own** (board 1, 2026-11-02): about 5 minutes after
  a job's end (`E l`) its light goes out and it answers nothing, `?` and `1` alike, until
  `00 FF FF FF 49` wakes it, answering 2 s later (a job's reset, the start-up reset, Look for
  Printers'). Left alone after a reset with no job it stayed awake past 11 minutes. A second
  reset close behind the first has left it dark, twice: the start-up full sequence's at 2 s and
  a session's at 7 s, where a single reset woke it two minutes later. So a waking printer gets
  10 s before a second reset, and a job's start up to three resets. It also went dark at once
  after the reset that ends a failed page, after one Look for Printers wake it went dark again
  10 s later, and once a job's first reset darkened it while it was awake and answering; two
  more got nothing for 30 s, and the job's closing reset brought it back 70 ms later. Forum
  threads on aging StyleWriters blame power-supply capacitors that brown out when the motors
  start, which a reset does: this one may be that. A page cut short
  (the board restarting mid-page) leaves it answering nothing but a reset as well. Plugged in
  while a job's three resets were going out (2026-11-30, W-1230) it answered none of them and
  the job failed at 53 s; the plain question found it 1 s later. An AirPrint job for a
  StyleWriter that is not answering resets once and then only asks `1` (SPEC 3.16, the
  session); the test page and a cleaning keep the three resets.

- **A Color StyleWriter 2500 reads busy whether it is or not** (board 1, 2026-11-07): `1`
  reads 11 from a reset on and 19 once what it was sent is done, idle, cleaning and after `E`
  alike, so its busy bit cannot say a cleaning has ended. Its 08 can: off from the reset, on
  26 s after a setup with `P` and 3.5 s after one without. A cleaning that waited for busy to go
  off, as TailTalk's does, showed Printing and held the job lock for the full 600 s, then reset
  the printer and failed, though the head was done in 26 s. A cleaning now ends on whichever
  comes first, busy off after on or 08 on after off (`wait_cleaned`).
- **A StyleWriter test page waits for whatever the board draws** (board 1's Color StyleWriter
  2500, 2026-11-07, `W-1133`). The page is drawn and sent from one task, and `serial_out` has no
  TX ring, so the link is idle while the board draws a row. Tracing the still life and the
  panels there stopped the 2500 twice partway down the page, the second time with the noises it
  makes at power-up; they are stored now (`tp_pictures.h`). Anything new on the page that costs
  the board time costs the printer the same: the type tester (W-1140) is stored too, and its
  rows only averaged down and screened as they are sent. The link itself is 57600 baud, 5.76 KB a second:
  the densest 400-row band (the still life beside its ramps) is 73 KB, about 13 s on the wire
  however fast it is drawn.

- **`serial_out_read` with a first wait of 0 does not wait at all**, and answers at once
  whatever the wait on a parked port or in loopback. A loop that reads the port for its pause
  spins a core. The StyleWriter adapter's pump (W-1193) waits a tick for a first byte only
  when it wrote nothing that round, and sleeps a tick itself if the read came back within one.
- **The StyleWriter adapter's locks, in order: the job lock, a link's lock, the pipe's**
  (W-1193). A link's task takes the job lock only without waiting (`swa_port_claim`) and never
  touches the port; the pump holds the job lock for the whole job and takes a link's lock only
  to have its adapter end the job (`swa_stop`, through `at_swa_owner_t.stop`), never the other
  way round. The adapter's `job_end` comes on whatever task holds its link's lock (the link's
  own, the page's offers, a node made anew), so it only marks the pipe ended; the pump does
  the rest. `swa_stop` from a link's own callback would re-enter the adapter.
- **A second capture buffer is a 300's page on rev A** (W-1193). The last Mac's job is kept
  in 256 KB of PSRAM for `/api/lt/job`; a StyleWriter adapter's job uses the same buffer
  (`at_capture_lend`) instead of one of its own, since rev A has about 115 KB left for a
  Personal LaserWriter 300's page (above) and board 1 has both printers' records. So the two
  routes share one capture: whichever Mac's job came last has it and the other answers 404.
- **No two resets of a StyleWriter inside 10 s, whoever sends them** (W-1193,
  `SW_RESET_GAP_MS`; the 2500 above is why). A Mac's driver resets the printer as its first
  bytes through the adapter's pipe, and the board cannot see that in the stream, so each
  socket keeps the time of its printer's last reset (`psock_t.sw_reset_ms`): stamped by
  `sw_ops_t.reset_sent`, which `sw_session.c` calls from the one place it writes the five
  bytes (`write_reset`: a job's start and abort, a cleaning, the test page, the full
  sequence, `sw_reset`), and at an adapter job's first write to the port. A Mac's request
  inside the gap is busy (`swa_port_claim`), and the adapter's close waits the gap out
  before its own reset and again before it gives the job lock (`swa_reset_hold`). Send the
  five bytes any other way and nothing knows. An AirPrint job that starts within 10 s of
  another session's abort is not held to it: a session paces only its own resets.
- **The adapter's reset can land inside a block.** A session cancels only between blocks
  (`send_block`), so its reset follows a whole `G` block. A Mac that vanishes mid-block
  leaves the printer waiting for the rest of it, and by the protocol the board's
  `00 FF FF FF 49` would then count as that block's data; InkTalk sends the same five bytes
  knowing no more. The pipe counts bytes and reads none of them, so it cannot pad the block
  out. Not tried on a printer.
- **Ask a Mac for lost ADSP bytes; don't wait for it to send them again** (W-1301). An SE/30
  printing over EtherTalk stopped mid-job twice on a poor Wi-Fi day: it stayed connected and kept
  sending for 38 s, and none of it was the next byte. `adsp.c` sends Retransmit Advice for a gap. A
  job cut short logs `no data for N ms; its Mac N bytes past ours, asked again N times`: past
  ours is lost data, 0 is a Mac that paused.
- **The adapter asks before it tells** (W-1193). The ADSP engine asks `room` for a connection
  before `opened` names it (inside `adsp_open`, and for the Request+Ack that accepts one), so
  `sw_adapter.c` answers for the pipe from its `opening` flag; and the adapter asks
  `job_room` from the moment `job_begin` returns 0, since the call-back's Open Request
  carries the window. The pipe must be begun before `job_begin` returns (`at_adapter.c`'s
  `t_begin`), or the Mac is told a window of 0.
- **An adapter name's socket is not its place in the offers** (W-1193). `swa_offer` keeps a
  record on the socket it was first given (0x89 or 0x8A) while it is offered, so the second
  StyleWriter does not move to 0x89 when the first is unplugged, under a Mac that chose it
  or printed to it. Go by the record id (`swa_name_t.id`), as the relay does for
  LaserWriters.
- **A Personal LaserWriter 300 drives a clock on HSKi, IO8 on rev A** (W-1102): 533 kHz while
  it is on. `serial_out` counts its edges with PCNT through the GPIO matrix, so the pad stays
  UART1's CTS. PCNT's counter is 16 bits (32,767 here): the line task counts for 50 ms of each
  100 ms (26,650 edges at 533 kHz), clears the count each window, and lets the unit accumulate
  past its limit so a window stretched by a busy core still counts true. Clocked is two windows
  running at 100 kHz or more; gone is 20 below (`serial_clock.c`), about 2 s: board 1's 300
  stopped its clock for under a second three times one afternoon with nobody near it
  (2026-11-13), and at two windows each showed on the phones as Offline and back. A stop ridden
  out is a warning in the log. While clocked, the line's level is never reported: it is
  noise.
- **IO17 is UART1's IO_MUX TxD pin.** A GPIO write reaches the pad only after
  `esp_rom_gpio_pad_select_gpio` moves it to the GPIO function; until then the UART still drives
  it. `qd_link_open` takes TxD from the UART with `serial_out_lend(1)` and does that first.
- **ESP-IDF's SPI slave reads chip select from a pad at every transaction's start** (W-1102,
  `qd_link.c`). `restore_cs` connects the pad named in `spics_io_num` to the chip-select input as
  each transaction loads, and `freeze_cs` ties it high at the end. Given `spics_io_num = -1` the
  driver never sets the signal number and would connect input signal 0, the flash's SPIQ, to a
  pad numbered -1. The link gives the driver TxD as chip select instead: TxD is a GPIO holding
  mark whenever the driver reads it, which is high, "not selected", on a board whose TxD is not
  inverted, and `post_setup_cb` then drives chip select from the matrix's constant 0 before it
  hands TxD to MISO; the chunk's end timer drives it from constant 1. No pad but TxD, RxD and
  HSKi is touched, so J6 and rev 2026.11's spare pins stay free. Untested on a board with
  `CONFIG_AIRWRITER_INVERT_TX`: there mark is low, the slave is selected a few microseconds
  early, and the read-back may fail every chunk. `spicommon_cs_initialize` also points TxD's
  output at the chip-select output for the moment between `spi_slave_initialize` and the link
  setting TxD back to mark.
- **The slave clocks out whatever follows its data while chip select stays low.** A chunk ends
  only when chip select rises, so each ends in a tail of 4,096 marks (7.7 ms at 533 kHz) and the
  end timer is armed from `post_setup_cb` as the chunk loads, aimed at the tail's middle: a rip
  that is slow to fill the next chunk can never leave one running past its tail. The spike's
  timer was up to 873 us late against a 960 us tail; `worst_end_us` is in the job's log line,
  and on board 1 it was never more than 1,828 us against the 4,096-mark tail's 3.8 ms half
  (2026-11-13).
- **A chunk's read-back can record nothing though the chunk went out** (W-1102, board 1,
  2026-11-13). About one chunk in 20 to 30, never the first after the link opens, the slave's
  result has `trans_len` of 0 to 7 bits, no more than the chunk's lead, while the clock is
  there. Sending such a chunk again printed its rows twice on the test page and a photo: it had
  reached the printer. `qd_link` counts it as `unchecked` and goes on, but only if the clock is
  toggling at that moment (`serial_out_clock_live`): `serial_out_clock` holds a pause of up to
  2 s as present, and a chunk that ended inside a pause never left, so it is short and the job
  ends Offline. A chunk with more bits recorded than its lead but fewer than sent is a failure
  too. The cause is not known.
- **The 300 says a page is done while the sheet is still coming out.** `8E 00` bit 2 comes about
  15 s before the sheet leaves the printer, while `83 01` bit 5 (paper moving) is still set. A
  job that went to Ready at page done would go Ready, then Printing again on the next status
  question; `qd_session_end` asks `83 01` and leaves the state Printing until the paper stops.
- **A 300's `83 02` `10` is no paper at the source it was told to use, and sets `83 01`'s fault
  bit too** (board 1, 2026-11-13). The cassette pulled out or empty, or the manual slot chosen
  (`83 4F`) and empty after a page from it: `83 01` `02`, `83 02` `10`, `82 00` `AC` (engine not
  ready); `83 2A` says which source has paper. Read as an engine fault, the phone said "check
  the printer" and a page mid-print failed; read as the cassette, the board said "check the
  paper cassette" with the cassette full after a manual-slot page. `qd_state_from` and the
  page's wait skip the fault bit while `10` is set and go by `83 2A`. The job's end sends
  `83 4C` after a manual-slot page: the printer otherwise keeps the slot, says it has no paper
  and pulls in any sheet put there.
- **A 300 takes the next page's rows while a page prints, and five things go with that**
  (W-1144; board 1's printer, 2026-11-13; SPEC §3.18 has the runs). `qd_session` keeps to each,
  and `qdfake.py` answers as the printer did:
  1. *Only the paper source goes before the next page's rows*: no `81 00`. Its print sequence
     (`83 2A`, `84`, `8B 8B` twice, `8A 01`) goes at the printing page's done (`8E 00` bit 2,
     with the printer's BREAK), never before: `8E`'s done is cleared by the read, so a done
     read anywhere, between rows too, must be counted.
  2. *The two pages share the memory.* 513,287 bytes of codes fit and 533,655 did not. Past it
     while a page prints, `8E 00` bit 0 and a BREAK, and both sheets come out blank, the
     printing one "done" early. A page's room is free at its done. `82 00` bit 0 never said
     full; don't wait on it. The session's limit for the two together is 500,000.
  3. *`81 00` while a page prints blanks that sheet* and no page done ever comes. It goes back
     to the start of the memory and clears nothing (`82 00` then says empty all the same). Send
     it between a page's `8A 01` and its done only to stop the page.
  4. *The offsets and width (`85` to `89`) are read as a page prints.* Sent for the next page
     3 s into a print, they moved both sheets. Change them only with nothing printing: a page
     on another sheet waits for the done.
  5. *Apple's jam recovery prints the page at the start of the memory*, the first since the
     last `81 00`, and a page loaded behind it survives and prints from its own print
     sequence. `8B 8B` sent straight after the recovery's `81 00` lands on that first page's
     start and blanks it (the bench's first two tries). After a recovery the printer writes
     from the start of its memory again, so the page after the one behind must start over
     with `81 00`. A jammed page that is not the first can't be had back this way: after
     a jam on page 2 the recovery printed page 1. A job sends its pages again from the copy
     it keeps (`qd_session.c`, `resend`) and never relies on the printer's reprint. The cover
     opened mid-page reads `83 01` `13`, `83 02` `0D`, and for about 3 s after it closes, and
     after `84 08`, the `83` questions go unanswered.
- **A 300 that says jam is to be sent nothing but questions, `8A 00` and the lights** (W-1144;
  board 1's printer, 2026-11-13, runs A4d and A4e). An `8A 01` sent while `83 02` says jam is
  kept: when the jam clears the printer feeds by itself, and `81 00` and `84 08` sent into
  that feed jammed it again. A jam during the second page of two usually has the first page's
  sheet in the path as well: after the cover closed `83 02` read clear once, then jam again
  until that sheet was out too. So a jam is gone only when `83 02` has stayed clear on reads
  3 s apart and `83 01` bit 5 (moving) is clear (`wait_clear`), and the recovery, a Cancel
  and an abort all hold back `81 00` until then. Rows were never tried with a jam or the
  cover showing: the session stops them, and `qdfake.py` fails a page sent any.
- **With a 300 on the port, HSKi's level means nothing.** The test button's cable-test branch
  reads that level for a printer that isn't there; with a clock it reads whatever edge it lands
  on. The button goes by `port_line_speaks()`, false when the port's printer is a StyleWriter or
  a 300, so a 300 gets its test page.

- **Apple's LaserWriter 300 driver waits for an ADSP end of message on every answer** (W-1301).
  Without one it hangs after the hello. The StyleWriter drivers count bytes and never needed it, so
  only `adsp_write_eom` sends one.
- **Never answer that driver busy.** A busy result when a job starts makes it say "Unable to
  communicate with shared printer" and give the page up. Hold the answer until the printer is free,
  and it waits. Closing the connection part way through a file reads the same way.

## LaserWriters (W-1082)

- **`gs` is aliased to `git status` in Wells's shell.** Call Ghostscript by path,
  `/opt/homebrew/bin/gs` (`brew install ghostscript`); the test scripts do.
- **Ghostscript 10 has no Level 1 mode** (`.setlanguagelevel` is gone). `pscheck.py` traps every
  operator outside `tools/rip/test/ps_level1_ops.txt` instead, plus the Level 2 names Ghostscript
  defines as procedures; trapping every procedure hangs Ghostscript.
- **Binary PostScript: exactly one LF after the procedure name.** The scanner eats one
  whitespace byte after a token; CR LF leaves the LF as the first data byte and shifts every
  row after it.
- **PAP to a LaserWriter: 512-byte Data packets, one ATP socket.** Bigger upsets a LaserWriter
  on LocalTalk; and the socket that sends OpenConn must be the responding socket it names, or
  the printer's SendData never arrives (TailTalk, on hardware, PR #26).
- **A LaserWriter's PAP connection carries many jobs: EOF ends a job, CloseConn the
  connection.** A Mac's LaserWriter driver sends a query (is Laser Prep in the printer?), reads
  the answer to the printer's EOF, then sends the document as the next job on the same
  connection, and closes only at the end; a LaserWriter, having answered a job's EOF with its
  own, asks for the next with a new SendData. Take the first EOF as the end and Print Monitor
  says "starting job" forever (W-1095: an SE/30 through the relay to a Personal LaserWriter
  NTR). The relay passes each EOF through (`LT_JOB_EOF`, `papc_open_multi`); the ImageWriter's
  connections and the board's own LaserWriter jobs stay one job each. The SE/30's driver sends
  four jobs (query, Laser Prep by `exitserver`, query, document) and closes as soon as the
  last EOF is out, before the printer's: a LaserWriter has every byte by then, so the relay
  finishes that job (`papc_finish`) rather than cancelling it and dropping what it still holds.
  A close with no EOF is finished the same way (the ImageWriter driver's, under LocalTalk): the
  relay cancelled those once, and the last 16 KB of a Mac's page could go missing.
- **The LocalTalk Option Card says EOF more than once, or not at all.** After it answers a job's
  EOF it often answers the read for a next job with another, about 10 ms later, with no job sent.
  A close that waits for "no EOF since the last job" waits for good, the job lock held and every
  Mac told busy (board 1, 2026-12-16): `papc_finish` goes by what we have sent and whether the
  printer has it, not by what it has said. After a stopped job it may say none, and the 30 s wait
  ends the connection. What it has is told by its TRel, which it sends for each answer, ahead of
  its EOF (read off the cable, 2026-12-16).
- **The Option Card goes on saying busy after a connection that died.** Its status word reads
  0x8080 for about 2 minutes, and it refuses an OpenConn with 8080 as the result rather than a
  PAP busy. It clears by itself.
- **Don't judge a Mac's connection by its node's `pap.open` from another task.** The node sets it
  a moment after its `pap_open` op says yes and clears it a moment after `job_end`, on its link's
  task. The laser task's tick could read it in between, take the Mac for gone and close the
  printer's connection as the job opened (seen on the host). `pap_relay.c` goes by the two calls
  alone; `pap_close` makes the second on every way out.
- **What the laser task decides about the client may be old by the time it is done.** The call
  waits for the client's link, and the last EOFs can pass both ways meanwhile. `papc_finish`
  looks again: waiting for an EOF that had already come would hold the job lock until the printer
  was switched off or the test button pressed.
- **`lt_node_init` resets a node's roles and its PAP client.** Every re-init (the AppleTalk
  port waking from quiet) re-applies `lt_node_set_serve` and `lt_node_attach`.
- **`laser.c`'s lock order is `s_client_mx`, a link's lock, `s_mu`.** The client's callbacks
  run under a link's lock and take only `s_mu`; Cancel-Job reaches the client as a flag, since
  `ipp_server` calls cancel under its own lock.
- **The printer list's NVS blob is `pr_rec_t`s as they are in RAM.** A field added to
  `pr_rec_t` (or to `lw_info_t`, inside it) changes the blob's size, and an older firmware (an
  OTA rollback, the known-good reset) then reads none of it, keeps it untouched and shares no
  printer. Keep new facts about a printer beside it under a key of their own, as W-1098's
  `seen` does (addresses and page counts). A yes or no may fit a bit an older firmware carries
  without reading, as W-1286's Darkness does in `ribbon`. A new kind or model (`pr_kind_t`,
  `pr_model_t`) is not a new key either: an older `pr_load` refuses the number. Bump `PR_BLOB_VER` (W-1103's
  StyleWriters made it 2), keep a reader for each older version in `pr_load`, and append,
  never insert. The bump is also what tells an older firmware the list is a newer one's, to
  keep; a list it merely cannot read is replaced. `pr_save` writes the lowest version that
  holds the list (1 until a record or notice names a StyleWriter), so an OTA rollback does not
  touch the printers of anyone with no StyleWriter. A StyleWriter's cartridge is no field of
  the record: it is `pr_live_t.cart`, read by the board. Version 4 (W-1102) adds the Personal
  LaserWriter 300's kind and model and nothing else; it is written only while the list holds
  one, versions 1 to 3 still load, and a board rolled back to a firmware before it keeps a 4
  untouched and shares nothing until the next update. Version 5 (W-1145) adds the Personal
  LaserWriter LS's model, the same way: written only while a record or notice names an LS;
  version 6 (W-1146) the LaserWriter Select 300's, written only while one names a Select. Each
  part of a list longer than 8 has a version of its own (SPEC §3.15).
- **A printer switched on is not ready at its first frame.** The NTR spends 8 s on LLAP ENQs
  (TashTalk passes other nodes' ENQs; `/api/lt` counts them in `frames`, not `heard`), then
  looks up its own name five times 2 s apart, and answers lookups only after that. Look after
  the last check (W-1098), not at the first sign of it.
- **A printer whose LocalTalk cable is plugged in while it is on says nothing.** Switched on, it
  sends ENQs and checks its name (the Option Card: about 10 s of ENQs, then nine checks); a
  cable plugged in sends nothing, so only a look finds it. The cables' own 5 s looks (W-1283)
  are what make that seconds.
- **A look's answer is not a status.** Timing SendStatus from a printer's last answer of any
  kind let the 5 s looks starve it: board 1 sent 2 asks a minute, not 12, so paper out and
  SELECT came late. `lwc_tick` times it from the last ask.
- **The preview server's port 8079 may be another session's.** `preview.py --port` runs one of
  your own.

## KiCad, board, fab

**Editing**
- **KiCad silently reverts external edits.** A session open before a scripted edit writes its
  stale copy back on save (ate the outline once, the design rules twice). Close KiCad (no
  `~*.lck` files) before editing, re-verify after.
- **konnect rewrites the whole schematic in its own order** (W-1176: a few parts' edit came out
  as a 7,000-line diff), and `kicad-cli sch upgrade --force` keeps whatever order it reads.
  Re-save the edited file with `kicad-cli sch upgrade --force`, then put the change back on the
  committed file with `tools_sch/keep_order.py`, and check the netlist matches before
  committing.
- **konnect `set_design_rules` and `set_board_size` corrupt this project.** The first writes
  rules into `.kicad_pcb` (KiCad 10 reads `.kicad_pro`: duplicate keys, unloadable board); the
  second appends a second outline. Edit `airwriter.kicad_pro` directly; rebuild outlines in script.
- **A generated `.kicad_mod` with unescaped `"` in `(descr ...)`** is malformed; KiCad drops the
  part from the board without complaint. Balance-check generated library files.
- **A footprint's rotation does not rotate its pad shapes.** Each pad carries its own angle in
  `(at x y ANGLE)`; omit it and pads land right but unrotated (four shorted pads on a 1 mm part).
- **Footprint zones store absolute coordinates.** Moving a footprint's `(at ...)` in a script
  strands its keepout (the WROOM keepout once sat 46 mm off the board).
- **pcbnew in-process:** `board.Remove()` corrupts later `FootprintLoad`/`GetNetInfo` (split
  scripts); `FootprintLoad` drops the library nickname from the FPID; footprint-owned rule areas
  are not in `board.Zones()`; deleting routed tracks leaves their clearance cut-outs frozen in the
  stored fill (refill with `ZONE_FILLER` in script — `kicad-cli --refill-zones` does not write back).
- **`board.Save()` randomizes every UUID** (the panel generator derandomizes; keep it), and
  `Fracture()` turns polygon holes into slit outlines, so `HoleCount()` reads 0 on reload. Verify
  by vertex count or render.
- **Zone nets are hierarchical.** Pads are on `/GND`; a pour made on `"GND"` was floating copper
  that DRC reported only as isolated islands. Check zone nets by string.
- **The stock WROOM courtyard fuses the module with a 48 mm RF rectangle.** Split them (body =
  courtyard, RF = rule area notched round fixed parts) or the flush antenna won't place.
- **Back-side parts' courtyards are not checked against front-side footprints.** A B.Cu part's
  through-hole landed 1.5 mm from a front LED once; check by hand.
- **The DIP-8 socket footprint's origin is pad 1**, 3.81 mm off the body centre in both axes;
  SW3's origin is pin 1, its plunger 3.95 mm away.
- **Re-importing a footprint from the library silently undoes board-level edits**: U1's
  0.20 → 0.30 mm thermal vias (drill floor) and J1's 3D model path (`docs/library.md`).
- **A board footprint keeps its own copy of the 3D model path**, so adding a model to the library
  fixes nothing already placed. Hand-written `.wrl` bodies render in KiCad but are absent from
  STEP/STL exports. A missing model is silent; run the check in `docs/library.md`.

**Routing**
- **The main-board order is fixed:** `place_leds.py` → strip wiring → `route.py --passes 60`
  (default 25) run detached → `stitch.py` once → prune vias in via-barred areas → refill with
  `ZONE_FILLER` → DRC `--refill-zones --schematic-parity --severity-all`. A finished route has no
  "unrouted" clause in Freerouting's completion line.
- **Freerouting hangs on KiCad's DSN** (fractional coordinates under `(resolution um 10)`; it
  spins forever in `normalize_traces`). `route.py` rounds every number. Recovery:
  `pkill -f freerouting.jar`.
- **Freerouting also hangs re-reading its own output**, so `route.py` wipes and routes from
  scratch every time (~15 s); `--keep-wiring` hangs on an already-routed board.
- **Run `route.py` detached with `nohup`.** Tool-shell resets kill plain background runs.
- **Every rule area exports to Freerouting as a hard keepout**, whatever its settings; a zone
  holding many outlines exports as one keepout the router drives through. Give each its own zone.
- **`stitch.py` has no undo and runs once per fresh route.** pcbnew's via `Remove()` does not
  survive `Save`, so a second run accumulates vias. It reads the pour, not rule areas, so prune
  vias it drops into via-barred areas. Its lattice box is hardcoded around U1; move it with U1.
- **Freerouting never repours zones.** Always DRC with `--refill-zones` (278 violations → 3).
- **Every `unconnected_items` entry is real, `Zone↔Zone` included.** KiCad calls a pad connected
  once it touches any GND copper, even a stranded island; N such edges mean N+1 GND clusters (ten
  ungrounded parts on 08-25). Verify with `tools_pcb/r12_gnd.py` (every GND pad on the main plane).
- **An "impossible" net is usually a single-track keyhole.** Widen the approach; never shorten the path.

**Rules and fab**
- **A rule that quietly permits an upgraded fab spec costs money at quote time.** Drill floor
  0.30 mm (0.20 is a PCBWay upgrade) and clearance floor 0.15 mm (98 violations hid at 0.12).
  Check `grep -E '^T[0-9]+C' fab/*.drl` before an order.
- **`hole_to_hole` was severity warning and hid a 0.186 mm via pair.** It is error now; still DRC
  with `--severity-all`.
- **PCBWay rejects copper within 0.4 mm of a V-score; KiCad's DRC checks the wrong rule** and stays
  green. The GND zones' seam edge sits at y 60.5 for this.
- **Fabs clip silk over exposed copper; neither DRC nor renders show it.** The `test` tag is a
  mask knockout for that reason.
- **The main board's silk reads with the sockets at the top, like the art.** A label placed in
  the board's frame at 0° prints upside down through the LC's lid; use 180° (270° running up
  the board), on the back too. `r13_check.py` fails any other angle. Keep KeepUpright off, or
  KiCad turns it back.
- **`kicad-cli pcb render` tints bare FR4 by the mask colour**, so glowing FR4 dots look black
  in renders.
- **The BOM must group by the DNP flag** or a DNP row swallows fitted parts (R8 was once left off).
- **`hardware/airwriter/fab/` is a stale rev A single-board package.** The order sources are
  `hardware/combined-fab.zip` (AirWriter) and `hardware/airwriter-lc-fab.zip` (AirWriter LC,
  the main board alone), both from `make_fab.sh` (`docs/ORDER-NOTES.md`).
- **`combine_boards.py` strips every net except `PANEL_AU`**, the decorative net that lets the
  test pad, annulus and tab art touch without a DRC short. Don't "fix" either end.

**Art panel (`hardware/panel/`)**
- **The art is drawn from the front, sockets at the top; the board's frame is upside down to
  it** (W-1153). Read `svg/*.svg` only through `front.board_art()` / `to_board()`, or
  `svg2poly.py`'s `front` argument. An export of Figma's Frames 16 and 17, the old drawing,
  stops the build: export "Frame 16 · from the front" and "Frame 17 · from the front".
- **svgelements yields `<mask>` content as ordinary elements** and ignores mask attributes; the
  generator strips defs and rect-crops masked paths.
- **The Figma export's final `<rect fill="white">` lives inside `<clipPath>`.** Hiding or deleting
  it clips the whole SVG to nothing.
- **`floors.py` warnings are expected**: 7 known, all 0.101 mm pinches (4 gold, 3 silk), accepted
  by Wells. It advises; it does not fail the build.
- **The SMTSO standoff seats need solid back-flood copper.** A dot window under a seat leaves
  nothing to solder to.
- **Board holes and panel seats are coaxial by construction** (`STANDOFFS` in
  `hardware/panel/emit_board.py`). Change them together or not at all.
- **LEDs map to dots by identity, `board = panel + (100, 60)`.** An earlier mirror rule was wrong.

## Enclosure

- **Front connectors are not coplanar.** Measured, the mini-DIN mating faces stand 2.75 mm proud
  of the board edge and the USB-C shell ~1.50 mm (enclosure spec §3). An old "all stand 2 mm
  proud" line was intent, not measurement.
- **The reset hole is in the east wall, on SW1's button axis**, not on the west wall at x = 100
  as an old note said.
- **Don't print a small hole sideways through a wall.** It comes out as a slit and marks the
  layers round it. The reset hole is drilled through a solid wall from a jig (`reset_jig.py`).
- **Heights the KiCad models get wrong.** SW3's footprint is `SW_PUSH_6mm_H13mm`, but the
  TS-1002-BR16026 stands 16 mm.
- **Measure the parts the case touches; the models are off.** Mini-DIN shells stand 13.04, not the
  STEP's 12.75 (`MINIDIN_TOP`). SW3's plunger is 3.1 at the lattice top tapering to 3.5, and it
  stands 0.2 E / 0.2 S of the model's axis (`TEST_PLUNGER_*`).
- **build123d `Compound & Box` returns an empty Compound** (0.11.1); `Solid & Box` works. Slice
  STEP assemblies one solid at a time (`components._bands`).
- **A boolean whose faces all coincide returns nothing** (OCCT). Let one body overshoot the other.
- **`fillet_2d` fails when the radius is longer than an adjacent edge.** Lengthen the edge (an
  overshoot into air costs nothing).
- **A wall that changes thickness behind a flat outside face prints a line up the outside
  there**, and no slicer setting removes it. The slicer stops and restarts its wall lines where
  the thickness changes, at the same spot on every layer, which stacks into a ridge you can
  feel; translucent PETG shows the change itself too. The old west-wall taper did this at both
  ends (2026-10-17). Keep each wall one thickness along its faces (`THIN_WALL`); change it only
  in height, or behind an opening. To check a design, slice it and look for path ends stacked
  near the outer wall.
- **A seam on a flat face always shows**, painted, grooved or scarfed: a 40 mm scarf that looked
  subtle on a test block printed lumpy across the tray's port face (2026-11-21). The tray's seam
  is painted on a rounded corner.
- **A recess prints in whole layers.** The slicer cuts each layer at its middle, so a recess
  prints as deep as the layers whose middles it reaches: 0.60 printed 0.72 on 0.30 + 0.42 layers.
  A recess one layer deep on the bed traps a single sheet of support that won't come out; make
  it two (`RECESS_DEPTH`, and the tray's layer-height range in `enclosure/README.md`).
- **Support's XY distance is to the line's centre.** At 0.3 with 0.62 lines the support's edge
  touched the foot pockets' walls and couldn't be pried out; 0.6 leaves a gap.
- **A printed bore comes out at least 0.30 under its drawn size.** A 2.80 bore bit the M2.5
  screws' thread (`TRAY_SCREW_CLEAR_D`).
- **Print the tray from its Bambu Studio project, not the `.gcode.3mf`.** Opening a
  `.gcode.3mf` slices it again from the plate's settings alone: every object and part setting
  (modifiers, height ranges, scarf) is gone.
- **kicad-cli's STEP export exits 2 on every run**, because KiCad 10 ships no SK6812MINI model.
  `components.export()` accepts exactly the NO_MODEL parts and names anything else; don't loosen
  that by trusting a stale `out/components.step`.
