"""Every number this project CHOOSES, with where it came from.

Anything the board decides lives in board_geom.py instead. If you are about to
add a board dimension here, you are about to introduce drift -- read it from
the board file.

Source for the rulings below:
docs/superpowers/specs/2026-09-08-airwriter-enclosure-design.md
"""
import board_geom as bg

# --- ruled by the spec -----------------------------------------------------

WALL = 3.00
"""Uniform, all four walls. Set by the mini-DIN mating faces, which stand
2.75mm proud of the board edge and want to land 0.25mm recessed. Wells ruled
uniform over honouring S1's 2.25mm west-wall placement, so S1's piano keys sit
0.80mm recessed -- spec section 3."""

FLOOR = 2.40
"""12 layers at 0.2 mm."""

BOTTOM_CHAMFER = 0.80
"""45-degree chamfer around the tray's bottom outside edge, 4 layers tall at 0.2 mm. It
softens the arris the case rests and slides on, and it keeps the first
layers' elephant's-foot flare inside the wall line instead of proud of it. 45
degrees is exactly the unsupported-overhang limit (test_printable), so it
prints floor-down with no supports; a fillet there would start flatter than
that. Under a third of FLOOR and of WALL, so neither gets thin."""

TOP_CHAMFER = 0.40
"""45-degree chamfer around the tray's top outside edge, 2 layers. Added
2026-10-13 (Wells: "a small top chamfer"). Outside edge only: the pocket edge
the panel / LC lid sits against stays sharp, so no groove opens round the
panel. Sized by the J2/J4 lintels, whose openings top out 1.19mm under
Z_WALL_TOP: a 45-degree chamfer takes its own depth off a lintel at the
wall's outer face, so 0.40 leaves 0.79mm there, where matching
BOTTOM_CHAMFER's 0.80 would leave two layers of bridge over a mini-DIN. It
faces up when printed floor-down, so the overhang gate has no say in it."""

STANDOFF = 3.00
"""Board sits this far off the floor, clearing the through-hole tails of
J2/J4/S1/SW3/U7. Measured off the vendor STEP (Task 5): J2/J4's pin tips
reach 2.150mm below the board's underside on the Kycon MiniDIN-8 STEP, so
3.00 leaves 0.85mm under the tips for hand-soldered fillets the STEP
doesn't model. The original 2.00 was an estimate that left the pins
poking 0.15mm into the floor slab -- see task-5-report.md."""

BOSS_RELIEF = 0.10
"""Added 2026-09-08: each standoff boss stops this far SHORT of
Z_BOARD_BOTTOM instead of running flush to it. The board's exported bottom
mask/copper sheets (~/Projects/shop's board_geom GLB) sit at case Z -1.68,
0.08mm below the nominal -1.60 underside -- with the boss running flush to
-1.60 it penetrated those sheets by 0.08mm (z-fighting in the 3D viewer,
and physically the boss would be seating on solder mask or a copper pour,
not laminate). 0.10 clears the measured 0.08mm with a little margin. Does
NOT change STANDOFF -- only where the boss's own top face stops; see
case.standoffs()."""

PCB = 1.60
PANEL = 1.60
"""The art panel, and the LC lid that stands in for it."""

MINIDIN_TOP = 13.04
"""Top of J2/J4's shells above the board's top face, MEASURED on rev A
(Wells, 2026-10-14). The Kycon STEP tops out at 12.75, so connector_solid()
lifts both mini-DINs 0.29. Whether the real body sits higher on its standoffs
or is just taller, the lift keeps their windows clear: 0.40 above, and at
least 0.11 below even if only the top is taller."""

CAVITY = 13.04
"""Board top face to lid underside.

MEASURED 2026-10-14: the panel rests on J2/J4's shells, which Wells measured
at 13.04 (MINIDIN_TOP) on rev A, not the 12.74 read off the GLB below. At
12.74 the panel would sit 0.30 proud of the rim, and the lattice would leave
a 0.30 gap under the panel for light to cross between cells. Everything below
is the earlier history of this number.

CORRECTED 2026-09-08: this used to be 14.34 -- the spec's derivation of
"mini-DIN shells top out 12.74mm above the board face, plus 1.60mm for the
panel's PEM SMTSO-M25-3ET nuts standing proud of its underside" -- which
made Z_WALL_TOP (= CAVITY + PANEL, the panel's own thickness) double-count
that 1.60mm: once inside CAVITY, once again as PANEL. The wall stood 1.6mm
proud of the panel's top edge as a result -- visible in the assembled 3D
viewer.

Measured directly off the two real GLBs instead (shop's board_geom, board
frame -> this project's case frame, ~/Projects/shop/public/models/
airwriter-pro.glb):
    LATTICE   case Z  0.00 .. 12.74
    J2 shell  case Z -3.75 .. 12.74
    PANEL     case Z  9.65 .. 14.32      (panel top ~14.32, PANEL=1.60 thick)
The panel rests directly on the lattice at 12.74, not on top of proud nuts --
so CAVITY is that lattice height, board top face to lid underside, full
stop, and Z_WALL_TOP (CAVITY + PANEL = 14.34) comes out flush with the
panel's own measured top (14.32, within GLB/print rounding).

FLAG: this contradicts the spec's own nut-stack derivation above. If the
physical PEM nuts really do stand proud of the panel's UNDERSIDE by 1.60mm
(as opposed to sitting in a lattice counterbore, which the GLB doesn't
model), the panel would not seat flush at 12.74 and this case would come out
1.60mm short of clearing the nuts -- re-check against a real panel + real
nuts before printing, not just against the GLB."""

POCKET_CLEAR = 0.30
"""Per side, on the board pocket and the panel/lid seat.

Raised from 0.20 on 2026-10-14, after the first rev A board would not go into
a printed tray. PCBWay routes the outline to +-0.2mm and an FDM pocket comes
out a little undersize, so 0.20 left no margin for either. The panel/lid gap
grows by the same 0.10."""

THIN_WALL = 2.40
"""Thickness of all four walls from the floor up to the panel seat. A 45-degree
ramp returns each to the full wall at Z_LID_UNDER, so the panel seat, the rim
seen from above and the outside are unchanged.

2.40 since 2026-11-20. At 1.70 the long walls flexed enough in the hand to
crack along their layers in PETG-CF (Wells). A wall's stiffness goes with the
cube of its thickness, so 2.40 is about 2.8 times as stiff, with half the
strain on its layers for the same squeeze; it is four lines of a 0.6 mm
nozzle. It stops short of the full WALL for the lattice's edge ridge and the
LC frame, which reach to within 0.10 of the panel seat: 2.40 leaves them 0.40
all the way down, where a full wall would leave 0.10 over their whole height.

The walls were first thinned, to 1.70, so that rev A's west wall could bow
outward over S1's DIP keys as the board went in (git history has the FEA).
Rev 2026.11 has no S1 (case.dip_slot), so no wall has to bend any more; a
rev A board needs the old 1.70.

One thickness all round since 2026-10-17 (Wells). Where a wall changes
thickness the slicer stops and restarts its wall lines, at the same spot on
every layer, and the outside showed raised lines there."""

COVE_R = 1.50
"""Fillet where each wall meets the floor. A wall squeezed in the hand bends
most there, and across the print's layers, so the corner is rounded to spread
the strain."""

# --- fasteners -------------------------------------------------------------

TRAY_SCREW_CLEAR_D = 3.40
"""The screw's bore up through the tray's floor and boss. At 2.80 it printed
tight enough that the M2.5 screw's thread (2.5 across) cut into it, so the
screws were slow to go in and out (Wells, 2026-11-24; 0.6 mm nozzle,
PETG-CF): a printed bore comes out at least 0.30 under its drawn size. 3.40
is ISO 273's coarse clearance for M2.5 (3.10) plus that. A loose bore costs
nothing here: the pocket locates the board, and the screw threads into the
panel's standoff or the LC's insert above. It leaves the boss a 1.30 wall."""

SCREW_CLEAR_D = TRAY_SCREW_CLEAR_D
"""The screw's bore through the lattice's posts. 2.80 until 2026-12-15, when the
screws bit into the printed posts as they had the tray's bosses (Wells)."""

SCREW_HEAD_D = 5.00
"""Counterbore for an M2.5 pan head, in the floor's underside."""

SCREW_HEAD_DEPTH = 1.50
"""Counterbore depth from the floor's underside: at least 0.90 above the foot
pocket's ceiling (FOOT_POCKET_DEPTH), so the head stays out of the foot. 1.40
until 2026-10-17, when 1.00 pockets left the heads only 0.40 of it; Wells:
"make the screws go in deeper. Probably just need another .5mm", so 1.90. The
pockets went to 0.40 on 2026-10-18 and the counterbore came up with them, and
down again with them to 0.60 on 2026-11-19. It stayed when the pockets went to
0.55 on 2026-11-24, as the screws' reach sets it. The head seat is at Z -5.50: the
Pro's 18 mm screw stops 0.54 short of the panel's underside (its blind
standoff wants about 0.5) and the LC's 10 mm screw reaches the bottom of its
4.50 insert bore."""

FOOT_D = 10.00
"""The rubber feet's diameter (Wells, 2026-10-17)."""

FOOT_POCKET_CLEAR = 0.20
"""Per side, round each foot in its pocket: a guiding fit (docs/cad-routine.md)."""

RECESS_DEPTH = 0.55
"""How deep the foot pockets and the label recess are, in the floor's
underside. Their ceilings print on support material, which peels off (Wells
prints it in Bambu's Support for PLA/PETG). It has to be two layers deep: at
0.20 and 0.40, on a 0.30 first layer and 0.42 layers, each was one layer deep
and the support in it a sliver that would not come out (Wells, 2026-11-19).

A recess prints in whole layers: the slicer cuts each layer at its middle. On
0.30 + 0.42 layers the second layer runs 0.30 to 0.72, so 0.60 printed 0.72
deep, and the 1.5 mm feet stood only 0.78 proud, too little clearance to the
table (Wells, 2026-11-24). The tray's project now prints that second layer as
two of 0.21 (a layer-height range from 0.30 to 0.72), and 0.55 then prints
0.51 deep, two layers of support, feet 0.99 proud. 0.55 sits clear of every
cut either way: on plain 0.42 layers it prints 0.72, as before.

The pockets hold the stick-on feet so they don't slide, and the recess keeps
the label's edges from being scuffed (Wells). History: the foot pockets were
1.00 until 2026-10-18, then 0.20 (Wells: "make foot recess in bottom case .2mm
instead of 1mm"), then 0.40 the same day, 0.60 from 2026-11-19; the label
recess 0.20 from 2026-11-16, 0.60 from 2026-11-19."""

FOOT_POCKET_DEPTH = RECESS_DEPTH

FOOT_COVER = 0.50
"""How far inside its foot's edge each screw counterbore stays, so the foot
hides the screw."""

LABEL_W = 31.75
LABEL_L = 63.50
"""A 2.5 x 1.25 in sheet label, the size the bench's polyester label sheets
come in (Wells, 2026-11-15; 2.5 x 1 in from 2026-11-14), in a recess in the middle
of the floor's underside, its long side running front to back. Across, it
would leave under a millimetre of flat beside the bottom chamfer and run into
the feet."""

LABEL_CLEAR = 0.50
"""Per side, round the label in its recess: room to lay it in by hand, and
for the die-cut's own tolerance."""

LABEL_R = 1.50
"""The recess's corner radius. Sheet labels are usually rounded 1/16 in
(1.59); at LABEL_CLEAR, a corner this round also takes a square-cornered
label, so either fits."""

LABEL_DEPTH = RECESS_DEPTH
"""Label stock is about 0.1 thick, so the label sits well under the floor's
face and its edges can't catch."""

STANDOFF_D = 6.00
"""Boss diameter under each mounting hole, in the tray. Wide enough to carry
the board and to leave a printable wall around the screw's bore
(TRAY_SCREW_CLEAR_D)."""

LEG_D = 6.00
"""LC lid leg diameter -- enough plastic round a 3.60 insert bore."""

INSERT_D = 3.60
"""Bore for an M2.5 brass heat-set insert in the LC lid's legs. Final MPN is
an open item in the spec; re-cut this if the chosen insert differs."""

INSERT_DEPTH = 4.50

ACRYLIC = 1.50
"""The LC's clear cast-acrylic top (hardware/panel/airwriter-lc-top.svg):
1/16 in, sold as 1.5 mm (Wells, 2026-10-29, after a day on 1 mm: his library
had only 1 and 3, and 3 would stand 1.5 proud of the rim with no room to sink
it past the mini-DINs). The frame stands it so its face is ACRYLIC_FACE_UNDER
under the rim, whatever its thickness; at 1.50 it also rests on J2/J4's
shells, as the Pro's panel does, and a sheet up to 1.60 still sits no prouder
than the rim."""

ACRYLIC_FACE_UNDER = 0.10
"""How far the acrylic's face sits under the tray's rim: close enough to read
flush, never proud."""

ACRYLIC_UNDERSIDE = CAVITY + PANEL - ACRYLIC_FACE_UNDER - ACRYLIC
"""The acrylic's underside above the board: 13.04 for 1.5 mm, on the shells."""

GLUE_LINE = 0.10
"""The UV-cure glue between the LC frame's leg tops and the acrylic (Wells,
2026-10-28, over 0.50mm VHB tape). The frame stops GLUE_LINE under
ACRYLIC_UNDERSIDE. A print up to 0.10 tall still leaves the face no prouder
than the rim; one short leaves the glue more to fill."""

FRAME_RIM_IN = 1.50
"""How far inside the board edge the LC frame's rim reaches. Outward it runs
to RIDGE_CLEAR short of the pocket wall, as the lattice's lip does."""

FRAME_RIM_H = 2.50
"""The LC frame's rim and arms, deep: a rim RIDGE_H (1.50) deep was a wire
loop 104mm long until the acrylic was glued on; 2.50 is (2.5/1.5)^3, 4.6x,
as stiff. On rev A it stops 0.13 above S1's body plus PART_TOP_CLEAR, the
tallest part under it but the mini-DINs, which cut it."""

FRAME_ARM_W = 2.40
"""Each LC frame leg's arm out to the side rim: six 0.4mm lines."""

FRAME_CAP = 0.60
"""The cap over the LC frame's D3 tube, three 0.2mm layers. Rev 2026.11's
LED stands to 11.85; the cap's underside is 0.49 over it, about
PART_TOP_CLEAR."""

LC_LIGHT_CLEAR = 0.25
"""The LC light tube's inside, this clear of D26's and C46's courtyards. It is
also what keeps the loose tube on its dot: it can wander only this far, plus
the courtyards' own margin round the parts (lc_light.py)."""

LC_LIGHT_APERTURE_D = 3.00
"""The round opening in the LC light tube's cap, under D26's 5.64 dot: about
half its width, a quarter of its light. Smaller than the dot on purpose, a
diffuser: the LEDs are bright (Wells, 2026-10-29)."""

LC_SWITCH_CLEAR = 0.20
"""The LC light tube's sleeve round SW3's body, a side: the guiding fit
(docs/cad-routine.md), so the switch holds the loose part on its dots and the
part braces the tall switch (Wells, 2026-10-29). Its collar is the lattice's,
COLLAR_BORE_D in the top COLLAR_H."""

LC_LIGHT_PLAY = 0.20
"""Between the LC light tube's top and the acrylic, which traps it: room for a
print that comes out a little tall, so the tube never presses on the top."""

FRAME_TUBE_MIN_WALL = 0.45
"""The thinnest wall of the LC frame's D3 tube, one printed line: on rev
2026.11 the LED's 4 mm spacer stands 0.38 from the board's east edge, and the
tube runs out to the rim's outer line there, as the lattice's tube was let do
on that branch."""

# --- openings --------------------------------------------------------------

PORT_CLEAR = 0.40
"""Radial clearance added to each connector's own solid when it is subtracted
from the front wall, and the clearance over J2's and J4's tops. The spec's
assertion floor is 0.30; J2's and J4's sides and bottoms have MINIDIN_CLEAR
instead."""

MINIDIN_CLEAR = 0.20
"""J2's and J4's windows, at the sides and the bottom. At PORT_CLEAR the sides
had 0.40 and the bottom 0.59, and both looked "slightly too big" round the
real sockets (Wells, 2026-11-19). The top keeps PORT_CLEAR: the sockets'
tops go in first, under the lintels, and the board rocks down from there, so
the rest of each socket comes down into place from inside and above the
window's bottom, never below it. At 0.42 mm layers the window's bottom prints at the
nearest layer line, which leaves 0.27 here."""

MINIDIN_FACE_DEPTH = 1.90
"""How far into the front wall, from its outer face, J2's and J4's windows are
sized to the socket's front shell (MINIDIN_CLEAR, PORT_CLEAR). 2.15 behind the
face the socket's underside steps down 0.25 (its vendor STEP), inside the
2.40 wall (THIN_WALL). Behind MINIDIN_FACE_DEPTH each window's bottom drops
to MINIDIN_STEP_CLEAR under the step, where only the inside of the opening
sees it, and the opening at the face stays as close as it is. 0.25 in front
of the step, so the edge where the bottom drops clears the step's face by
more than MINIDIN_CLEAR."""

MINIDIN_STEP_CLEAR = 0.50
"""Under the socket's step, behind MINIDIN_FACE_DEPTH. A window's bottom
prints up to half a layer higher than drawn (the slicer fills a layer whose
mid-height is solid), so MINIDIN_CLEAR here would print at 0.02 on Wells's
0.30 + 0.42 mm layers, under the socket's feet. 0.50 prints at 0.44 there,
and at least 0.29 on any layer up to 0.42. It is inside the wall, out of
sight, so it can be generous."""

RESET_DRILL_D = 1.20
"""The bit for SW1's reset hole, drilled through the east wall with the reset
jig (reset_jig.py): a 1.2 mm or 3/64 in bit, room for a paperclip. The wall is
solid there since 2026-11-19. Printed sideways through a wall a hole comes out
as a slit and marks the wall's layers, and Wells drilled it out round anyway
(2026-10-17: "i'm going to drill it out to make it perfectly round")."""

JIG_BORE_D = 1.30
"""The jig's guide for RESET_DRILL_D. It prints upright, so it comes out
round, and a little small, as printed holes do: run the bit through it once
before using it."""

JIG_BORE_L = 10.00
"""How far the jig guides the bit: the jig's thickness off the east wall."""

JIG_FENCE = 3.00
"""Thickness of the jig's fence, which bears on the back wall's outside."""

JIG_REACH = 15.00
"""How far the fence reaches across the back wall from the east wall's face:
past the 5 mm corner round onto 10 mm of flat."""

JIG_PAST = 8.00
"""How far the jig runs past SW1 toward the front, and stands over its
button's axis."""

PLUNGER_BORE_D = 3.80
"""SW3's test plunger, through the LC lid. Matches the art panel's 3.8mm
NPTH (hardware/panel/panel_layout.py TEST_HOLE_DIA) and the acrylic top's hole,
so the three tops behave alike: the plunger measures 3.1-3.2 tapering to 3.5,
and stands 0.2 E / 0.2 S of the model's axis (TEST_PLUNGER_OFFSET). It was
2.25, from the panel's first switch, and stopped this plunger."""

DIP_SLOT_Z0 = 4.60
DIP_SLOT_Z1 = 9.90
"""S1's key slot, z above the board's top face.

WIDENED 2026-10-14 from 5.20-9.30 after the first print: the keys touched
both the top and the bottom of the slot and could barely be toggled. A piano
key rocks, so its tip needs room above and below; 0.60 more on each edge. The
top now stands 0.49 above S1's body (9.41), which reopens a sliver of the view
past the switch described below, traded for keys that work.

What follows is the slot's earlier history.

Sized to the switch's OWN key recess, not to the key tips. The part in the
render is generated by the shop repo's scripts/board-model/tools/dp08rp.mjs,
which models more than the footprint's plain-box VRML: each key rocks in a
1.7mm-wide slot spanning z 5.6-9.0, the key levers carry a lip running down to
z 5.8, the keys themselves sit at 8.11-9.01, and the moulded body tops out at
9.41.

So the opening runs 5.20-9.30: it clears the whole lever, not just the tip, and
stops 0.11 below the body's top so the wall never opens onto the void above the
switch. An earlier 6.60-10.60 did exactly that -- Wells saw a black bar above
the keys, which was the case looking past the part into empty cavity. The one
before that, 7.60-9.50, was only 1.90mm and could not be worked with a tool.
"""

FOOT_RELIEF = 0.60
FOOT_RELIEF_H = 1.60
"""The LC lid's legs are trimmed by FOOT_RELIEF for their first
FOOT_RELIEF_H, so a leg does not stand on a small SMD part crowding a
mounting hole. C22 (a 0603, 1.24mm tall) reaches within 2.844mm of H4's
centre against the 3.00mm leg radius; 0.60 of relief clears it by 0.44.
Above the relief the leg keeps its full LEG_D, so the heat-set insert has
1.20mm of wall over most of INSERT_DEPTH."""

DIP_SLOT_R = 1.00
"""Corner radius of the DIP slot window, seen from the side. The window sits
in the flexing west wall (THIN_WALL) and its square corners were the peak
strain there, 2.0%; rounded, 1.65%. The rounding fills back only the very
corners: the outer keys' own corners sit DIP_SLOT_MARGIN (0.80) in from the
window's ends and 0.30 below its top, 0.63mm inside the 1.00 arc."""

DIP_KEY_HALF_WIDTH = 0.65
"""Half a key's width. The DP-08RP's keys are 1.30mm wide (dp08rp.mjs's KEY.w,
traced from the footprint's F.Fab rectangles), so the key BAND reaches this far
past the outermost key centre. The slot is built from the band's edges, not
from the pad column centres."""

DIP_SLOT_MARGIN = 0.80
"""Added at each end of the key BAND'S OWN EDGE (outermost key centre +-
DIP_KEY_HALF_WIDTH), not at the pad column centres directly.

CORRECTED 2026-09-08: this used to be 0.60, added straight onto the pad
column centres (footprint-local x = -8.89 .. +8.89) with no allowance for
the key's own 1.30mm width -- so the outer two keys' own edges, at
centre +- DIP_KEY_HALF_WIDTH (0.65), poked 0.05mm past the old margin and
into the wall material (0.65 - 0.60 = 0.05mm overlap), which is what showed
as the side-surface glitch. Raised to 0.80 so there is real margin (0.15mm)
outside each key's own edge once DIP_KEY_HALF_WIDTH is subtracted first --
see case.dip_slot()."""

RESET_ACTUATOR_Z = 1.90
"""Height of SW1's button axis above the board's top face. Rev 2026.11's SW1 is
the BZCN TSB001A3518A (LCSC C2888448): its 3.0 x 1.5 mm button spans z
1.15-2.65 in LCSC's model, which hardware/airwriter/lib/make_sw1_model.py
redraws. Rev A's Panasonic EVQP44B3M put it at 1.75 (half its 3.5 mm body,
derived, never measured); a rev A tray is in git history at the hw-rev-a tag.
Unmeasured on a real TSB001A3518A."""

# --- derived ---------------------------------------------------------------

_min_x, _min_y, _max_x, _max_y = bg.outline()
BOARD_W = round(_max_x - _min_x, 6)
BOARD_L = round(_max_y - _min_y, 6)

EXT_W = round(BOARD_W + 2 * WALL, 6)
EXT_L = round(BOARD_L + 2 * WALL, 6)

Z_BOARD_BOTTOM = -PCB
Z_FLOOR_TOP = Z_BOARD_BOTTOM - STANDOFF
Z_FLOOR_BOTTOM = Z_FLOOR_TOP - FLOOR
Z_LID_UNDER = CAVITY
Z_WALL_TOP = CAVITY + PANEL

EXT_H = round(Z_WALL_TOP - Z_FLOOR_BOTTOM, 6)

POCKET_W = round(BOARD_W + 2 * POCKET_CLEAR, 6)
POCKET_L = round(BOARD_L + 2 * POCKET_CLEAR, 6)

CORNER_R = bg.corner_radius()
"""The board's own corner radius, read from its Edge.Cuts arcs (2.00mm as
drawn). The art panel (hardware/panel/panel.kicad_pcb) shares this exact
outline -- same 62 x 104.27 footprint, same R2.0 corners -- so this one
number, read only off the main board, also governs the panel/lid seat."""

POCKET_R = round(CORNER_R + POCKET_CLEAR, 6)
"""The board's corner radius grown by the pocket clearance: the board pocket
and the panel/lid seat's corner radius. What the board's rounded corner
naturally sweeps out at POCKET_CLEAR standoff."""

EXT_R = round(CORNER_R + WALL, 6)
"""The board's corner radius grown by the wall thickness: what offsetting
the board outline outward by WALL naturally produces at the tray's exterior
corner, and a better printed part than a sharp vertical arris."""

# --- light-guide lattice ---------------------------------------------------
# docs/superpowers/specs/2026-10-14-light-guide-lattice-design.md. Its height
# is CAVITY: the panel rests on lattice and mini-DIN shells together.

LATTICE_WALL = 0.70
"""Cell walls: two 0.35 lines, so each cell still prints as a closed loop and
the nozzle stays off the open cells. 0.80 until 2026-12-16; a wall one line
wide (0.45 to 0.60) saved no more time and strung across them."""

LC_TUBE_WALL = 0.80
"""The walls of the LC's light tubes (lc_frame.py, lc_light.py)."""

LATTICE_INSET = 0.25
"""Lattice outline inside the board outline; with POCKET_CLEAR that is 0.55
to the tray walls."""

POST_D = 8.00
"""Posts at H1-H4: a 0.80 wall round the standoff pocket."""

NUT_POCKET_D = 6.40
NUT_POCKET_DEPTH = 3.30
"""Pocket in each post top for the panel's Würth 9774030151R standoff (Ø5.1
x 3.0, soldered to a 6.0 land): the land plus fillet, and 0.3 below the
standoff's end so the panel bears on the lattice, not on the standoffs."""

PART_CLEAR = 0.40
PART_TOP_CLEAR = 0.50
"""Grown onto each part envelope sideways / on top (components.py)."""

D3_TUBE_CLEAR = 0.25
"""The power LED's tube: the panel's FR4 window plus this, inside."""

D3_LIP_WALL = 0.50
"""Least wall round the power LED's tube in the lip: one printed line and a
little over. It was 0.10 at the case's corner until 2026-12-15, which no
nozzle prints, and the slicer left a gap there (Wells)."""

RAIL_W = 2.40
"""Rails forward to the H3 and H4 posts, centred on them. The east one passes
over U1's shield, west of its antenna keepout (56.00)."""

SKIN_H = 0.76
"""The skin under the panel in front of the grid: three layers at 0.28 with a
0.20 first one. It was RIDGE_H deep until 2026-12-16."""

KEEPOUT_CLEAR = 0.25

TEST_PLUNGER_D_TOP = 3.10
TEST_PLUNGER_D_BASE = 3.50
TEST_BODY_TOP = 3.20
"""SW3's plunger, measured by Wells on rev A: 3.1 at the lattice top, tapering
to 3.5 where it enters the switch body, which stands about 3.2. (The KiCad
model's plunger is a plain 3.5 cylinder.)"""

TEST_PLUNGER_OFFSET = (0.20, -0.20)
"""Where the real plunger stands relative to the KiCad model's axis (east,
north). A collar on the model's axis pushed the plunger about 0.4 west and
0.4 back; moved 0.4 east and forward, it pushed it east and forward instead.
So, split the difference (Wells, 2026-10-15)."""

COLLAR_H = 2.00
COLLAR_BORE_D = 3.60
COLLAR_WALL = 1.00
"""Collar bracing the tall test plunger in the lattice's top COLLAR_H only:
0.25 a side on the plunger's 3.1 at the top, 0.21 on its 3.18 at the collar's
foot, so it steadies the plunger without dragging on it. Held to the cell's
four walls by LATTICE_WALL ribs. (Wells, 2026-10-15: "really tall and
wobbly".)"""

RIDGE_H = 1.50
RIDGE_CLEAR = 0.10
"""Lip round the lattice's top edge, reaching to RIDGE_CLEAR short of the
tray's pocket wall, so the lattice sits snug and the gap round the panel's
edge shows black plastic instead of the inside of the case (Wells,
2026-10-15)."""

