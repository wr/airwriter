<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# AirWriter instruction card

The card is 8 × 6 inches flat and 4 × 6 folded. Run these commands from the repository root.

```sh
python3.14 -m venv tools/card/.venv
tools/card/.venv/bin/python -m pip install -r tools/card/requirements.txt
tools/card/.venv/bin/python tools/card/card.py
```

The generator reads two local fonts. Use `--inter` and `--univers` to supply other paths.

- `~/Library/Fonts/InterVariable.ttf` for Inter Medium and Semibold at optical size 14
- `~/Library/Fonts/Univers LT Std/UniversLTStd-BoldCnObl.otf` for Univers 67 Bold Condensed Oblique

Use a licensed copy of Univers. Keep both font files and the PDFs outside version control.
Edit the copy and line breaks in `card.py`. Asterisks mark semibold text. The cover uses
the front panel SVG, the board's dot map and the Wells Workshop logo. The printed rainbow
fits the full spectrum across the 37 illuminated dots.

## Print and fold

`out/AirWriter-card.pdf` has the two flat spreads at trim size, outside first.
`out/AirWriter-Letter-bleed.pdf` centers them on US Letter with crop marks, fold marks
and ⅛ inch of black bleed on the three cut edges of the cover.

1. Print the Letter PDF landscape at 100%, double-sided, flipping on the short edge.
2. Trim to the crop marks on the cover side. The black extends past the cut.
3. Fold with Setup and Printing facing each other.

## Scoring board

Print [the STL](AirWriter-crease-guide.stl) flat, groove up, at 100% in PLA with
0.2 mm layers and no supports. The board measures 120.6 × 170.4 × 4 mm.

Place the trimmed card cover side up with the black panel on the right. Slide the left
and bottom edges against the stops. The right panel overhangs the board. Hold the paper
flat and draw a blunt, round scoring stylus along the groove from the exposed top end.
Start with light pressure. The groove is 2 mm wide and 0.6 mm deep, centered 101.6 mm
from the left stop. Lift the card off the board to fold it.

To rebuild the STL, use the enclosure's build123d environment.

```sh
enclosure/.venv/bin/python tools/card/crease.py
```
