# SPDX-License-Identifier: GPL-3.0-or-later
"""Print flat. Register the trimmed card against the left and bottom fences."""

from pathlib import Path

from build123d import Align, Box, Plane, Polygon, Pos, export_stl, extrude

# All dimensions in mm. Leave both ends of the groove clear of the sheet.
INCH = 25.4
HALF_WIDTH = 3.75 * INCH
HEIGHT = 5 * INCH
LEAD = 9
LENGTH = HEIGHT + 2 * LEAD
FENCE = 3
BASE = 2.4
RISE = 1.6
CENTER = FENCE + HALF_WIDTH
WIDTH = CENTER + 16
MINIMUM = (Align.MIN, Align.MIN, Align.MIN)


def scoring_board():
    board = Box(WIDTH, LENGTH, BASE, align=MINIMUM)
    board += Pos(0, 0, BASE) * Box(FENCE, LENGTH, RISE, align=MINIMUM)
    # End the bottom stop well before the groove so the stylus can run off the page.
    board += Pos(FENCE, LEAD - FENCE, BASE) * Box(HALF_WIDTH - 12, FENCE, RISE, align=MINIMUM)
    # A flat floor and 45-degree flanks for a small round-ended scoring tool.
    groove = Plane.XZ * Polygon((-1, 0), (-0.4, -0.6), (0.4, -0.6), (1, 0), align=None)
    cutter = Pos(CENTER, LENGTH, BASE) * extrude(groove, amount=LENGTH)
    return board - cutter


if __name__ == "__main__":
    path = Path(__file__).with_name("AirWriter-crease-guide.stl")
    board = scoring_board()
    if not board.is_valid or len(board.solids()) != 1:
        raise ValueError("Expected a single printable solid")
    export_stl(board, str(path))
    print(path)
