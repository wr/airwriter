# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare the three print faces in memory and place the type in points."""

from io import BytesIO

import uharfbuzz as hb
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont, newTable
from fontTools.varLib.instancer import instantiateVariableFont
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont as ReportLabFont

# Optical corrections in thousandths of an em, after the font's own kerning.
# Keep the two crossbars in "Settings" apart at both heading sizes.
PAIRS = {
    "tt": 62,
    "ti": 27,
    "it": 25,
    "et": 17,
    "te": 14,
    "nt": 20,
    "tu": 16,
    "rt": 37,
    "ta": 12,
    "st": 23,
    "ts": 20,
    "to": 14,
    "t ": 12,
    " r": -8,
    "rW": 30,
    "Wi": 12,
    "Vi": 4,
    "ir": -6,
    "rP": 5,
    "Pr": -8,
    "r’": 23,
    "’s": -12,
    "Ai": 5,
    "Fi": 10,
    "Se": -6,
    "pe": -8,
    "he": -8,
    "el": -5,
    "lp": -4,
    "in": -6,
    "ng": -4,
    "an": -6,
    " a": -7,
    "d ": -12,
    " h": -10,
    "yo": -10,
    "ou": -9,
    "ur": -7,
    "ho": -8,
}


def univers(path):
    """ReportLab embeds TrueType curves. Convert the installed CFF face for this run."""
    font = TTFont(path)
    glyphs = font.getGlyphSet()
    order = font.getGlyphOrder()
    outlines = {}
    for name in order:
        pen = TTGlyphPen(None)
        glyphs[name].draw(Cu2QuPen(pen, 0.6, reverse_direction=True))
        outlines[name] = pen.glyph()
    del font["CFF "]
    font.sfntVersion = b"\x00\x01\x00\x00"
    font["loca"] = newTable("loca")
    font["glyf"] = newTable("glyf")
    font["glyf"].glyphOrder = order
    font["glyf"].glyphs = outlines
    # The converted outlines have no TrueType hinting instructions.
    limits = font["maxp"]
    limits.tableVersion = 0x10000
    limits.maxZones = 1
    limits.maxTwilightPoints = limits.maxStorage = limits.maxFunctionDefs = 0
    limits.maxInstructionDefs = limits.maxStackElements = limits.maxSizeOfInstructions = 0
    return font


def inter(path, weight):
    font = TTFont(path)
    instantiateVariableFont(font, {"wght": weight, "opsz": 14}, inplace=True)
    # Distinct PostScript names keep the two instances separate in ReportLab.
    for record in font["name"].names:
        if record.nameID in (2, 4, 6):
            name = "Inter-Medium" if weight == 500 else "Inter-SemiBold"
            record.string = name.encode(record.getEncoding())
    return font


def register(name, font):
    stream = BytesIO()
    font.save(stream)
    stream.seek(0)
    pdfmetrics.registerFont(ReportLabFont(name, stream))
    return hb.Font(hb.Face(stream.getvalue()))


class Type:
    def __init__(self, inter_path, univers_path):
        self.faces = {
            "body": register("body", inter(inter_path, 500)),
            "strong": register("strong", inter(inter_path, 600)),
            "heading": register("heading", univers(univers_path)),
        }

    def draw(self, canvas, x, y, text, face, size):
        font = self.faces[face]
        buffer = hb.Buffer()
        buffer.add_str(text)
        buffer.guess_segment_properties()
        # We position each character separately to apply tracking and pair adjustments.
        hb.shape(font, buffer, {"kern": True, "liga": False, "calt": False, "clig": False})
        canvas.setFont(face, size)
        tracking = -0.007
        if face == "heading":
            tracking = -0.021 if size > 20 else -0.011
        for index, (char, pos, glyph) in enumerate(
            zip(text, buffer.glyph_positions, buffer.glyph_infos, strict=True)
        ):
            if not glyph.codepoint or glyph.cluster != index:
                raise ValueError(f"Cannot set {char!r} in {face}")
            canvas.drawString(x, y, char)
            pair = text[index : index + 2]
            adjust = PAIRS.get(pair, 0) / 1000 if face == "heading" else 0
            x += size * (pos.x_advance / font.face.upem + tracking + adjust)
        return x
