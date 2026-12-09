<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# AirWriter instruction card

The two-up card is 7½ × 5 inches flat and 3¾ × 5 folded.
Run these commands from the repository root.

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

Print at 100% on US Letter, double-sided. Both sheets have crop and fold marks and
⅛ inch of black bleed along the cover’s cut edges.

| File in `out/` | Folded size | Orientation | Flip |
|---|---|---|---|
| `AirWriter-Letter-two-up.pdf` | Two 3¾ × 5 cards | Portrait | Long edge |
| `AirWriter-Letter-bleed.pdf` | One 4 × 6 card | Landscape | Short edge |

Trim to the crop marks on the cover side. On the two-up sheet, remove the ¼-inch strip
between cards. Fold with Setup and Printing facing each other.

`AirWriter-card.pdf` contains the original 8 × 6 spreads at trim size, outside first.

## Scoring board for the two-up card

Print [the STL](AirWriter-crease-guide.stl) flat, groove up, at 100% in PLA with
0.2 mm layers and no supports. The board measures 114.25 × 145 × 4 mm.

Place the trimmed card cover side up with the black panel on the right. Slide the left
and bottom edges against the stops. The right panel overhangs the board. Hold the paper
flat and draw a blunt, round scoring stylus along the groove from the exposed top end.
Start with light pressure. The groove is 2 mm wide and 0.6 mm deep, centered 95.25 mm
from the left stop. Lift the card off the board to fold it.

To rebuild the STL, use the enclosure's build123d environment.

```sh
enclosure/.venv/bin/python tools/card/crease.py
```
