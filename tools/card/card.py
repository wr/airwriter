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


def card(faces, *, two_up=False):
    """Set each panel from its top left, in points. Asterisks mark semibold."""

    # The two layouts share copy and body type. Paired dimensions are in
    # points, full-size first and two-up second.
    def fit(full, compact):
        return compact if two_up else full

    width, height = fit((288, 432), (270, 360))
    margin = fit(26, 20)
    indent = fit(44, 37)
    right_limit = fit(264, 251)
    leading = fit(14, 12.6)
    gap = fit(18, 16)
    stream = BytesIO()
    canvas = Canvas(stream, pagesize=(2 * width, height), invariant=True)
    canvas.setTitle("AirWriter • Setup and printing")
    canvas.setAuthor("Wells Workshop")

    def line(x, y, text, font="body", size=9.75, color=INK, limit=right_limit):
        canvas.setFillColor(HexColor(color))
        for index, part in enumerate(text.split("*")):
            if part:
                face = "strong" if index % 2 else font
                x = faces.draw(canvas, x, height - y, part, face, size)
        if x > limit:
            raise ValueError(f"Line exceeds its column by {x - limit:.1f} pt: {text}")

    def para(y, rows, x=margin):
        for i, row in enumerate(rows):
            line(x, y + leading * i, row)

    def step(y, n, title, rows):
        line(margin, y, str(n) + ".", "heading", 14.5, GRAY)
        line(indent, y, title, "heading", 14.5)
        para(y + gap, rows, indent)

    def section(y, title, rows):
        line(margin, y, title, "heading", 14.5)
        para(y + gap, rows)

    def title(t):
        line(margin - 1, fit(51, 40), t, "heading", fit(27.5, 24))

    def rule(y):
        canvas.setStrokeColor(HexColor("#BFC3C6"))
        canvas.setLineWidth(0.5)
        canvas.line(margin, height - y, width - margin, height - y)

    def qr(url):
        q = qrcode.QRCode(border=4)
        q.add_data(url)
        matrix = q.get_matrix()
        module = fit(73, 65) / len(matrix)
        canvas.setFillColor(HexColor(INK))
        for j, row in enumerate(matrix):
            for i, on in enumerate(row):
                if on:
                    canvas.rect(
                        fit(196, 191) + module * i,
                        fit(94, 80) - module * (j + 1),
                        module + 0.025,
                        module + 0.025,
                        stroke=0,
                        fill=1,
                    )
        canvas.linkURL(url, fit((23, 12, 266, 101), (18, 10, 254, 90)), relative=1)

    # Outside left
    title("Settings and help")
    section(
        fit(88, 68),
        "Open AirWriter settings",
        [
            "On your home Wi-Fi, open *airwriter-xxxx.local*",
            "in a browser. Use the last 4 characters of the",
            "setup network’s name in place of *xxxx*.",
        ],
    )
    para(
        fit(153, 127),
        [
            "For example, if you joined *AirWriter-7a2b*,",
            "open *airwriter-7a2b.local*. Sign in with the",
            "password on the bottom of AirWriter.",
        ],
    )
    section(
        fit(210, 177),
        "Print a test page",
        [
            "Load paper. When AirWriter’s lights turn white,",
            "press the test button once. To cancel a job,",
            "press it while a page is printing.",
        ],
    )
    section(
        fit(282, 240),
        "Printer missing?",
        [
            "Check that it’s on. In AirWriter settings, open",
            "*Printers* and choose *Add a Printer…*",
        ],
    )
    rule(fit(329, 278))
    section(
        fit(358, 297),
        "AirWriter guide",
        ["Scan for printer setup, vintage", "Mac drivers and troubleshooting."],
    )
    line(margin, fit(408, 342), "github.com/wr/airwriter/wiki", "body", 9.7, GRAY)
    qr("https://github.com/wr/airwriter/wiki")

    # Outside right
    canvas.translate(width, 0)
    canvas.saveState()
    if two_up:
        canvas.setFillColor(HexColor("#111111"))
        canvas.rect(0, 0, width, height, stroke=0, fill=1)
        # Keep the dots circular and center the panel in the wider aspect ratio.
        scale = height / 432
        canvas.translate((width - 288 * scale) / 2, 0)
        canvas.scale(scale, scale)
    cover(canvas)
    canvas.restoreState()
    line(fit(27, 37), fit(80, 68), "Setup and printing", "heading", 14.5, "#ffffff")
    # Inside
    canvas.showPage()
    title("Setup")
    step(
        fit(93, 69),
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
        fit(207, 166),
        2,
        "Join AirWriter’s Wi-Fi",
        [
            "Open your device’s Wi-Fi settings and",
            "choose *AirWriter-xxxx*. Use the password",
            "on the bottom of AirWriter.",
        ],
    )
    para(
        fit(277, 228),
        [
            "Stay connected even without internet access.",
            "If setup doesn’t open, visit *http://192.168.4.1*",
        ],
        indent,
    )
    step(
        fit(327, 273),
        3,
        "Choose your home Wi-Fi",
        [
            "Check the printer list and select *Continue*.",
            "Select *Choose a Network…* and pick your",
            "2.4 GHz network. Enter your home Wi-Fi",
            "password and select *Join*.",
        ],
    )

    canvas.translate(width, 0)
    title("Printing")
    section(
        fit(93, 69),
        "AirPrint",
        [
            "Back on your home Wi-Fi, open a photo or",
            "document. Choose *File → Print* or *Share → Print*.",
            "Select your printer. For an ImageWriter, choose",
            "*US Letter*. Then select *Print*.",
        ],
    )
    section(
        fit(182, 145),
        "Vintage Mac",
        [
            "In the *AppleTalk* or *Network* control panel,",
            "choose *EtherTalk* for a Mac on your network.",
            "Use EtherTalk for AirWriter LC.",
        ],
    )
    para(
        fit(250, 206),
        [
            "For *LocalTalk*, connect the Mac’s printer port to",
            "either AirWriter port and choose *Printer Port*.",
        ],
    )
    para(
        fit(289, 239),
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
        line(margin, fit(328, 269) + i * fit(14, 12.25), model, "body", 8.65, limit=fit(147, 141))
        line(fit(151, 144), fit(328, 269) + i * fit(14, 12.25), driver, "strong", 8.65)

    para(
        fit(392, 328),
        [
            "Click your printer’s name. Close the Chooser,",
            "then choose *File → Print* in your application.",
        ],
    )
    canvas.save()

    return stream.getvalue()


def single_marks(c, outside):
    if outside:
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


def two_up_marks(c, outside):
    # The covers share an 18 pt gutter, giving each 9 pt of bleed.
    if outside:
        c.setFillColorRGB(17 / 255, 17 / 255, 17 / 255)
        c.rect(306, 18, 279, 756, fill=1, stroke=0)
    c.setLineWidth(0.45)
    for x, sign in [(36, -1), (576, 1)]:
        for y in (27, 387, 405, 765):
            c.line(x + sign * 12, y, x + sign * 22, y)
        # Reverse the marks that cross black ink.
        color = 1 if x == 576 and outside else 0
        for y, dy in [(27, -1), (765, 1)]:
            c.setStrokeGray(color)
            c.line(x, y + dy * 2, x, y + dy * 8)
            c.setStrokeGray(0)
            c.line(x, y + dy * 10, x, y + dy * 17)
        c.setStrokeGray(color)
        c.line(x, 390, x, 402)
        c.setStrokeGray(0)
    c.setDash(2, 2)
    c.setStrokeGray(0.4)
    for bottom, top in [(390, 402), (15, 25), (767, 777)]:
        c.line(306, bottom, 306, top)
    c.setFont("Helvetica", 7)
    c.setFillGray(0.35)
    c.drawRightString(301, 393.5, "FOLD")


def letter_proof(data, *, two_up=False):
    # Both sheets have 9 pt of bleed on the three cut edges. Only the front
    # cover reaches the cut. The black stops exactly at the center fold.
    sheet = (612, 792) if two_up else (792, 612)
    duplex = "/DuplexFlipLongEdge" if two_up else "/DuplexFlipShortEdge"
    marks = two_up_marks if two_up else single_marks
    source = PdfReader(BytesIO(data))
    out = PdfWriter()
    out.pdf_header = "%PDF-1.7"
    out.add_metadata({"/Title": "AirWriter • US Letter folding proof", "/Author": "Wells Workshop"})
    prefs = DictionaryObject(
        {
            NameObject("/Duplex"): NameObject(duplex),
            NameObject("/PrintScaling"): NameObject("/None"),
            NameObject("/PickTrayByPDFSize"): BooleanObject(True),
        }
    )
    out.root_object[NameObject("/ViewerPreferences")] = prefs
    for i, art in enumerate(source.pages):
        buf = BytesIO()
        c = Canvas(buf, pagesize=sheet, invariant=True)
        marks(c, outside=i == 0)
        c.showPage()
        c.save()
        page = out.add_page(PdfReader(buf).pages[0])
        if two_up:
            # The sheet has two trim regions. A PDF page can have only one TrimBox.
            for y in (27, 405):
                page.merge_translated_page(art, 36, y)
        else:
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
    faces = Type(args.inter, args.univers)
    data = card(faces)
    two_up = letter_proof(card(faces, two_up=True), two_up=True)
    proof = letter_proof(data)
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "AirWriter-Letter-two-up.pdf").write_bytes(two_up)
    (args.out / "AirWriter-card.pdf").write_bytes(data)
    (args.out / "AirWriter-Letter-bleed.pdf").write_bytes(proof)


if __name__ == "__main__":
    main()
