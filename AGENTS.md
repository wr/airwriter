# AirWriter

AirPrint bridge for Apple serial printers. An ESP32-S3 dongle on the ImageWriter II's
mini-DIN-8 serial port presents the printer as a native IPP Everywhere printer, and shares it,
and any LaserWriter on AppleTalk, with phones, Macs and vintage Macs.

**This file holds instructions: what to read, how to build and test, and the rules. Edit it in
place; never append dated entries.** What the hardware and firmware do is `docs/SPEC.md`,
amended in place; designs are `docs/superpowers/specs/`; history is `git log`; open work is
Linear. When a fact here stops being true, change or delete it in the same commit that made it
false.

## Docs

| | |
|---|---|
| `docs/SPEC.md` | The build spec, amended in place. Read before touching hardware or firmware. |
| `docs/traps.md` | Gotchas still true, by topic. Read the section for what you are about to touch. |
| `docs/voice-and-tone.md` | How AirWriter writes: settings page, wiki, README, commits. Read before writing any of them. |
| `docs/cad-routine.md` | How to design, check and iterate printed parts. Follow it for any `enclosure/` change. |
| `docs/hardware-rev-a.md` | Rev A as built: geometry, deviations from the spec and why, rev B list. |
| `docs/hardware-rev-2026-11.md` | Rev 2026.11 as drawn: U3's channels, the GPIOs, what moved from rev A, the scripts that build the board. |
| `docs/library.md` | The custom KiCad library and 3D models. |
| `docs/sourcing.md` | Fab, parts, mini-DIN and PIC decisions. |
| `docs/prior-art.md` | TashTalk, TailTalk, lpstyl, InkTalk, Apple's StyleWriter drivers, AirTalk, ImageScribbler. |
| `docs/ORDER-NOTES.md` | PCBWay order notes for rev 2026.11. |
| `docs/KICAD-TOOLING.md` | General KiCad 10 / konnect / pcbnew playbook. |
| `docs/superpowers/specs/` | One design per feature, each amended in place. Read the dot-panel cover's amendment block first. |
| `enclosure/README.md` | Printing and assembling the case, and how the shop's 3D models are built from it. |

## Source of truth
- GitHub: github.com/wr/airwriter (public), remote `origin`. Everything committed is public.
  Never commit the Apple manuals, Apple's StyleWriter or LaserWriter 300 drivers or captures of
  them, third-party files without a licence (3D models above all), Wi-Fi credentials or other
  private details; history was rewritten once to take such things out
  (`tools/release/purge-history.sh`). Run `gitleaks git` before pushing anything unusual.
  Plans and dated reviews are kept outside this repo.
- Linear project: AirWriter (id: 9c428072-e8eb-4c3d-88e6-b3eadf604eed), team Personal
- Branch prefix: wells/
- PR mode: changes land as ready pull requests from `wells/` branches

## What's built

Rev A boards are built and print from iPhones, Macs and vintage Macs. Rev 2026.11 (called rev B
in Linear and older docs) is drawn and routed, not yet made. It has a build of its own
(ESP32-S3-WROOM-1-N16R8, board straps, no DIP switches, a handshake GPIO per port; SPEC §3.19),
which nothing has run on yet, the LC's one status light included. Its two sockets have the same
circuit, each with its own TashTalk, so either can be a printer port or LocalTalk (W-1176), and
its firmware works out each socket's job from what is plugged in and shares a printer on each
at once (W-1179), or joins a LocalTalk network on each, a node on both, and shares the
LaserWriters on each (W-1186). Its case, docs and page call J2 port 1 and J4 port 2; rev A keeps
printer port and AppleTalk port. Each socket also senses a serial printer that has power on its
receive pair (W-1185: IO39 for port 1, IO38 for port 2): a socket sends AppleTalk once its sense
reads clear or LocalTalk is heard there, and never into a printer with power.

- **Printers.** Tested on the ImageWriter II. The original ImageWriter and the ImageWriter LQ
  take the same stream and are expected to work, untested; docs say so rather than excluding
  them. The LQ's self-ID reply is taken from GSport's emulator; the original ImageWriter sends
  none, so it never prints in colour. ImageWriters offer continuous fanfold beside Letter, so
  an app that asks for a roll prints a banner up to 10 ft as one strip (SPEC §3.5, §3.8).
  An ImageWriter's page prints at Draft (half the dots across, about half the time), Normal or
  Best (each row from two passes half a strip apart, no lines between strips, about twice the
  time), as the job's own print quality asks: an iPhone's print sheet offers the choice, and
  comes up on best from Photos and normal from Mail (W-1269, SPEC §3.8). Its **Darkness**, set
  on its page, is Normal or Dark: Dark strikes every black dot twice at any quality, the colours
  once, in up to twice the time (W-1286). Printed on board 1 over AppleTalk with the colour
  ribbon; Draft in Dark, a black ribbon and an ImageWriter on the printer port are host-tested
  only. Its colour ribbon's tone curves and the black each hue takes are measured from a
  printed chart (`tools/chart`), the curves aimed halfway to MacPalette's contrast (W-1275).
  PostScript LaserWriters on AppleTalk are shared as
  printers of their own, tested on a Personal LaserWriter NTR only. An ImageWriter with the
  LocalTalk Option Card on AppleTalk is shared too, as an ImageWriter II with its ribbon read
  from the card, tested on board 1 (W-1090, SPEC §3.14).
  StyleWriters on the printer
  port, the seven models lpstyl covers (StyleWriter, II, 1200, Color 1500, 2200, 2400, 2500),
  are found by the plain question or named by the person, and print over AirPrint in colour
  with a colour cartridge. All seven are host-tested against a software StyleWriter; a Color
  StyleWriter 2500 prints in colour, tested on board 1, the StyleWriter II and Color StyleWriter
  1500 and 2200 are confirmed too, and the other three are untested. On rev A
  the others may need R9 fitted (`docs/hardware-rev-a.md`). A vintage Mac's own StyleWriter
  driver prints to them too (Ways in). A Personal LaserWriter 300 on the
  printer port is found by the clock it drives on HSKi and prints over AirPrint in gray, tested
  on board 1. A Personal LaserWriter LS is found and shared the same way, built from its own
  driver and expected to work, untested; docs say so. A LaserWriter Select 300 is found and
  shared the same way, built from its own driver (its page memory as well as the 300's path),
  untested; docs say so. A vintage Mac's own LaserWriter 300 driver prints to all three too
  (Ways in). Up to 32 printers are shared at once, any mix of the port's records
  and AppleTalk printers: 32 run on board 1, 28 of them software LaserWriters.
- **Ways in.** AirPrint (`image/urf`, Print-Job only) for phones and Macs. For vintage Macs, the
  LocalTalk port (TashTalk 2.1.3 in U7, which the ESP32 flashes over LVP) and three EtherTalk
  links: the board's own Wi-Fi, Basilisk II's UDP tunnel (port 6066) and Infinite Mac's zone
  relay (off until switched on). One job at a time across all of them, under one job lock.
  A vintage Mac's own StyleWriter driver (Apple's Color SW 2500 or Color SW 1500) prints to a
  shared port StyleWriter over any of them, with AirWriter as Apple's StyleWriter network
  adapter (W-1193: ADSP, SPEC §3.13): each is a name of its own in the Chooser, the Mac hears
  busy while the board prints anything else, and renaming it from the Mac renames the record.
  Tested on board 1: an SE/30 printed to the Color StyleWriter 2500 with Apple's Color SW 2500
  driver, on EtherTalk over Wi-Fi and on the LocalTalk cable. The Color SW 1500 driver's
  printers are host-tested only.
  Apple's LaserWriter 300 driver prints to a shared port QuickDraw LaserWriter the same way, with
  AirWriter as a Mac that shares it (W-1301: SPEC §3.18). That driver sends QuickDraw pictures and
  the fonts they use, and the board draws the page, in gray. Tested on board 1: an SE/30 printed
  text and a picture to the Personal LaserWriter 300 on EtherTalk over Wi-Fi, and text on the
  LocalTalk cable. The LS and Select 300 are untested.
- **Password.** A sold board's password is burned into its chip with its serial at the bench
  (`tools/bench`) and printed on its label. The setup network takes it and the settings page
  signs in with it; printing never asks. A board with none burned (rev A, a dev board) is open
  until its owner sets one. Nothing has run on a burned board yet.
- **Statistics.** Each board counts pages and jobs by printer model and, about once a day when
  idle, posts the counts to `stats-worker/`'s server with nothing that identifies it (W-1161,
  SPEC §3.21). On until a person unchecks **Share anonymous statistics**, on setup's Wi-Fi step
  or in About. Only a release signed with the release key reports. The server is deployed
  and also draws the public page, airwriter.wells.ee/stats (W-1231). Board 1 has reported from
  v0.6.0; a rev 2026.11 board never has.
- **Not built:** Mini vMac (LToUDP), PWG raster, HP LaserJets over serial (designed), colour
  on a colour LaserWriter (it prints gray), a StyleWriter's
  fast mode, a Select 300's PhotoGrade and its lower cassette.

Where things are (`firmware/components/` unless a path is given):

| | Code | Design |
|---|---|---|
| AirPrint, IPP attributes, icons | `ipp_server`, `ipp_attrs`, `printer_caps` | SPEC §3.2–3.5 |
| Job pipeline (1 MB PSRAM buffer) | `job_pipe`, `ripjob` | SPEC §3.4 |
| The job lock, as all but print jobs take it | `job_gate`; main's `real_job_on` | SPEC §3.12, §3.15 |
| Raster, halftone screens, colour inks | `urf_decode`, `resample`, `halftone`, `ripjob/ink.c`; the ribbon's tone curves are `ripjob/ribbon_tone.h` and a colour's black `ripjob/ribbon_black.h`, made by `tools/chart` | SPEC §3.6–3.8 |
| Serial port, flow control, printer state | `serial_out`, `imagewriter`, `printer_state` | SPEC §3.8–3.9 |
| Recovery, factory resets | `ota_health`, `firmware/bootloader_components/` | SPEC §3.11 |
| Signed updates | `fw_update` | SPEC §3.12 |
| LocalTalk, EtherTalk, PAP server, client and relay | `localtalk` | SPEC §3.13 |
| The StyleWriter adapter a Mac's driver prints through: ADSP, the adapter, its pipe and pump | `localtalk` (`adsp.c`, `sw_adapter.c`, `sw_pipe.c`, `at_adapter.c`); main's `swa_port_*` | SPEC §3.13, StyleWriters design ("Phase 2") |
| LaserWriters | `laser`, `ps_page` | SPEC §3.14 |
| The printer list, what the port asks | `printers` (`port_policy.c`) | SPEC §3.15, port-printers design |
| StyleWriters | `stylewriter` | SPEC §3.16, StyleWriters design |
| QuickDraw LaserWriters | `qdlaser` | SPEC §3.18, QuickDraw LaserWriters design |
| A Mac's LaserWriter 300 driver: the sharing Mac's side, and drawing its pictures and fonts | `localtalk` (`lw_share.c`, `at_share.c`), `qdpict`; main's `lws_*` | SPEC §3.18, QuickDraw LaserWriters design |
| The log | `logbook` | SPEC §3.17, log design |
| Status panel | `led_grid`; `tools/lights` renders every effect | status-language design |
| The chip's temperature (`/api/status` `temp`, `temp_max`) | `chip_temp` | SPEC §3.19 |
| Test page | `testpage` | test-page design |
| Cable test, TashTalk flashing | `cable_test`, `pic_prog` | |
| Settings page | `webui`; sources in `tools/webui` | settings-redesign design |
| Password and sign-in, the bench | `auth`, `webui_auth.c`; `tools/bench` | SPEC §3.20, setup-password design |
| Statistics: the counts, the daily report, its server | `stats`; `fw_update` sends it (`FWU_STATS`); `stats-worker/` | SPEC §3.21, statistics design |
| Print Jobs: the job printing, the last 20, who sent them, Cancel | `jobs`; main's `jobs_open*`, `jobs_ended`, `web_jobs_post` | SPEC §3.22 |
| Computers: every vintage computer heard, kept until removed | `computers`; `localtalk`'s `at_macs.h` | SPEC §3.23, settings-redesign design |
| Rev 2026.11's sockets: each one's job, what's plugged in, the port sense | `ports` (`port_detect_core.c`); main's `psock_t` | SPEC §3.19, rev 2026.11 board design, port-sense design |

The web UI and API are on port 80: `/api/state` (the page's one poll: status, printers, lt, et,
update, jobs and computers in one reply), `/api/status`, `/api/general` (settings), `/update` (OTA
upload), `/api/update` (GitHub releases), `/api/printers`, `/api/jobs`, `/api/computers`, `/api/lt`, `/api/et`, `/api/log`,
`/api/laser`, `/api/cable`, `/api/test`, `/api/restart`, `/api/erase`, `/api/localtalk/flash`,
`/api/lt/job` and `/api/sw/job` (the last vintage Mac's job as captured, an ImageWriter's or a
StyleWriter's, whichever came last),
`/api/mem`, `/api/panel` (the LED frame: 37 × RGB, little-endian 8.8) and `/api/auth/*`. On a
board with a password every route but the page and `/api/auth/*` answers 401 until the browser
signs in (`tools/webui/signin.py` for curl). The page's own addresses
(`/about`, `/about/log`, `/printers/2`, `/computers/2`) are listed in `webui_paths.h` and, for the preview,
`tools/webui/preview.py`. Some settings have no control on the
page: Top margin (`{"top_margin":N}`, 1/144 in, -216 to 144, default -144), dot gain
(`{"gain":N}`, 0–45, default 0) and, on rev 2026.11, each socket's job (`{"port1":"auto"}`,
`"printer"` or `"localtalk"`, and `port2`; default auto). `{"stats":false}` unchecks Share
anonymous statistics. A board with no Wi-Fi credentials runs its setup network,
`AirWriter-xxxx` (WPA2 with AirWriter's password; open on a board with none), at
http://192.168.4.1/.

## Rules
- Write UI text, wiki pages, the README and commit messages by `docs/voice-and-tone.md`. Name
  Linear issues by ID and title.
- Keep the docs true in the commit that changes what they describe: `docs/SPEC.md`,
  `docs/traps.md`, the relevant design's amendment block, and this file when a command or rule
  changes.
- The settings page makes no request off the board. Never hand-edit `webui_page.html.gz`;
  `tools/webui/mkheader.py` builds it, and the board sends it as it is, gzipped.
- When the wiki's Supported Printers page drops a printer's **Yes\*** star, add its model to
  `CONFIRMED` in `tools/webui/app.js` (a port printer's model, an AppleTalk printer's `product`)
  in the same change, so its page stops saying it isn't confirmed. When that page gains or
  loses a supported printer, change `ADD` there too: it is what **Add a Printer…** lists.
- Never hand-edit the test page's generated headers: after a change to `tp_scene.c` or
  `ink_gray`, `make -C tools/rip scene` traces `tp_pictures.h` again (the host tests fail until it
  does); `testpage/tools/mkart.py` writes `tp_words.h` and `tp_icons.h`, and
  `testpage/tools/mktype.py` `tp_type.h` (its fonts, TeX Gyre Heros and Termes, live in
  `~/.config/airwriter/type-fonts/`, never committed).
- Never hand-edit `ripjob/ribbon_tone.h` or `ripjob/ribbon_black.h`: `python3.14
  tools/chart/curves.py CHART.csv firmware/components/ripjob/ribbon_tone.h` and `python3.14
  tools/chart/black.py CHART.csv firmware/components/ripjob/ribbon_black.h` write them from a
  measured chart (Verification).
- Never change `fixtures/checker.expected.bin` (see Verification).
- Generate `.kicad_sch` and `.kicad_pcb` files with the tools, never by hand.
- Releases are cut only by `tools/release/release.sh`, by a maintainer.

## Toolchain
- **KiCad 10.0.6.** `kicad-cli` is not on PATH; on macOS it is
  `/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli`. Run `kicad-cli <sub> --help` before
  each subcommand (KiCad 10's CLI differs from 8/9-era training data).
- **pcbnew scripts** run on KiCad's bundled interpreter:
  `/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3`.
  `hardware/airwriter/route.py` does export DSN → round → Freerouting → import → DRC headless.
  Rev 2026.11's board is built from rev A by `tools_pcb/r13_build.sh` then `r13_route.py`,
  `r14_lc_light.py` and W-1176's `r15_clean.py`, `r15_place.py`, `r15_route.py`, `r15_silk.py`,
  `r15_names.py` and `r15_shell.py`, then W-1185's `r16_sense.py` and `r17_pcbway.py`
  (`docs/hardware-rev-2026-11.md`); never re-run them over hand edits.
- **Freerouting 2.2.4** on Java 25 (`hardware/airwriter/README.md`).
- **konnect** resolves `lib_id` only against KiCad's install directory, so the project libraries
  must be symlinked into the app bundle before any konnect placement (a KiCad upgrade removes
  the links):
  `ln -s "$PWD/hardware/airwriter/lib/airwriter.kicad_sym" /Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols/`
  and the same for `lib/airwriter.pretty` into `.../SharedSupport/footprints/`.
- **ESP-IDF v5.5.1** (esp32s3 tools). Source its `export.sh`, then from `firmware/`:
  - build: `idf.py build` (rev A); rev 2026.11: `idf.py -B build-2026.11
    -DAIRWRITER_BOARD=2026.11 build`, which keeps its own `sdkconfig.2026.11` and makes
    `build-2026.11/airwriter-2026.11.bin`. After a change to `main/Kconfig.projbuild`, add
    `reconfigure` once per build directory
  - flash over USB: `idf.py -p /dev/cu.usbmodemNNNN flash` writes the bootloader, partition
    table, a blank otadata, a blank known-good record and the app into ota_0, so the board boots
    that and its power-up reset returns to it (the printer stays not-ready until SELECT is
    toggled)
  - OTA: `curl -m 180 --data-binary @build/airwriter.bin http://<board>/update` (read "On a real
    board" first). It lands on trial in the slot that is neither running nor known-good:
    `/update` refuses another until `/api/status` shows `"trial":false` (up to 2 min). 409 while
    a job prints, or while printers are still being looked for (up to 20 s after start-up or
    Look for Printers), 400 for an unsigned or tampered image
  - Bonjour: `espressif/mdns` is pinned to 1.16.1 and built with
    `firmware/patches/mdns-1.16.1-split-ptr-answers.patch` (`docs/traps.md`). A local sdkconfig
    from before 32 printers needs `CONFIG_MDNS_MAX_SERVICES=34` and
    `CONFIG_MDNS_MEMORY_ALLOC_SPIRAM=y`; the build stops without the first
  - release: `tools/release/release.sh vX.Y.Z [notes]` from a clean `main` level with origin
    (`--dry-run` builds and checks only). It builds both boards from the defaults alone, never a
    local sdkconfig, and publishes `airwriter-esp32s3.bin`, `airwriter-2026.11.bin` and
    `airwriter.json`. The release that first ships sign-in sets `FWU_SIGNIN_FLOOR`
    (`fw_update_core.h`) to its own tag first; `tools/release/floor_check.py` refuses a release
    below the floor, or a floor at or below a release without sign-in, and a release built
    with `CONFIG_AIRWRITER_STATS_URL` off its default
  - a bench board's password: `CONFIG_AIRWRITER_TEST_PASSWORD` in the local sdkconfig (AirWriter
    menu) stands in for a burned one. Never burn board 1
- **Signing.** Every build is signed. `sdkconfig.defaults` signs with
  `firmware/firmware_signing_key.pem` (gitignored; the build says how to make one); an older
  local sdkconfig needs its five `CONFIG_SECURE_*` lines. A board takes an OTA image only if the
  key that signed its running image signed it, so a board flashed with your key takes only your
  builds. The release key never enters the repo; its public half is
  `firmware/keys/airwriter-release.pub.pem`.
- `firmware/sdkconfig` is gitignored and holds the Wi-Fi credentials (menuconfig, AirWriter
  menu); NVS namespace `wifi` overrides it. `sdkconfig.defaults{,.esp32s3}` only seed a new one;
  main.c refuses to build an sdkconfig without rollback, IDF's own factory reset, signing, or
  the PSRAM noinit segment the log needs.
- **Enclosure:** build123d; `enclosure/build.sh` runs the tests then writes `out/*.{step,stl}`.
  The lattice's part clearances come from kicad-cli's STEP export, so the build needs kicad-cli.
  `enclosure/tools/render.py` (PNG views) and `enclosure/tools/coupon.py` (fit-test cut-outs)
  need `enclosure/tools/requirements.txt`. Work by `docs/cad-routine.md`.

## Verification
- **Host tests:** `make -C tools/rip test` (every pure-C core, from the raster path to the PAP
  client, the ADSP engine, the StyleWriter adapter and the test page, and `laser.c` itself with
  its task, on `test/shim_rtos`'s stand-in for FreeRTOS: `VERBOSE=1 build/test_laser_board`
  prints the board's log) and `make -C tools/ipp test`.
- **Raster regression:** `make -C tools/rip regress`; `stream.bin` must match the fixtures byte
  for byte (gray, the iOS capture, and a synthetic sRGB page ripped in colour and as gray). No
  ESP32 needed. The checker fixture is pure black and white and must never change; the other
  three move with any change to a screen, the curve, the ink order or how strips are sent, and
  are regenerated with the reason in the commit. A blank strip is only its held line feed, in
  gray as in colour. `rip --colour --out-preview` draws a colour page in its four inks, and
  `rip --times` logs where each page's time went, as the board does.
- **Print quality:** `rip --quality draft|normal|best` rips a page each way; `python3.14
  tools/iwview/iwview.py STREAM OUT.png --dots DOTS.png` draws the raw dots, and Best's are
  Normal's. `make -C tools/rip test` holds that for both ribbons, and Draft's width
  (`test_iw_quality.c`). `--dark` rips any of them, or the test page, as a printer set to Dark
  (W-1286): the same test holds that every black dot is struck exactly twice, by two pins four
  apart below the first four rows, and each colour dot once.
- **Print chart** (python3.14 with numpy and Pillow): `tools/chart/chart.py` writes the chart
  as a URF and its patch list, printed on a board with an `ipptool` Print-Job;
  `tools/chart/measure.py` reads a scan of the sheet into a CSV of each patch's colour and its
  errors; `tools/chart/curves.py` makes `ribbon_tone.h` from that CSV, with `--had OLD.h` when
  the board that printed the chart already had a table, and `tools/chart/black.py` makes
  `ribbon_black.h` from its shade rows (`--had` the same way). `python3.14 -m unittest
  tools/chart/test_chart.py` holds them to the chart's own picture and to a made-up ribbon. Scans and CSVs are kept
  outside this repo. A ribbon fades from print to print, so compare charts printed together.
- **Test page preview:** every printer prints the same page (`testpage`). `tools/rip/build/rip
  --testpage colour --out-stream tp.bin` (or `black`, `unknown`) makes the ImageWriter's and
  `python3 tools/iwview/iwview.py tp.bin tp.png` draws it as ink on paper; `--sw-testpage`,
  `--qd-testpage` and `--ps-testpage` make the others' (below). The page has no printer type,
  but iwview needs the printer's font dot patterns for streams that do (a LocalTalk capture):
  extracted from the ImageWriter II Technical Reference's Appendix C into
  `~/.config/airwriter/iw-fonts/*.json` (or `--fonts`) and never committed; without them text
  draws as boxes.
- **LaserWriters:** `make -C tools/rip pscheck` (Ghostscript at `$GS` or `/opt/homebrew/bin/gs`)
  renders the rip's PostScript and requires its own dots, binary and hex, with every
  non-Level-1 operator trapped, and the test page (`rip --ps-testpage F [--hex]`) to render; `make -C tools/rip interop` prints with the firmware's PAP client
  to `etpeer.py`'s fake LaserWriter (lookup, query, print, busy, paper out, PostScript error,
  cancel, a silent printer) and its fake ImageWriter with the LocalTalk Option Card (W-1090: the
  status word, a stream byte for byte, busy, paper out, cancel, a card that never answers
  reads, and a page after a cut one, led by a resync and a form feed, with no text printed),
  then `etpeer.py tunnel print` to that fake over a wire that loses packets (W-1275).
  `tools/ipp/test/golden/` pins the IPP answers byte for byte.
- **StyleWriters** (Python 3 with numpy): `make -C tools/rip swcheck` decodes the rip's pages
  with `swfake.py` (a software StyleWriter) and the same dots coded with lpstyl's coder, and
  holds both to the dots the rip made; `make -C tools/rip swinterop` prints from `build/swhost`
  (the firmware's session on the host) to `swfake.py` over a pty, all seven models, each fault
  and a cancel (about 35 s); `make -C tools/rip swcaptures` holds Apple's drivers' captures to
  the session and skips without them; `python3 -m unittest tools/stylewriter/test_swfake.py
  tools/stylewriter/test_plain_question.py tools/stylewriter/test_untome.py`. `rip --printer
  stylewriter --model M --out-sw F` writes a page as the printer would be sent it, `rip
  --sw-testpage` the test page, and `swfake.py decode M F` draws either. Apple's drivers and
  captures live in `~/.config/airwriter/sw-drivers/` and `sw-captures/`, never committed.
- **The StyleWriter adapter** (W-1193; python3.14 with numpy): `make -C tools/rip test` holds
  the engine, the adapter, the pipe, the node, the offers and the 10 s between resets;
  `python3 -m unittest tools/ethertalk/test_adsp_peer.py` holds `etpeer.py`'s ADSP, two ends
  against each other; `make -C tools/rip swainterop` prints from `etpeer.py`'s Mac through
  `build/swahost` (the firmware's link, adapter, engine, pipe and pump on the host) to
  `swfake.py` over a pty and holds the page to the rip's dots: a 2500 and a II in Apple's
  order and lpstyl's, two StyleWriters, busy, the Mac gone at each point, the board's stop,
  a rename, a slow wire and one that loses frames (about 2.5 minutes, on the adapter's real
  timers). On a board: a Mac's Chooser lists the StyleWriter under its driver, a page prints,
  and the log ends `adapter job: N bytes to the printer, M back, printed`.
- **QuickDraw LaserWriters** (Python 3 with numpy): `make -C tools/rip qdcheck` decodes the
  rip's packets and the line the board clocks out with `qdfake.py` (a software Personal
  LaserWriter 300, with `--engine 0d` an LS, with `--engine 31` a Select 300 on page memory and
  with `--plain` too one on the 300's path) and holds both to the rip's dots, for each;
  `make -C tools/rip qdinterop` prints from `build/qdhost` (the firmware's session on the host)
  to `qdfake.py` over a pty: three and ten pages, each loaded while the last prints, then each
  fault, jams with pages sent again from the board's copy, a cancel, a printer switched off,
  an LS's pages, paper out and jam, and a Select's pages on both paths, a jam printed again from
  its memory, its front cover and paper out (about 35 s); `python3 -m unittest
  tools/qdlaser/test_qdfake.py`. `rip --printer plw300 --out-qd F` (or `plwls`, `sel300`,
  `sel300-plain`) writes a page as the printer would be sent it, `rip --qd-testpage F
  [--printer plwls|sel300]` the test page, and `qdfake.py decode F [--engine 0d|31] [--plain]`
  draws either. Apple's drivers live in `~/.config/airwriter/lw300-driver/`, `plw-ls-driver/`
  and `sel300-driver/`, never committed.
- **A Mac's LaserWriter 300 jobs** (W-1301): `make -C tools/rip test` holds the link's side
  (`test_lw_share`) and the drawing, what is left out on the way in and damaged files
  (`test_qdpict`; run it under `-fsanitize=address,undefined` after a change to `qdpict`). `make -C
  tools/rip build/lwshost` is the board's side on the host, for a Mac in Basilisk II to print to over
  its UDP tunnel, and `build/qdpview SPOOL FONTS OUT` draws a job's two files as the board does.
  `tools/qdpict/mkpict.py` makes a picture with one of each thing a job draws. Jobs captured from
  Apple's driver hold Apple's fonts: they live in `~/.config/airwriter/lw300-sharing-captures/`,
  never committed.
- **Firmware:** both boards' builds clean, then `python3 tools/stackcheck/stackcheck.py` and
  `python3 tools/stackcheck/stackcheck.py firmware/build-2026.11` (needs the toolchain
  `export.sh` puts on PATH): every task that makes ESP-IDF's deep calls keeps 1 KB of
  its stack spare by GCC's count. A local sdkconfig that fails it on `app_main` needs
  `CONFIG_ESP_MAIN_TASK_STACK_SIZE` 4608, as in `sdkconfig.defaults`. One made before W-1143
  runs the chip at 160 MHz: set `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y`.
- **Web page:** `python3 tools/webui/preview.py`, then http://localhost:8079/_states: every state
  at desktop and phone width, light and dark, before a change to the page goes to a board. The
  signed-out states sign in with
  `k7m2x9qp`, checked as the board checks it.
- **Password** (W-1156): `make -C tools/rip test` holds the core; `node tools/webui/test_crypto.mjs`
  the page's hashes; `python3 -m unittest tools/webui/test_signin.py` signs in against the
  preview; `python3.14 -m unittest tools/bench/test_labels.py tools/bench/test_sheet.py` (Pillow
  and numpy) holds the book, the block, a sheet through the rip and `qdfake.py` dot for dot, a
  Print-Job to `ippcap.py` and a burn against a stand-in espefuse.
- **Statistics** (W-1161): `make -C tools/rip test` holds the counts, the report, an accepted
  report and when the task sends, and that no record's name reaches a report;
  `cd stats-worker && node --test` holds the server's counting, its page and which hostname
  answers what, and fails if its list of port
  models or its LaserWriter icons differ from the firmware's. To watch a board report, a bench build with
  `CONFIG_AIRWRITER_STATS_URL` at a local `wrangler dev` (`stats-worker/README.md`); its log
  says `stats: sent`.
- **Log:** `make -C tools/rip test` holds the rings, the reader and the name removal, and fails
  if a log statement carries a document or person's name. On a board, `GET /api/log?n=500` after a
  restart or a power cut: the sequence numbers carry on across it, and repeated answers are the
  same size.
- **On a board:** with Top margin at 0 (`POST /api/general {"top_margin":0}`), an `ipptool`
  Print-Job of `fixtures/checker.urf` prints crc32 `8ee84844` (2672 bytes, the same as
  `checker.expected.bin`). At the default (-1 in) the checker, which sits in the page's top
  inch, prints blank (crc32 `0e5fc630`, 9 bytes). After an OTA, `/api/status` reaches
  `"trial":false` with the new `version`.
- **Schematic:** `kicad-cli sch erc` → 0 errors; 43 known warnings (40 `lib_symbol_mismatch`,
  3 `isolated_pin_label`: TXD0, RXD0 and rev 2026.11's spare IO40).
- **Board:** `kicad-cli pcb drc --severity-all --schematic-parity --refill-zones` on
  `hardware/airwriter/airwriter.kicad_pcb` → 0 errors, 0 unconnected, 5 `lib_footprint_mismatch`
  warnings, no field-parity warnings. Treat any unconnected item as real; `tools_pcb/r12_gnd.py`
  checks that every GND pad is on the main plane. The combined panel under its default rules
  shows only known items (~218 false clearance, 6 copper_edge and 4 silk_edge where J1, J2, J4
  and U1 meet the edge, 16 hole_clearance where NPTH holes meet the pours, 6 seam
  invalid_outline). Rev 2026.11's netlist gate:
  `python3 hardware/airwriter/tools_sch/check_rev2026_11.py <kicadxml netlist>`; its board gate,
  on KiCad's python: `hardware/airwriter/tools_pcb/r13_check.py` (pads 0.30 mm from the edge,
  silk on the board and turned to read with the sockets at the top, D3's K, SW1's RESET, the
  logo on top and the nameplate on the back).
- **Fab packages:** `python3 hardware/combine_boards.py` then `sh hardware/combined/make_fab.sh`
  writes AirWriter's panel (`hardware/combined-fab.zip`) and the LC's main board
  (`hardware/airwriter-lc-fab.zip`), and asserts their position-row counts and the 0.30 drill
  floor (`docs/ORDER-NOTES.md`).
- **Instruction card:** `tools/card/.venv/bin/python tools/card/card.py` builds the flat card
  and one-up and two-up duplex Letter proofs. See `tools/card/README.md` for fonts, print settings and the
  crease guide. Keep the fonts and generated PDFs out of git.

## On a real board
- **A board with a password answers curl 401.** `python3 tools/webui/signin.py http://<board>`,
  then add `-b ~/.config/airwriter/cookies.txt` to each curl (OTA included).
- **Read the console only through `idf.py monitor` under `script`.** A raw pyserial open drops
  the S3 into download mode. From a non-TTY shell:
  `script -q LOG idf.py -p /dev/cu.usbmodemNNNN monitor </dev/null &`, then
  `pkill -f idf_monitor` and strip ANSI from `LOG`. OpenOCD (`board/esp32s3-builtin.cfg`) beside
  the monitor reads registers live, but a gdb attach halts both cores and detaching can reset
  the board: never with a job on paper. `thread apply all bt` names where every task waits.
- A slow upload is the link until proven otherwise: check `rssi` in the `doc_begin` log.
- Holding `test` through power-up for 5 s erases the settings and boots the known-good slot. A
  board whose sdkconfig has no Wi-Fi credentials comes back on its setup network (open, or with
  its test password). To keep
  the reset's own log, attach `idf.py monitor --no-reset` before it.
- Rev A sometimes powers up in the S3's download mode (power LED only, panel dark, no Wi-Fi);
  `docs/traps.md` says how to tell and how to get out.

## Layout
```
hardware/airwriter/   KiCad 10 main board (sch, pcb, lib/, route.py, stitch.py, tools_pcb/)
hardware/panel/       art panel generator (Figma SVG, drawn from the front and turned by
                      front.py → panel.kicad_pcb), and the LC's
                      acrylic top laser file (svg/lc.svg → lc_top.py → airwriter-lc-top.svg)
hardware/combined/    the snap-apart order panel and make_fab.sh
firmware/             ESP-IDF 5.5 app (components/, above); bootloader_components/ holds the
                      bootloader's pin clamps and power-up reset
tools/rip/            host build of the raster path + host tests for the pure-C cores; swhost
                      (swprint for owners) is the StyleWriter session on the host, qdhost the
                      Personal LaserWriter 300's and LS's, swahost the StyleWriter adapter
                      a Mac's driver prints through, lwshost the shared LaserWriter 300 and
                      qdpview its drawing
tools/stylewriter/    swfake.py (a software StyleWriter and page decoder), mktables.py and
                      untome.py (Apple's tables and icon out of its drivers), the owners'
                      README, capture.md (the Apple-driver capture rig), and their tests
tools/qdlaser/        qdfake.py (a software Personal LaserWriter 300 or LS and page decoder),
                      mkqdtables.py (Apple's 300 screen and curve, and the LS's icon, out of their drivers),
                      and their tests
tools/qdpict/         mkpict.py, a QuickDraw test picture for a Mac's LaserWriter 300 jobs
tools/ipp/            IPP host tests and gpa_server (the real encoder on localhost for ipptool)
tools/ippcap/         stub IPP server that captures a Print-Job body (how fixtures were made)
tools/ethertalk/      etpeer.py, a software EtherTalk Mac for the tunnel and the relay (PAP
                      as the ImageWriter and LaserWriter drivers, ADSP as the StyleWriter
                      driver), a fake LaserWriter and a fake ImageWriter with the LocalTalk
                      card; test_interop.py, test_adsp_peer.py,
                      test_sw_adapter_interop.py
tools/webui/          settings page sources; mkheader.py generates firmware's webui_page.html.gz;
                      preview.py serves the page in any of states.json's states with no board
tools/chart/          the ImageWriter's print chart: chart.py makes it, measure.py reads a scan,
                      curves.py writes ripjob/ribbon_tone.h and black.py ripjob/ribbon_black.h
                      from the measurements
tools/icon/           the printer icons as pixel grids (apple/, one per Apple icon), and computers/,
                      the settings page's pictures of computers (W-1299); mkicons.py writes
                      ipp_server/icons/*.png, and a new set also goes in ipp_icons.h and that
                      component's CMakeLists.txt
tools/iwview/         iwview.py draws any ImageWriter stream (test page, a LocalTalk capture) as paper
tools/lights/         the wiki's GIF of every panel light effect, played through led_grid_core;
                      after changing an effect, `make -C tools/lights OUT=<wiki>/images/lights`
tools/release/        release.sh (build, check, sign, publish), tamper.py (refusal-test images)
tools/card/           instruction cards, Letter proofs and the 3¾ × 5 scoring board
tools/bench/          bench.py: label sheets on the Personal LaserWriter 300, and each board's
                      serial and password burned into its chip (W-1156)
tools/stackcheck/     stackcheck.py: worst-case stack of the tasks that make ESP-IDF's deep calls
fixtures/             captured URF samples and expected streams
stats-worker/         the statistics server (W-1161) and its public page (W-1231): a Cloudflare
                      Worker and D1 database, deployed by hand with wrangler, never by a
                      firmware build or a release
enclosure/            3D printed case (build123d): tray, LC frame and lid, Pro lattice; out/*.stl committed
```

## Licence
`LICENSE.md` maps paths to licences (texts in `LICENSES/`): firmware, tools and fixtures
GPL-3.0-or-later; hardware and enclosure CERN-OHL-S-2.0; docs CC-BY-SA-4.0. The AirWriter name
and logo are not licensed. New source files carry an SPDX header; anything third-party goes in
`LICENSE.md`'s table before it's committed.
