# AirWriter

AirWriter is an open-source adapter that shares your vintage Apple printer
over AirPrint and AppleTalk at the same time.

Plug your ImageWriter II into AirWriter and it shows up in the Print menu
on your iPhone and the Chooser on your Macintosh SE/30. Print a photo from
your phone, then a drawing from MacPaint. Everything stays plugged in.

AirWriter is open hardware. You can build your own or buy one assembled.
The [first batch of 40](https://shop.wells.ee/products/airwriter/?ref=github-readme)
ships in late January.

As featured in [RetroPC NEWS](https://retropcnews.com/archives/13103)

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="docs/images/airwriter.jpg">
  <img src="docs/images/airwriter-print.webp" width="600" alt="Selecting Apple ImageWriter II on an iPhone and printing a color Christmas banner on fanfold paper">
</picture>

## How it works

AirWriter has 2 printer ports. Plug an ImageWriter II into one and a LaserWriter
into the other, and both appear in the Print menu. With printers on a LocalTalk
network, AirWriter can share up to 32 printers in all. [Check your model](../../wiki/Supported-Printers).

[Setup](../../wiki/Setup) takes about 5 minutes on your phone. Join AirWriter's Wi-Fi, check the
printer list and choose your home network. That's it. There's no app or driver
to install on your iPhone, iPad or Mac. If your ImageWriter II has a color
ribbon, even photos from your camera roll print in color.

For [vintage Macs](../../wiki/Vintage-Macs-(LocalTalk)), connect AirWriter to your LocalTalk network or directly to
the Mac's printer port. The ImageWriter II doesn't need a LocalTalk card.
You can even print from MacPaint in [Infinite Mac](https://infinitemac.org/)
in a browser.

<img src="docs/images/airwriter.jpg" alt="AirWriter on a stack of fanfold paper next to an ImageWriter ribbon" width="520">

AirWriter's matte black front panel is a circuit board. The lettering is
gold, and the fiberglass itself diffuses the light from 37 RGB LEDs. A rainbow
sweeps across the [status lights](../../wiki/Status-Lights) on startup. When the printer is idle, a few dots
glow like fireflies.

All this for a [birthday banner](https://bannerama.wells.ee/).

## Supported printers

The goal is to support every printer Apple made. So far, AirWriter has printed
on an ImageWriter II (with and without the LocalTalk card), a StyleWriter II,
a Color StyleWriter 1500, 2200 and 2500, a Personal LaserWriter NTR and a
Personal LaserWriter 300.

| [<img src="firmware/components/ipp_server/icons/icon-128.png" width="64" alt=""><br>ImageWriter](../../wiki/Supported-Printers#imagewriters) | [<img src="firmware/components/ipp_server/icons/sw2-128.png" width="64" alt=""><br>StyleWriter](../../wiki/Supported-Printers#stylewriters) | [<img src="firmware/components/ipp_server/icons/plw-128.png" width="64" alt=""><br>LaserWriter](../../wiki/Supported-Printers#laserwriters) |
|:---:|:---:|:---:|
| Dot matrix | Inkjet | Laser |

Select a printer family above to see the full list. Models marked with an
asterisk are expected to work but still need a print test.

## Setup and support

AirWriter uses 2.4 GHz Wi-Fi and USB-C power (5 V, 2 A).
The [wiki](../../wiki) covers setup and [troubleshooting](../../wiki/Troubleshooting). [Firmware updates](../../releases)
install over Wi-Fi.

Ask a question on [Discord](https://discord.gg/gACNgfyB7k) or
[open an issue](https://github.com/wr/airwriter/issues).

## Hardware and firmware

The front panel has a matte black solder mask and an immersion gold (ENIG) finish.

An ESP32-S3 receives print jobs over Wi-Fi and converts each page to the printer's
native format. For the ImageWriter II, that includes dithering the image and working
out which pins to fire on each pass of the print head.

| Path | Contents |
|---|---|
| [`firmware/`](firmware/) | ESP-IDF application (ESP32-S3) |
| [`tools/`](tools/) | Host builds of the raster and IPP code, tests, fixtures and the settings page |
| [`hardware/`](hardware/) | KiCad board and front panel |
| [`enclosure/`](enclosure/) | Case and light-guide lattice in build123d, with printable STLs in `out/` |

Firmware builds with ESP-IDF 5.5 (`idf.py -C firmware build`). Host tests run anywhere with a C
compiler. Run `make -C tools/rip test regress` and `make -C tools/ipp test`. [`AGENTS.md`](AGENTS.md) has the full
toolchain notes.

## Credits

LocalTalk runs on a small PIC chip with Tashtari's [TashTalk](https://github.com/lampmerchant/tashtalk). Monroe
Williams worked out the StyleWriter's serial protocol in the 1990s and wrote
[lpstyl](https://github.com/Godzil/lpstyl). FeralFirmware took Apple's StyleWriter and LaserWriter 300
drivers apart for [TailTalk](https://github.com/FeralFirmware/TailTalk) and InkTalk. Thank you all.

## License

Firmware and tools are GPL-3.0-or-later, hardware and enclosure CERN-OHL-S-2.0, docs CC-BY-SA-4.0.
See [`LICENSE.md`](LICENSE.md), which also covers third-party material.
