# Licensing

Copyright © 2026 Wells Riley.

AirWriter is open hardware and open-source firmware. Each part of the repository carries the
licence that fits it; the full texts are in [`LICENSES/`](LICENSES/).

| Path | What it is | Licence |
|---|---|---|
| `firmware/`, `tools/`, `fixtures/`, `stats-worker/` | ESP32 firmware, host tools and their test data, and the statistics server | [GPL-3.0-or-later](LICENSES/GPL-3.0-or-later.txt) |
| `hardware/`, `enclosure/` | KiCad board and panel, case CAD and its printable outputs | [CERN-OHL-S-2.0](LICENSES/CERN-OHL-S-2.0.txt) |
| `docs/`, `AGENTS.md`, `CLAUDE.md`, the wiki | Documentation | [CC-BY-SA-4.0](LICENSES/CC-BY-SA-4.0.txt) |

Source files carry an SPDX header where the format allows one.

**Source location** (CERN-OHL-S §4): https://github.com/wr/airwriter

## Name and logo

The licences above cover the design, not the brand. "AirWriter" and the AirWriter logo are not
licensed under any of them. You may build, modify and sell hardware from this design under
CERN-OHL-S, but please give it a different name and don't use the logo, so nobody mistakes it for
the original. The same goes for the Wells Workshop name and mark, which the settings page shows in
its footer (`tools/webui/wells-workshop.svg`) and the main board carries on its back
(`hardware/airwriter/art/wells-workshop.svg`), and for the render of AirWriter the page uses as its
mark (`tools/webui/airwriter.webp`), which the statistics page shows too.

## Third-party material

The statistics page (`stats-worker/`) serves Apple's printer icons below from the firmware's
copies; `stats-worker/assets.mjs` copies them at deploy and none is committed there.

| Item | Where | Licence / terms |
|---|---|---|
| TashTalk 2.1.3 firmware (lampmerchant) | `firmware/components/pic_prog/tashtalk-2.1.3.hex`, source alongside | GPL-3.0; see that folder's `NOTICE` |
| URF line decoding, ported from `_cupsRasterReadPixels()` in OpenPrinting CUPS `cups/raster-stream.c` | `firmware/components/urf_decode/urf_decode.c` | Apache-2.0 (CUPS); compatible with GPL-3.0 |
| A patch to espressif/mdns 1.16.1 (Espressif), with a few lines of its source as context; the component itself is downloaded by the build | `firmware/patches/mdns-1.16.1-split-ptr-answers.patch` | Apache-2.0, as the component; compatible with GPL-3.0 |
| WS2812B-2020 3D model, KiCad libraries | `hardware/airwriter/lib/airwriter.3dshapes/LED_WS2812B-2020_PLCC4_2.0x2.0mm.step` | CC-BY-SA-4.0 with the KiCad libraries exception |
| Kycon KMDGX-8S-BS 3D model, from Kycon | `hardware/airwriter/lib/airwriter.3dshapes/MiniDIN-8_Kycon_KMDGX-8S-BS_RightAngle.step` | Manufacturer's model, redistributed for design use |
| Apple's colour ImageWriter icon, redrawn pixel for pixel, used as the printer's icon and the settings page's favicon and sidebar | `tools/icon/imagewriter.txt`, `firmware/components/ipp_server/icons/icon-*.png`, inlined in `firmware/components/webui/webui_page.html.gz`, and in the test page's letterhead, `firmware/components/testpage/tp_icons.h` | © Apple; not licensed under this repository's licences |
| Apple's icons for the ImageWriter LQ, the StyleWriters and the LaserWriters, pixel for pixel from Apple's drivers and printer descriptions, used as each printer's icon | `tools/icon/apple/*.txt`, the PNGs of the same names in `firmware/components/ipp_server/icons/`, inlined in `firmware/components/webui/webui_page.html.gz`, and in the test page's letterhead, `firmware/components/testpage/tp_icons.h` | © Apple; not licensed under this repository's licences |
| Apple's icons for a compact Mac (without its smile), an all-in-one Mac, a desktop Mac, a tower Mac and a PowerBook, from Apple's system software (`tools/icon/mkicons.py` names each file), used as each computer's picture | `tools/icon/computers/mac-*.txt`, `tools/icon/computers/powerbook.txt` | © Apple; not licensed under this repository's licences |
| Apple's Color StyleWriter tone curves and 16 x 16 halftone screen, and its printer icon (the Chooser icon, in Apple's colours) | `firmware/components/halftone/include/apple_tables.h`, `firmware/components/halftone/apple_tables.c`, `tools/icon/stylewriter.txt`, `firmware/components/ipp_server/icons/stylewriter-*.png`, the icon inlined in `firmware/components/webui/webui_page.html.gz`, and in the test page's letterhead, `firmware/components/testpage/tp_icons.h` | © Apple; extracted from Apple's Color StyleWriter 1500, 2200 and 2500 drivers by `tools/stylewriter/mktables.py`; not licensed under this repository's licences |
| Apple's Personal LaserWriter LS printer icon (the Chooser icon, in Apple's colours) | `tools/icon/apple/plwls.txt`, `firmware/components/ipp_server/icons/plwls-*.png`, and in the test page's letterhead, `firmware/components/testpage/tp_icons.h` | © Apple; extracted from Apple's Personal LW LS driver 7.1 by `tools/qdlaser/mkqdtables.py`; not licensed under this repository's licences |
| Apple's Personal LaserWriter 300 halftone screen and tone curve, and the PGRD table its driver sends a LaserWriter Select 300 | `firmware/components/halftone/include/apple_tables_lw.h`, `firmware/components/halftone/apple_tables_lw.c` | © Apple; extracted from Apple's LaserWriter 300 driver 1.1 by `tools/qdlaser/mkqdtables.py`; not licensed under this repository's licences |
| The scanline coder of lpstyl 0.9.9 (Monroe Williams, https://github.com/Godzil/lpstyl), ported for the host tests only | `tools/rip/test/lpstyl_encode.c`, `tools/rip/test/lpstyl_encode.h`; not in the firmware | [BSD-2-Clause](LICENSES/BSD-2-Clause.txt), © 1996-2000 Monroe Williams; the notice is kept in the file |
| Apple Garamond Light, subset to printable ASCII and a few marks, for the settings page's titles | inlined in `tools/webui/style.css` and `firmware/components/webui/webui_page.html.gz`; "AirWriter" and "Test page" set in it, as dots, in `firmware/components/testpage/tp_words.h` | © Apple; not licensed under this repository's licences |
| The common 5 x 7 dot-matrix character shapes, as in Hitachi's HD44780 character ROM (A00), retyped for the test page's small face | `firmware/components/testpage/tp_face.h` | The shapes follow the HD44780's 5 x 7 character set; the table is typed out here, not a copied file, and a few glyphs differ (the header names them). A common design with no licence text of its own |
| TeX Gyre Heros and TeX Gyre Termes (GUST e-foundry), regular, set in a pangram at five sizes as 1-bit rows for the test page's type tester, and Heros as the outlines of the caption over PCBWay's logo; the fonts themselves are not in the repository | `firmware/components/testpage/tp_type.h`, `hardware/airwriter/art/pcbway.svg` | [GUST Font License](LICENSES/GUST-FONT-LICENSE.txt) (the LaTeX Project Public License 1.3c, with a request to rename modified fonts) |
| PCBWay's logo, supplied by PCBWay for its credit on the main board's back | `hardware/airwriter/art/pcbway.svg`, printed on the back silk of `hardware/airwriter/airwriter.kicad_pcb` and the fab packages made from it | © PCBWay; not licensed under this repository's licences |
| Basilisk II's icon (macemu, `BasiliskII/src/Windows/BasiliskII.ico`, scaled to 128 px) | `tools/webui/basilisk-ii.png` | GPL-2.0-or-later; compatible with GPL-3.0 |
| Infinite Mac's favicon (mihaip/infinite-mac, `public/favicon32.png`) | `tools/webui/infinite-mac.png`, inlined in `firmware/components/webui/webui_page.html.gz` | Apache-2.0 |
| ESP-IDF and its managed components (Espressif) | fetched at build time, not in this repository | Apache-2.0 |
