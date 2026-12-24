#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds firmware/components/webui/webui_page.html.gz from the sources here.

The config page is written as ordinary HTML, CSS and JavaScript so it can be
opened in a browser and worked on, then made into one page and gzipped for the
firmware, which sends those bytes as they are (webui.c page_get). Edit
style.css / body.html / app.js and run this; never edit the generated file.

    python3 tools/webui/mkheader.py
"""
import base64, gzip, importlib.util, json, pathlib, re, sys

HERE = pathlib.Path(__file__).parent
OUT = HERE / "../../firmware/components/webui/webui_page.html.gz"
MASK = HERE / "../../firmware/components/halftone/bluenoise64.h"
MKICONS = HERE / "../icon/mkicons.py"
LOGO = HERE / "wells-workshop.svg"
# AirWriter itself, from the shop's render (Wells's own; LICENSE.md, name and logo)
AIRWRITER = HERE / "airwriter.webp"
# Infinite Mac's card icon (LICENSE.md, third-party material)
INFINITEMAC = HERE / "infinite-mac.png"
# Basilisk II's own icon, a computer's picture in Computers (LICENSE.md)
BASILISK = HERE / "basilisk-ii.png"

def bluenoise_js():
    """The firmware's 64 x 64 blue-noise tile, as a base64 string for the
    preview: the same bytes, so the sheet screens as the printer does."""
    body = MASK.read_text().split("{", 1)[1].split("}", 1)[0]
    vals = bytes(int(v) for v in body.replace("\n", "").split(",") if v.strip())
    assert len(vals) == 64 * 64
    return "const BLUENOISE='%s';\n" % base64.b64encode(vals).decode()

RIBBON = HERE / "../../firmware/components/ripjob/ribbon_tone.h"

def ribbon_js():
    """The colour ribbon's tone curves (ribbon_tone.h), the firmware's own bytes: yellow,
    magenta, cyan, black, 256 each, so the ImageWriter's colour sample is toned as a page is."""
    src, vals = RIBBON.read_text(), b""
    for ink in ("IW_YELLOW", "IW_MAGENTA", "IW_CYAN", "IW_BLACK"):
        body = re.search(r"\[%s\] = \{(.*?)\}" % ink, src, re.S).group(1)
        one = bytes(int(v) for v in body.replace("\n", "").split(",") if v.strip())
        assert len(one) == 256, (ink, len(one))
        vals += one
    return "const RIBBON_TONE='%s';\n" % base64.b64encode(vals).decode()

BLACK = HERE / "../../firmware/components/ripjob/ribbon_black.h"

def black_js():
    """The black a colour takes for its depth (ribbon_black.h), the firmware's own bytes: red,
    yellow, green, cyan, blue, magenta, 256 each, so the colour sample is split as a page is."""
    body = re.search(r"ribbon_black\[6\]\[256\] = \{(.*)\};", BLACK.read_text(), re.S).group(1)
    vals = bytes(int(v) for v in re.findall(r"\b\d+\b", re.sub(r"//[^\n]*", "", body)))
    assert len(vals) == 6 * 256, len(vals)
    return "const RIBBON_BLACK='%s';\n" % base64.b64encode(vals).decode()

APPLE_SW = HERE / "../../firmware/components/halftone/apple_tables.c"
APPLE_LW = HERE / "../../firmware/components/halftone/apple_tables_lw.c"

def apple_js():
    """Apple's screens and tone curves (LICENSE.md), the firmware's own bytes, for the
    sample of a StyleWriter's or a QuickDraw LaserWriter's Apple screen."""
    def table(src, name, n):
        body = re.search(r"\b%s(?:\[\d+\])+ = \{(.*?)\n\};" % name, src.read_text(), re.S).group(1)
        vals = bytes(int(v, 16) for v in re.findall(r"0x[0-9A-Fa-f]{2}", body))
        assert len(vals) == n, (name, len(vals))
        return base64.b64encode(vals).decode()
    parts = [("s16", APPLE_SW, "apple_screen16", 256), ("cs", APPLE_SW, "apple_tone_cs", 512),
             ("sw", APPLE_SW, "apple_tone_sw", 512), ("lw8", APPLE_LW, "apple_lw_screen8", 64),
             ("lwt", APPLE_LW, "apple_lw_tone", 256)]
    return "const APPLE={%s};\n" % ",".join("%s:'%s'" % (k, table(f, n, c)) for k, f, n, c in parts)

def favicon(body):
    """The tab's icon until the page knows a printer, and with none: the Printers pane's own
    tile. app.js's tabIcon puts the printer's icon and status there."""
    glyph = re.search(r'<symbol id=g-printer viewBox="0 0 16 16">(.*?)</symbol>', body).group(1)
    svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32" width="64" height="64">'
           '<rect width="32" height="32" rx="8" fill="#2a2a28"/><g color="#fff" transform="translate(6 6)scale(1.25)">'
           + re.sub(r"=(currentColor|evenodd)", r'="\1"', glyph) + "</g></svg>")
    return ('<link rel=icon href="data:image/svg+xml;base64,%s">'
            % base64.b64encode(svg.encode()).decode())

def icons_js():
    """Every printer's icon, by the name /api/printers gives it (pr_icon), and every
    computer's picture, by its kind (W-1299), as its own 32 px grid: the rows and the
    detail pages draw whole multiples of it."""
    spec = importlib.util.spec_from_file_location("mkicons", MKICONS)
    mkicons = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mkicons)
    uris = {name: "data:image/png;base64," + base64.b64encode(mkicons.png(grid, 32, palette)).decode()
            for name, grid, palette in [*mkicons.icons(), *mkicons.computers()]}
    uris["basilisk-ii"] = png_uri(BASILISK)
    return "const ICONS=%s;\n" % json.dumps(uris, separators=(",", ":"))

def png_uri(path):
    return "data:image/png;base64," + base64.b64encode(path.read_bytes()).decode()

def build_page():
    """The whole page as the board serves it (preview.py serves it too)."""
    css = (HERE / "style.css").read_text().replace(
        "{{airwriter}}", "data:image/webp;base64," + base64.b64encode(AIRWRITER.read_bytes()).decode())
    body = (HERE / "body.html").read_text()
    body = body.replace("{{ww-logo}}", LOGO.read_text().strip())
    body = body.replace("{{infinitemac}}", png_uri(INFINITEMAC))
    assert "{{" not in body, "a placeholder in body.html has no source"
    js = (bluenoise_js() + apple_js() + ribbon_js() + black_js() + icons_js() + (HERE / "crypto.js").read_text()
          + (HERE / "app.js").read_text())

    # Comments are for whoever edits the sources, not for the device.
    css = re.sub(r"/\*.*?\*/", "", css, flags=re.S)
    css = re.sub(r"\n\s*\n", "\n", css)
    body = re.sub(r"<!--.*?-->", "", body, flags=re.S)
    js = re.sub(r"^\s*/\*.*?\*/\s*$", "", js, flags=re.S | re.M)

    page = ("<!doctype html><html lang=en><head><meta charset=utf-8>"
            '<meta name=viewport content="width=device-width,initial-scale=1">'
            "<title>AirWriter</title>" + favicon(body) + "<style>" + css + "</style></head><body>"
            + body + "<script>" + js + "</script></body></html>")
    return page

def main():
    page = build_page().encode()
    # mtime 0: the same page makes the same bytes, so an unchanged page leaves the file as it was
    gz = gzip.compress(page, compresslevel=9, mtime=0)
    OUT.resolve().write_bytes(gz)
    print("%s: %d bytes of page, %d gzipped" % (OUT.resolve().name, len(page), len(gz)))

if __name__ == "__main__":
    sys.exit(main())
