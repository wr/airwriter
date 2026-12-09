#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the AirWriter instruction card and its duplex Letter proof."""

import argparse
from io import BytesIO
from pathlib import Path

import qrcode
from card_art import cover
from card_fonts import Type
from pypdf import PdfReader, PdfWriter
from pypdf.generic import BooleanObject, DictionaryObject, NameObject, RectangleObject
from reportlab.lib.colors import HexColor
from reportlab.pdfgen.canvas import Canvas

INK = "#1b1e23"
GRAY = "#555D64"
HERE = Path(__file__).resolve().parent


def card(faces):
    """Set each 4 × 6 panel from its top left, in points. Asterisks mark semibold."""
    stream = BytesIO()
    canvas = Canvas(stream, pagesize=(576, 432), invariant=True)
    canvas.setTitle("AirWriter • Setup and printing")
    canvas.setAuthor("Wells Workshop")

    def line(x, y, text, font="body", size=9.75, color=INK, limit=264):
        canvas.setFillColor(HexColor(color))
        for index, part in enumerate(text.split("*")):
            if part:
                face = "strong" if index % 2 else font
                x = faces.draw(canvas, x, 432 - y, part, face, size)
        if x > limit:
            raise ValueError(f"Line exceeds its column by {x - limit:.1f} pt: {text}")

    def para(y, rows, x=26):
        for i, row in enumerate(rows):
            line(x, y + 14 * i, row)

    def step(y, n, title, rows):
        line(26, y, str(n) + ".", "heading", 14.5, GRAY)
        line(44, y, title, "heading", 14.5)
        para(y + 18, rows, 44)

    def section(y, title, rows):
        line(26, y, title, "heading", 14.5)
        para(y + 18, rows)

    def title(t):
        line(25, 51, t, "heading", 27.5)

    def rule(y):
        canvas.setStrokeColor(HexColor("#BFC3C6"))
        canvas.setLineWidth(0.5)
        canvas.line(26, 432 - y, 262, 432 - y)

    def qr(url):
        q = qrcode.QRCode(border=4)
        q.add_data(url)
        matrix = q.get_matrix()
        module = 73 / len(matrix)
        canvas.setFillColor(HexColor(INK))
        for j, row in enumerate(matrix):
            for i, on in enumerate(row):
                if on:
                    canvas.rect(
                        196 + module * i,
                        432 - 338 - module * (j + 1),
                        module + 0.025,
                        module + 0.025,
                        stroke=0,
                        fill=1,
                    )
        canvas.linkURL(url, (23, 12, 266, 101), relative=1)

    # Outside left
    title("Settings and help")
    section(
        88,
        "Open AirWriter settings",
        [
            "On your home Wi-Fi, open *airwriter-xxxx.local*",
            "in a browser. Use the last 4 characters of the",
            "setup network’s name in place of *xxxx*.",
        ],
    )
    para(
        153,
        [
            "For example, if you joined *AirWriter-7a2b*,",
            "open *airwriter-7a2b.local*. Sign in with the",
            "password on the bottom of AirWriter.",
        ],
    )
    section(
        210,
        "Print a test page",
        [
            "Load paper. When AirWriter’s lights turn white,",
            "press the test button once. To cancel a job,",
            "press it while a page is printing.",
        ],
    )
    section(
        282,
        "Printer missing?",
        [
            "Check that it’s on. In AirWriter settings, open",
            "*Printers* and choose *Add a Printer…*",
        ],
    )
    rule(329)
    section(
        358,
        "AirWriter guide",
        ["Scan for printer setup, vintage", "Mac drivers and troubleshooting."],
    )
    line(26, 408, "github.com/wr/airwriter/wiki", "body", 9.7, GRAY)
    qr("https://github.com/wr/airwriter/wiki")

    # Outside right
    canvas.translate(288, 0)
    cover(canvas)
    line(27, 80, "Setup and printing", "heading", 14.5, "#ffffff")
    # Inside
    canvas.showPage()
    title("Setup")
    step(
        93,
        1,
        "Connect your printer",
        [
            "With the printer off, connect it to AirWriter.",
            "On a two-port model, either port works.",
            "Plug AirWriter into a USB-C charger, then",
            "switch the printer on. On an ImageWriter,",
            "load paper and press *SELECT*.",
        ],
    )
    step(
        207,
        2,
        "Join AirWriter’s Wi-Fi",
        [
            "Open your device’s Wi-Fi settings and",
            "choose *AirWriter-xxxx*. Use the password",
            "on the bottom of AirWriter.",
        ],
    )
    para(
        277,
        [
            "Stay connected even without internet access.",
            "If setup doesn’t open, visit *http://192.168.4.1*",
        ],
        44,
    )
    step(
        327,
        3,
        "Choose your home Wi-Fi",
        [
            "Check the printer list and select *Continue*.",
            "Select *Choose a Network…* and pick your",
            "2.4 GHz network. Enter your home Wi-Fi",
            "password and select *Join*.",
        ],
    )

    canvas.translate(288, 0)
    title("Printing")
    section(
        93,
        "AirPrint",
        [
            "Back on your home Wi-Fi, open a photo or",
            "document. Choose *File → Print* or *Share → Print*.",
            "Select your printer. For an ImageWriter, choose",
            "*US Letter*. Then select *Print*.",
        ],
    )
    section(
        182,
        "Vintage Mac",
        [
            "In the *AppleTalk* or *Network* control panel,",
            "choose *EtherTalk* for a Mac on your network.",
            "Use EtherTalk for AirWriter LC.",
        ],
    )
    para(
        250,
        [
            "For *LocalTalk*, connect the Mac’s printer port to",
            "either AirWriter port and choose *Printer Port*.",
        ],
    )
    para(
        289,
        [
            "Open the *Chooser* from the Apple menu. Set",
            "*AppleTalk* to *Active* and choose your driver.",
        ],
    )
    for i, (model, driver) in enumerate(
        [
            ("ImageWriter", "AppleTalk ImageWriter"),
            ("StyleWriter, II, 1200, 1500", "Color SW 1500"),
            ("Color SW 2200, 2400, 2500", "Color SW 2500"),
            ("PostScript LaserWriter", "LaserWriter"),
        ]
    ):
        line(26, 328 + i * 14, model, "body", 8.65, limit=147)
        line(151, 328 + i * 14, driver, "strong", 8.65)

    para(
        392,
        [
            "Click your printer’s name. Close the Chooser,",
            "then choose *File → Print* in your application.",
        ],
    )
    canvas.save()

    return stream.getvalue()


def letter_proof(data):
    # Landscape Letter, centered 8 × 6 trim, 9 pt bleed. Only the front
    # cover reaches the cut. The black stops exactly at the center fold.
    source = PdfReader(BytesIO(data))
    out = PdfWriter()
    out.pdf_header = "%PDF-1.7"
    out.add_metadata({"/Title": "AirWriter • US Letter folding proof", "/Author": "Wells Workshop"})
    prefs = DictionaryObject(
        {
            NameObject("/Duplex"): NameObject("/DuplexFlipShortEdge"),
            NameObject("/PrintScaling"): NameObject("/None"),
            NameObject("/PickTrayByPDFSize"): BooleanObject(True),
        }
    )
    out.root_object[NameObject("/ViewerPreferences")] = prefs
    for i, art in enumerate(source.pages):
        assert tuple(art.mediabox) == (0, 0, 576, 432)
        buf = BytesIO()
        c = Canvas(buf, pagesize=(792, 612), invariant=True)
        if i == 0:
            c.setFillColorRGB(17 / 255, 17 / 255, 17 / 255)
            c.rect(396, 81, 297, 450, stroke=0, fill=1)
        c.setLineWidth(0.45)
        for x, dx in [(108, -1), (684, 1)]:
            for y, dy in [(90, -1), (522, 1)]:
                c.line(x + 13 * dx, y, x + 30 * dx, y)
                c.line(x, y + 13 * dy, x, y + 36 * dy)
        c.setFont("Helvetica", 8)
        c.setFillGray(0.34)
        c.setStrokeGray(0.34)
        c.setDash(3, 2)
        for y, d in [(90, -1), (522, 1)]:
            c.line(396, y + 12 * d, 396, y + 27 * d)
            c.drawCentredString(396, y + 36 * d - 3, "FOLD")
        c.showPage()
        c.save()
        page = out.add_page(PdfReader(buf).pages[0])
        page.merge_translated_page(art, 108, 90)
        page.bleedbox = RectangleObject([99, 81, 693, 531])
        page.trimbox = RectangleObject([108, 90, 684, 522])

    result = BytesIO()
    out.write(result)
    return result.getvalue()


def main():
    fonts = Path.home() / "Library/Fonts"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inter", type=Path, default=fonts / "InterVariable.ttf")
    parser.add_argument(
        "--univers", type=Path, default=fonts / "Univers LT Std/UniversLTStd-BoldCnObl.otf"
    )
    parser.add_argument("--out", type=Path, default=HERE / "out")
    args = parser.parse_args()
    for path in (args.inter, args.univers):
        if not path.is_file():
            parser.error(f"Missing font {path}. Supply --inter and --univers as needed.")
    data = card(Type(args.inter, args.univers))
    proof = letter_proof(data)
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "AirWriter-card.pdf").write_bytes(data)
    (args.out / "AirWriter-Letter-bleed.pdf").write_bytes(proof)


if __name__ == "__main__":
    main()
