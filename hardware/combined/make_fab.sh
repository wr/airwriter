#!/bin/sh
# Regenerate both PCBWay order packages for rev 2026.11.
#   sh hardware/combined/make_fab.sh [OUT_DIR [LC_OUT_DIR]]
# AirWriter: the combined file (main board + art panel); combine_boards.py must
# already have been run. Gerbers, drills, position file and assembly BOM (from
# the main-board schematic) into OUT_DIR (default hardware/combined/fab/),
# zipped to hardware/combined-fab.zip.
# AirWriter LC: the main board alone, no LED array, no cover. The same files,
# named airwriter-lc-*, into LC_OUT_DIR (default hardware/combined/fab-lc/),
# zipped to hardware/airwriter-lc-fab.zip.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
K=/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli
OUT=${1:-$HERE/fab}
LC_OUT=${2:-$HERE/fab-lc}
PCB=$HERE/combined.kicad_pcb
MAIN=$ROOT/hardware/airwriter/airwriter
SCH=$MAIN.kicad_sch
TMP=$(mktemp -d -t make_fab)
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT" "$LC_OUT"
rm -f "$OUT"/combined-* "$LC_OUT"/airwriter-lc-*
"$K" pcb export gerbers -o "$OUT/" "$PCB"
"$K" pcb export drill --excellon-separate-th --generate-map --map-format gerberx2 -o "$OUT/" "$PCB"
# AirWriter's order places J2 and J4 (W-1281). The board keeps both out of its position
# files, as the LC's order wants, so AirWriter's comes from a copy that lets them in.
python3 - "$PCB" "$TMP/combined.kicad_pcb" <<'PY'
import re, sys
src, dst = sys.argv[1:]
s = open(src).read()
FP = '(footprint "airwriter:MiniDIN-8_Kycon_KMDGX-8S-BS_RightAngle"'
starts = [m.start() for m in re.finditer(re.escape(FP), s)]
assert len(starts) == 2, f'expected two mini-DINs on the panel, found {len(starts)}'
out, last = [], 0
for st in starts:
    end = s.find('(footprint "', st + len(FP))
    end = len(s) if end < 0 else end
    block = s[st:end]
    assert re.search(r'"Reference" "J[24]"', block), 'a mini-DIN that is not J2 or J4'
    new = block.replace('(attr through_hole exclude_from_pos_files)', '(attr through_hole)', 1)
    assert new != block, 'a mini-DIN is no longer kept out of the position files'
    out += [s[last:st], new]
    last = end
open(dst, 'w').write(''.join(out + [s[last:]]))
PY
cp "$HERE/combined.kicad_pro" "$TMP/combined.kicad_pro"
"$K" pcb export pos --format csv --units mm --exclude-dnp -o "$OUT/combined-pos.csv" "$TMP/combined.kicad_pcb"
# The LC's files carry its name: export from a copy of the main board named so.
cp "$MAIN.kicad_pcb" "$TMP/airwriter-lc.kicad_pcb"
cp "$MAIN.kicad_pro" "$TMP/airwriter-lc.kicad_pro"
"$K" pcb export gerbers -o "$LC_OUT/" "$TMP/airwriter-lc.kicad_pcb"
"$K" pcb export drill --excellon-separate-th --generate-map --map-format gerberx2 -o "$LC_OUT/" "$TMP/airwriter-lc.kicad_pcb"
"$K" pcb export pos --format csv --units mm --exclude-dnp -o "$LC_OUT/airwriter-lc-pos.csv" "$TMP/airwriter-lc.kicad_pcb"
"$K" sch export bom --fields "Reference,Value,Footprint,LCSC,\${QUANTITY},Note" \
  --labels "Designator,Comment,Footprint,LCSC,Qty,Note" \
  --group-by "Value,Footprint,LCSC,DNP" --exclude-dnp \
  -o "$TMP/bom.csv" "$SCH"
# Assembly notes and the two variants: AirWriter (LED array and the cover's
# standoffs, no LC strap) and AirWriter LC (of the LED array only D26, the light
# under the test button, with its cap, U9 and its cap, and R20; the LC strap R33
# fitted). The schematic carries every part; the lists here say which each variant
# leaves off. The cover has no schematic, so its standoff line is added here, on
# AirWriter only. AirWriter's order fits J2 and J4, the Kycon mini-DINs, as one line
# that says where to buy them (W-1281). The LC's order fits neither: Wells fits its J2
# after delivery (the board keeps both out of its position files), and bridges JP1, a
# solder jumper, which no BOM lists. U7 and U10, the two sockets' TashTalks (W-1176), are
# SOICs that AirWriter's order places blank; the ESP32 flashes them in place. The LC
# leaves both off.
python3 - "$TMP/bom.csv" "$OUT" "$LC_OUT" <<'PY'
import csv, os, re, sys
bom_path, out, lc_out = sys.argv[1:]
POS, LC_POS = os.path.join(out, 'combined-pos.csv'), os.path.join(lc_out, 'airwriter-lc-pos.csv')
NOTES = {  # by any one of a line's parts
  'U10': 'BLANK parts, as LCSC ships them: do not program them; the board does',
  'J1': 'Solder all 4 shell legs (plated slots, no paste) fully after reflow, as through-hole joints',
  'D3': 'THT: 3 mm flat-top green on two stacked HIWA nylon spacers, 5 mm + 3 mm (LCSC C92323 + C92325), under the body, lens up',
}
# The mini-DINs: AirWriter's order buys and fits both, from Mouser, since LCSC is out; the
# LC's lists neither, as an assembler buys from the part number and quantity columns,
# whatever the note says.
MINI_DINS = ['J2', 'J4']
KYCON_LCSC = 'C5780060'
MINI_DIN_NOTE = ('Kycon KMDGX-8S-BS, out of stock at LCSC: buy from Mouser, 806-KMDGX-8S-BS. '
                 'No substitute: other mini-DIN-8s do not fit the footprint. Through-hole: '
                 'solder all 11 joints of each (8 pins, 2 side posts, the centre ground tab)')
def expand(spec):
    out = []
    for part in spec.split(','):
        m = re.fullmatch(r'([A-Z]+)(\d+)-([A-Z]+)?(\d+)', part)
        if m:
            out += [f'{m.group(1)}{n}' for n in range(int(m.group(2)), int(m.group(4)) + 1)]
        elif part:
            out.append(part)
    return out
AIRWRITER_OFF = ['R33']                                   # the LC strap
LC_OFF = expand('D10-D25,D27-D46,C30-C45,C47-C66') + ['C21', 'U7', 'U10']   # every LED but D26, their caps, the LED bulk cap; the TashTalks
LC_OFF += ['Q1', 'Q2'] + expand('R47-R56')   # the port sense (W-1185): the LC never sends AppleTalk
STANDOFFS = ['MT1,MT2,MT3,MT4', '9774030151R (Wurth WA-SMSI M2.5x3 SMT spacer)',
             'panel:SMT_Standoff_M2.5_D6.0mm', '', '4',
             'Not at LCSC: Digi-Key 732-7083-1-ND, or consign; panel is art-face-down in this production panel so these reflow on the SAME side as all other parts; ring paste aperture in stencil data']
# D3 stands 8 mm up on the same maker's 5 mm and 3 mm spacers, stacked: its one-piece 8 mm,
# HIWA LED4*8 (C92326), was out of stock in December 2026, and PCBWay quoted the stack.
SPACER = [['D3 (spacer, 5 mm)', 'LED4*5 nylon LED spacer, 4 mm x 5 mm', '-', 'C92323', '1',
           'Under D3, stacked with the 3 mm spacer, 8 mm in all: LED leads through both bores, LED flange seated on top, lens up'],
          ['D3 (spacer, 3 mm)', 'LEDS4*3 nylon LED spacer, 4 mm x 3 mm', '-', 'C92325', '1',
           'Under D3, stacked with the 5 mm spacer']]
PLACEMENTS = {'AirWriter': 155, 'AirWriter LC': 63}

bom = list(csv.reader(open(bom_path)))
bom = [bom[0]] + [r for r in bom[1:] if not r[2].startswith('Jumper:SolderJumper')]   # copper, not parts
din = [r for r in bom[1:] if r[0] in MINI_DINS]
assert sorted(r[0] for r in din) == MINI_DINS, 'the mini-DINs are no longer lines of their own'
assert {r[3] for r in din} == {KYCON_LCSC} and len({r[2] for r in din}) == 1, 'the mini-DINs changed part'
bom = [bom[0]] + [r for r in bom[1:] if r[0] not in MINI_DINS]
MINI_DIN = [','.join(MINI_DINS), 'KMDGX-8S-BS', din[0][2], KYCON_LCSC, str(len(MINI_DINS)), MINI_DIN_NOTE]
for r in bom[1:]:
    for ref in expand(r[0]):
        if ref in NOTES: r[5] = NOTES[ref]
    if r[5].startswith('LC only'): r[5] = ''   # R33's schematic note: the lists here say it
pos = list(csv.reader(open(POS)))
lc_pos = list(csv.reader(open(LC_POS)))
on_board = {r[0] for r in lc_pos[1:]}
missing = [r for r in AIRWRITER_OFF + LC_OFF if r not in on_board]
assert not missing, f'variant lists name parts the board does not place: {missing}'
assert not on_board & set(expand('MT1-MT4')), 'the main board alone places the cover standoffs'
assert set(MINI_DINS) <= {r[0] for r in pos[1:]}, "AirWriter's position file leaves out a mini-DIN"
assert not on_board & set(MINI_DINS), "the LC's position file places a mini-DIN; Wells fits its J2"

def variant(name, off, extra, pos, bom_out, pos_out):
    rows = [bom[0]]
    for r in bom[1:]:
        refs = expand(r[0]) if re.fullmatch(r'[A-Z0-9,-]+', r[0]) else [r[0]]
        keep = [x for x in refs if x not in off]
        if not keep:
            continue
        if len(keep) != len(refs):
            r = [','.join(keep), r[1], r[2], r[3], str(len(keep)), r[5]]
        rows.append(r)
    rows += extra
    with open(bom_out, 'w', newline='') as f:
        csv.writer(f, lineterminator='\r\n').writerows(rows)
    prows = [pos[0]] + [r for r in pos[1:] if r[0] not in off]
    with open(pos_out, 'w', newline='') as f:
        csv.writer(f, lineterminator='\n').writerows(prows)
    n = len(prows) - 1
    print(f'{name}: {os.path.basename(pos_out)} {n} placements, '
          f'{os.path.basename(bom_out)} {len(rows) - 1} lines')
    assert n == PLACEMENTS[name], f'{name} places {n} parts, not {PLACEMENTS[name]}'

variant('AirWriter', AIRWRITER_OFF, [MINI_DIN, STANDOFFS] + SPACER, pos,
        os.path.join(out, 'combined-assembly-bom.csv'), POS)
variant('AirWriter LC', LC_OFF, SPACER, lc_pos,
        os.path.join(lc_out, 'airwriter-lc-assembly-bom.csv'), LC_POS)
PY
# The drill floor: nothing under 0.30 mm, PCBWay's standard tier.
python3 - "$OUT" "$LC_OUT" <<'PY'
import glob, re, sys
for d in sys.argv[1:]:
    sizes = [float(m) for f in glob.glob(d + '/*.drl')
             for m in re.findall(r'^T\d+C([\d.]+)', open(f).read(), re.M)]
    assert sizes and min(sizes) >= 0.30 - 1e-9, f'drill under the 0.30 floor in {d}: {min(sizes)}'
    print(f'{d.rstrip("/").split("/")[-1]}: drill floor {min(sizes):.3f} mm')
PY
if [ "$OUT" = "$HERE/fab" ]; then
  rm -f "$ROOT/hardware/combined-fab.zip"
  (cd "$OUT" && zip -q -X "$ROOT/hardware/combined-fab.zip" combined-*)
fi
if [ "$LC_OUT" = "$HERE/fab-lc" ]; then
  rm -f "$ROOT/hardware/airwriter-lc-fab.zip"
  (cd "$LC_OUT" && zip -q -X "$ROOT/hardware/airwriter-lc-fab.zip" airwriter-lc-*)
fi
echo "fab packages written to $OUT and $LC_OUT"
