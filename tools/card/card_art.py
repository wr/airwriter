# SPDX-License-Identifier: GPL-3.0-or-later
"""Use the same wordmark, test button and dot positions as the front panel."""

import colorsys
import itertools
import json
import re
from io import BytesIO
from pathlib import Path
from xml.etree import ElementTree as ET

from reportlab.graphics import renderPDF
from svglib.svglib import svg2rlg

HARDWARE = Path(__file__).resolve().parents[2] / "hardware"
PANEL = HARDWARE / "panel"
# Bare FR4, one layer of solder mask, two layers. Saturation and brightness
# follow the shop render. The printed wave spans the full spectrum at once.
LOOK = {"P": (0.95, 1), "B": (0.6, 0.36), "L": (0.6, 0.27)}
STOPS = [
    (-34, -32),
    (2, 4),
    (50, 30),
    (70, 57),
    (134, 132),
    (182, 188),
    (242, 245),
    (282, 316),
    (314, 355),
]


def wave(row, col, material):
    position = 36 * row + 16 * col - 34
    for (left, start), (right, end) in itertools.pairwise(STOPS):
        if left <= position <= right:
            hue = start + (position - left) * (end - start) / (right - left)
            rgb = colorsys.hsv_to_rgb((hue % 360) / 360, *LOOK[material])
            return "#" + "".join(f"{round(channel * 255):02x}" for channel in rgb)
    raise ValueError(f"Dot outside the wave at {row}, {col}")


def panel_art():
    layout = json.loads((PANEL / "panel_layout.json").read_text())
    # Board coordinates are turned half a turn relative to the front artwork.
    materials = {(7 - d["r"], 6 - d["c"]): d["mat"] for d in layout["dots"]}
    wordmark, grid = [], []
    seen = set()
    group = ET.parse(PANEL / "svg/panel.svg").find("{*}g")
    for element in group:
        tag = element.tag.split("}")[-1]
        attrs = element.attrib
        if tag == "circle":
            grid.append(element)
            if float(attrs["r"]) != 50:  # The two black details of the test button.
                continue
            row = (float(attrs["cy"]) - 700) / 150
            col = (float(attrs["cx"]) - 100) / 150
            material = materials[row, col]
            if material in LOOK:
                attrs["fill"] = wave(row, col, material)
            seen.add((row, col))
        elif tag == "path":
            # The wordmark and test button tab are outlined paths in the Figma export.
            move = re.match(r"M[\d.]+[ ,]+([\d.]+)", attrs["d"])
            if move:
                y = float(move[1])
                if 266 <= y <= 400:
                    wordmark.append(element)
                elif y >= 650:
                    grid.append(element)
    if len(wordmark) != 9 or seen != set(materials) or len(grid) != 59:
        raise ValueError("Check the wordmark and grid against the updated panel SVG")
    return wordmark, grid


def artwork(canvas, elements, box, top, width):
    left, y, w, h = box
    root = ET.Element("svg", width=str(w), height=str(h), viewBox=f"{left} {y} {w} {h}")
    for element in elements:
        ET.SubElement(root, element.tag.split("}")[-1], element.attrib)
    drawing = svg2rlg(BytesIO(ET.tostring(root)))
    scale = width / drawing.width
    drawing.scale(scale, scale)
    renderPDF.draw(drawing, canvas, 26, 432 - top - drawing.height * scale)


def cover(canvas):
    wordmark, grid = panel_art()
    canvas.setFillColorRGB(17 / 255, 17 / 255, 17 / 255)
    canvas.rect(0, 0, 288, 432, stroke=0, fill=1)
    artwork(canvas, wordmark, (43, 266, 585, 134), 30, 140)
    artwork(canvas, grid, (50, 650, 1000, 1150), 108, 236)
    brand = (HARDWARE / "airwriter/art/wells-workshop.svg").read_text()
    white = re.sub(r'fill="#[0-9a-fA-F]{6}"', 'fill="#ffffff"', brand)
    logo = svg2rlg(BytesIO(white.encode()))
    scale = 91 / logo.width
    logo.scale(scale, scale)
    renderPDF.draw(logo, canvas, 26, 24)
