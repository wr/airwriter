# Status language v2 — design

Linear: W-1037. Written 2026-10-14, after rev A bring-up. Supersedes the "States" bullet of
`2026-08-20-dot-panel-cover-design.md` §5 and the teal-only material model in its §1 table.

**Amended 2026-12-14**: the settings page no longer draws the panel beside its name; the
sidebar shows the name alone, AirWriter or AirWriter LC. `/api/panel` still sends the frame.

**Amended 2026-11-30** (`W-1230 A job to a printer that isn't there shows Printing, on the
wrong printer`): Wells's rule, "it should never show as connected if there is no real
connection". Printing is entered when the job's printer answers, not when the job starts. A job
started for a StyleWriter or QuickDraw LaserWriter that is not answering leaves the panel and
the page in Printer offline (`PS_EV_JOB_UNHEARD`); the first answer cuts to Printing with no
moment between, and with no answer the job ends in Job failed. Not designed yet: a panel that
was Ready for a shared LaserWriter plays Printer gone as such a job starts, and a cancel while
it waits plays Printer back. Row 6 below reads "a job
starts" for the ImageWriter, whose line is its answer; its row 4 (a line down at the start,
Needs attention after 3 s) is unchanged. Approved on board 1 with the Color StyleWriter 2500.

**Amended 2026-12-15**: Busy is for a tap with something on, not for every tap that finds the
job lock taken. The port task holds that lock for its own questions to the printer (about 6% of
an idle board's time with a StyleWriter listed and switched off), and a tap then showed Busy and
printed nothing. It now waits up to 3 s, with nothing new on the panel (SPEC 3.15).
A tap meant to stop a job that ends by itself first says Busy too, and prints no test page.

**Amended 2026-11-16** (`W-1165 A tap of the test button stops any print job`): a tap stops
whatever prints, anyone's job and not only the test page, and the panel shows Cancelled at the
tap, though a sheet already in the printer still comes out; Busy is for a tap the board can't act
on. Wells picked showing the stop at the tap from three previews (at the tap; the frozen print
held dim until the sheet is out; Saved's ring at the tap, Cancelled at the end) and approved it
on board 1 with the Personal LaserWriter 300, whose last sheet takes up to 17 s. See Cancelled,
Busy and the test button below.

**Amended 2026-11-16** (`W-1162 Remove the DIP switch code: rev A boards ignore S1, the page's switches decide`): gamer mode is Rainbow status lights, a switch on the settings
page's About on every board, not DIP7, and no DIP change wakes the panel: no board reads its
switches.

**Amended 2026-11-15: the panel is read from the front** (`W-1153 The panel reads from the
front, with the sockets at the back`, `2026-11-15-which-way-it-faces-design.md`). AirWriter
sits with its sockets toward the wall, so every pattern here is drawn as seen from the side away
from them: row 0 is the row farthest from you, column 0 is on your left, and the test button is
at row 4, column 3. `lg_row()` and `lg_col()` turn each LED's place in `LG_MAP`, which stays in
the board's own rows and columns. Directions in this design read from the front: the boot wave
from the top-left, the print head down the rows, the page off the top, the update's fill from
the bottom, the stripes green at the top. Patterns that come out of a socket light the same LEDs
as before, which are now along the top edge (below). Per-dot hashes key on the front positions,
so each dot's tint and phase moved to another dot. Every board does this, rev A included.

## Goal

Anyone across the room can tell what the AirWriter is doing, without opening the web page:
setting up, joining Wi-Fi, ready, printing, waiting on the printer, needs attention, or a
failed job. A printer that is switched off is not an error. The panel goes quiet when nothing
is happening, and greets you with a short animation at power-on.

## What the hardware can and cannot tell us (rev A)

**One status line from the printer.** HSKo (the printer's DTR) reaches IO8 through the SP3232.
The ImageWriter II Technical Reference, Appendix E, says it "goes false … when the printer is
unable to receive data (deselected or busy)"; paper-out deselects the printer and lights its
error lamp (Chapter 5, Paper-Out Sensor). A printer that is off or unplugged leaves the line
undriven, which the receiver also reads as false. So on rev A **off, unplugged, deselected and
paper-out are electrically identical.** Self-ID (`ESC ?`) needs a selected printer, so it
cannot split them either.

Firmware separates them by context instead:

- not ready **while idle** → the printer is off, unplugged or deselected: *Printer offline*;
- not ready **for 30 s during a job** → paper, jam or SELECT pressed: *Needs attention*.

Rev B could do better: HSKo sits at about −5 V when deselected, 0 V when off and +5 V when
ready, so an ADC tap on it would separate all three. Out of scope here; noted for rev B.

**The panel's materials (measured on board 1, by eye, and in the 2026-10-17 colour map).**

| Material | Count | Brightness vs FR4 | Colour behaviour |
|---|---|---|---|
| P — bare FR4 | 14 | 100% | crisp; red, orange, yellow and green true; blue reads sky blue at hue 240 only (195–230 cyan), 270 pale lavender, 285–315 pink; every white cream |
| B — single mask | 9 | ~10% | fuzzy, larger halo with a yellow-green rim; red passes well, 240 stays blue, yellow goes lime, white goes mint green |
| L — double mask | 14 | ~5% | as B, dimmer and smaller; orange goes brown, pink and lavender fade to grey |

The mask is matte black. The panel, not the LEDs, shifts blue: a bare LED shows pure blue, and
through the FR4 the same LED reads cyan-blue (the laminate dims blue and likely fluoresces
green-yellow under it). The colour map is 40 colours on every kind of dot, photographed; its
readings are `tools/lights/panel_colours.json`, which the wiki's animations are drawn from.

The gap cannot be closed: even at full drive a B dot reaches about half an FR4 dot and an L dot
about a quarter, at a current rev A cannot hold as a steady state (no hardware current limit).
**So information lives on the 14 FR4 dots.** Mask dots are atmosphere: dark in calm states, and
driven hard only in short animations and in the red/amber states, where their colour survives.

## State model

Display states, highest priority first:

| # | State | Entered when | Left when | IPP |
|---|---|---|---|---|
| 1 | **Booting** | power-on | the boot wave ends: once the board has settled (below, W-1049's quiet power-on), at the earliest 3.0 s and at the latest 30 s after power-on | idle |
| 2 | **Setup** | no credentials, or the boot-time join failed; sub-state *phone joined* while ≥1 station is on the AP | credentials saved (the board reboots) | — |
| 3 | **Joining Wi-Fi** | the boot wave ended without Wi-Fi (the 30 s cap), and after any disconnect once joined | got an IP | — |
| 4 | **Needs attention** | a job is active and HSKo has been false for `STALL_ATTENTION` (30 s) -- or for `OFFLINE_DEBOUNCE` (3 s) if it was already false when the job started: no printer to wait for | HSKo true (the job resumes), or `STALL_ABORT` (600 s) passes → job fails | stopped, `media-empty` |
| 5 | **Job failed** | a job ends in failure (transfer cut, rip error, stall abort) | `FAILED_HOLD` (60 s) passes, or the next job starts | idle; the job is aborted |
| 6 | **Printing** | a job starts | the job ends | processing |
| 7 | **Printer offline** | no job, HSKo false for `OFFLINE_DEBOUNCE` (3 s), counted from the end of the boot wave (the ImageWriter reports busy for ~3.5 s after the AirWriter powers up, W-1039) | HSKo true | stopped, `other`¹ |
| 8 | **Ready** | Wi-Fi up, HSKo true, nothing above applies | — | idle |

**Quiet power-on** (W-1049; Wells, 2026-10-16: a normal power-on showed the Spin, Joining, the
green, the printer gone and back, then Ready). The boot wave is all a normal power-on shows. It runs
until the board has **settled**, then goes out (1.3 s) straight into the state:

- settled means Wi-Fi is up and the printer line has held still: ready for `BOOT_SETTLE_READY`
  (1 s), or not ready for `BOOT_SETTLE_OFFLINE` (10 s, counted from power-on: a printer switched on
  with the board keeps its line down for a few seconds while it starts). Setup mode or a job
  starting settles it at once;
- the boot wave runs at least `BOOT_MS` (3.0 s, its own show) and at most `BOOT_CAP` (30 s), so it
  never looks hung;
- after it: Ready with nothing else, or Printer offline's embers directly (no "gone"), or Setup
  (no credentials), or Setup opened by the two red pulses (the saved network was tried and
  failed), or Joining (still no Wi-Fi at the cap);
- the green Wi-Fi moment opens the Ready after the boot wave only on the first power-on after Wi-Fi
  was saved from the web page (the restart that follows; a flag that survives the restart, not a
  power cut), as confirmation. Otherwise it opens a Ready entered from Joining: a real rejoin.

After the boot wave, every moment plays for real changes as before.

**Asleep** is a modifier, not a state: after `SLEEP_AFTER` (300 s) with no activity while in
*Ready* or *Printer offline*, the panel fades to fireflies: a few dots breathing in turn. States
1–6 never sleep.

**Cable result** (W-1055) is a modifier too: after a cable test, its result shows over Setup,
Joining, Ready or Printer offline for 2.4 s (1 s when no cable was tested); a job hides it. The
test runs from the test button while the printer is not ready (a cable from J2 to J4 holds HSKo
false), or from the web page. It runs through TashTalk, so with no chip in U7, or one not running
TashTalk, no cable is tested and the panel says that instead of red (W-1063).

**Activity** (wakes the panel and resets the sleep timer): any display-state change, a job
operation arriving (Print-Job, Validate-Job; the server has no Create-Job), a test-button press,
a DIP change, a cable test's result.
Get-Printer-Attributes does **not** count: Home Assistant's IPP integration polls it every
30 s and would keep the panel awake forever. (This trades away "lights up when the print sheet
opens"; Validate-Job still lights it the moment you tap Print.)

¹ Checked 2026-10-14: `offline-report` is a CUPS keyword, absent from the IANA IPP registry, so
the registered `other` is used. Check on an iPhone what the print sheet shows in this state.

### Behaviour changes that come with it

- **A stalled job pauses instead of aborting.** Today the 30 s stall fails the job and purges the
  rest of the page. Now the job waits (attention state, phone shows out-of-paper) and resumes
  when HSKo returns, for up to `STALL_ABORT`. This also means raising `job_pipe`'s
  `PUSH_TIMEOUT` (20 s today) to cover the pause, since the upload backs up behind the stalled
  printer. **Risk:** the phone's upload connection is held open for the whole pause; whether iOS
  tolerates a multi-minute stall is unverified. If it does not, the follow-up is to spool the
  ripped printer stream (~115 KB per page) in PSRAM so the upload can finish independently.
- **A printer stuck busy while idle gets a CTRL-X (W-1039).** Serial-line noise (a cable replug,
  power-up) can leave the ImageWriter holding DTR false with SELECT lit -- an unprinted line in
  its buffer. On board 1 it stayed stuck 120 s without help and cleared 4.1 s after a CTRL-X
  (cancel current line), sent past the flow control. Rule: no job, line not ready for 5 s, then
  at most every 60 s while it stays stuck; never mid-job, where a low line is paper or a jam.
- **Wi-Fi reconnects forever after a drop**, with backoff 1, 2, 4 … 30 s. Today the station
  gives up after 8 retries and the panel keeps showing Ready. A drop never flips the board into
  setup mode; only a failed boot-time join does (unchanged).
- **The setup AP reports stations joining and leaving** (`WIFI_EVENT_AP_STACONNECTED` /
  `_STADISCONNECTED`), driving the *phone joined* sub-state.

## Panel language

Colours are drive targets before the cap: `LG_BRIGHTNESS_CAP` 48/255 on FR4 dots, except Needs
attention, which gets `LG_ALERT_CAP` 96/255 (tuned on board 1: at 48 it was too dim to notice).
Every pattern peaks at 100% of its cap: peaks of 60–90% read too dim on board 1, so each was
scaled up to full with its lower levels in proportion (the same animation, brighter). The
boot wave's 60% hold is the exception.
"FR4 only" means mask dots stay dark.

Every pattern uses the array: position drives sweeps, ripples and the print head, and each dot
carries a fixed per-dot variation (a hash of its row and column) in phase, period and hue, so no
state reads as one big LED. Hue offsets stay inside each state's colour family. Setup's pairing
blink is the one pattern that flashes every dot together; its dots still differ in hue.

**The palette's rules** (from the colour map): red means a failure and nothing else (330 round
to 15 all read red); blue is hue 240 exactly; there is no purple; white goes on the FR4 dots
only, since under the mask it turns mint.

| State | Dots | Pattern |
|---|---|---|
| Booting | all; mask at 190/255, 1% under 4× | **boot wave**: a rainbow in diagonal bands from the top-left corner to the bottom-right, hue `90·t − 14·(row + col)` degrees at saturation 90%, so each dot goes round the wheel every 4 s, the bands cross the panel in about 2 s, and neighbours are always close in hue; steady, no pulse. It comes in from the top-left corner (each dot fades in over 0.6 s, the bottom-right 0.4 s after the top-left), and once the board settles it rolls off the panel the way it flows, over 1.3 s, the bottom-right corner last (so a board settled by 1.7 s ends dark at 3.0 s). While it waits longer it eases to 60% between 3 and 4 s, which keeps the draw down while Wi-Fi joins. (Wells, 2026-10-28, picked on the shop's 3D model of the board. It replaced the Spin, a hue wheel turning round the test button: through the mask a dot's brightness swings hard with hue, a double-mask dot nearly black at red and bright at green, so the turning wheel blinked mask dots on and off out of step. At first it turned at 30° a second, which on board 1 read as too slow; Wells picked 90 from previews. Its mask cap, `LG_BOOT_MASK_CAP`, keeps its heaviest frame under the Spin's.) |
| Setup | FR4 only | sky blue (hue 240° ±6° per dot, drifting ±3°) **pairing blink**: a 25% glow (on the glow, below), and every 2.4 s every dot flashes to 100% twice together (90 ms and 390 ms in, ±70 ms), like a gadget waiting to pair. (A radar sweep, an arm turning round the test button, never read on the scattered FR4 dots.) |
| Setup, phone joined | FR4 only | the same blues, steady at 88% with a per-dot shimmer of ±12% on its own 3–5.5 s period |
| Joining Wi-Fi | FR4 only | sky blue (hue 240° ±6°) **rings pulsing outward** from the test button every 0.9 s, 10% floor (resting on the glow), 100% at the ring |
| Wi-Fi connected | FR4 only | the first moments of a Ready entered from Joining, or from Booting on the first power-on after Wi-Fi was saved (`greeted`): a green field (hue 130° ±14°) with a ripple outward over 1.4 s, held, then cross-fading to Ready's white between 2.2 s and 3.2 s. Green means "connected, or it worked" (W-1049, FeatherFrame's green): here, Wi-Fi; as a sweep and a glow between the sockets, "this cable works" (W-1055). |
| Ready | FR4 only | **neutral white**, each dot slightly warm or cool, breathing on its own 5–9 s period between 43% and 100% (first tuned at 16–38%, which peaked under 6 counts and was invisible in daylight on board 1, then 30–70%, still too dim; 43–100% is 2.2× the drive of that). (Colour tweaks made on 10-14/15 were judged while the board was actually in Printer offline, so they were reverted to this.) |
| Ready, gamer mode | FR4 only | DIP7 on: hue from position plus time, a slow RGB drift (one wheel per ~14 s), saturation 75%, the same breathing (7% + 93% of it) |
| Printer offline | FR4 only | **warm embers**: hue 25–43°, saturation 50–62%, each dot on its own 7–13 s cycle, mostly at 15% and swelling to 100%, resting on the glow (the first 5–32% tune and the second 9–60% were lost in daylight; at 15%, one count, the dots flickered, W-1115) |
| Printing | all; mask at 4× | **print head**: a bright white dot crosses the current row in 1.5 s, inking it warm (hue 28–48°) behind; rows advance top to bottom and alternate direction like the ImageWriter's bidirectional head; the two rows above hold fading ink (25%, 12%), the rest 3%. Every ink level k is drawn at glow + (1 − glow)·k, so the trail steps down to the glow and still reads (W-1115) |
| Needs attention | all; FR4 at the alert cap (96/255), mask at 4× | deep amber (hue 18–30°: at 36° the bright green die washed it toward white) **double ripple** from the test button: two wide rings 350 ms apart every 2 s over a 12% amber floor (resting on the glow), so the panel is never dark while it needs a person |
| Job failed | all; mask at 4× | red (hue 352–12°): three 200 ms **glitch flashes**, each on a different random ~65% of dots, then a pulse 33%→100% whose period varies ±15% per dot, until the hold ends |
| Cable test | the strip between the sockets; mask at 4× | everything stays in the three rows by the sockets, from the front the top three rows, columns 2–6 (from just past LocalTalk's socket to the printer's: 10 dots), the rest dark (Wells, 2026-10-16: it was the whole panel). A band **sweeps** from the LocalTalk socket to the printer's and back (600 ms each way), the order the test runs in, over an 8% floor (resting on the glow). Green (hue 130° ±14°), a crossover: then the strip **glows** 100% and fades by 2.4 s. Red (hue 352–12°), a straight, broken or missing cable: then the strip **blinks twice** (200 ms on, 200 off, 200 on). **No cable tested** (TashTalk didn't answer, W-1063): no sweep; after 200 ms dark the five dots within 2.8 rows of the LocalTalk socket blink red twice (200 on, 200 off, 200 on), the rest dark, 1 s in all. Red says no; where it blinks says LocalTalk |
| Asleep | two or three FR4 dots at a time | **fireflies** (W-1117): a breath starts every 2 s at a new FR4 dot and lasts 6 s, so three overlap and two or three dots are always lit. Each breath is in the curve of the old Mac laptops' sleep light, `(e^sin − 1/e)/(e − 1/e)` driven linearly: from off up to 100% of the cap and back to off. Every FR4 dot takes a turn, in a shuffled order, before any repeats, and no dot breathes twice at once (a round never opens on either of the last round's last two dots). Neutral white, or in gamer mode a slowly cycling hue, each firefly 40° on from the one before. Fade into sleep over 10 s; wake instantly. (Was a fixed pilot dot at 3–12% with a rare twinkle, too dim on board 1; then one breath every 5 s at a new dot, too subtle: one dot of 14, somewhere new each time and dark most of the time. Wells picked fireflies on 2026-10-30 from previews, over a fixed dot by the test button at twice the cap and the whole panel breathing out from the test button, and approved it on board 1.) |

**The glow** (W-1115). At one or two counts of drive a dot can show only a few colours, and
temporal dithering between them reads as flicker: on a rev A board the embers' floor (red 1, green
0.63, blue 0.16 counts) hopped between red, yellow and white, at 100 fps and still at 400. So no
dot rests below the glow, 4 counts of drive (picked by eye on the board over 3, 5 and 6): every level
a state or task holds, the floors in this table and the tasks' empty parts, is lifted to it with
its hue. Fades to and from dark pass straight through: a fade that settled on the glow and then
stepped off looked odd. Frames are rendered at 8.8 fixed point 100 times a second and sent 400
times a second. A dot under 8 counts is rounded and holds still; over 8, one count is under an
eighth of its light, so it is temporally dithered (an 8-bit Ready breathe had ~6 levels and
stuttered), and a channel within 1/8 count of a whole count holds it, so nothing steps back and
forth slower than 50 times a second.

Levels in this table are perceptual: every pattern except the asleep fireflies goes through **gamma 2.2**
before the cap, on FR4 and mask dots alike, and the numbers get a final tune on the board.
No per-hue colour correction for the mask: calibration was tried and dropped (the cast is
hue-dependent and not worth a lookup table).

**Power.** Worst case is the boot wave: mask dots at about 4× (190/255) with about 1.1 channels
lit on average. Its heaviest frame is the budget every other pattern is held to, and it is held to
the Spin's it replaced (6990 counts; board 1 drew 0.46 A at about that, the whole board, on
2026-10-16), both by host test. Steady states drive FR4 dots only, so the steady draw falls
well below today's 37-dot breathe.

### Actions, moments and acknowledgements (W-1049)

`W-1049 Panel feedback for every action: OTA, reset, cables, TashTalk flash` puts everything the
board does on the panel. Wells approved the patterns on 2026-10-16 from previews rendered by the
renderer itself (the W-1049 panel-patterns page), with four held back (below).

**Colours, shared with FeatherFrame's status LED.**

| Colour | Means | On FeatherFrame |
|---|---|---|
| sky blue (hue 240) | setting up, joining | the setup portal, joining |
| green | connected, or it worked | on Wi-Fi, paired |
| amber, orange | needs a person, or not now | waiting to be added |
| pink, with a lavender shimmer | updating firmware | writing an update (purple there; the panel has no purple) |
| red | something went wrong | the join failed, no Wi-Fi |
| white | ready, done, taken | (off in normal running) |
| the four stripes | LocalTalk | — |

The boot stays AirWriter's rainbow, the boot wave (FeatherFrame breathes white). The stripes are
the classic Apple logo's without its red and purple (red is for failures, and purple reads as the
update's pink), top to bottom over the eight rows, two rows each: hue 104°, 55°, 28°, 240°
(stripe `⌊(row + 0.5)·4/8⌋`), saturation 85%, ±4° per dot.

**The sockets are along the far edge**, as seen from the front: the printer (J2) beyond column
5.1, LocalTalk (J4) beyond 2.8, USB-C beyond 0.5. A pattern about a cable starts at its socket,
drawn from row −1.6, just above the grid (the sockets themselves are 4.6 rows farther), so the
wave enters at once.

**Priority**, highest first:

1. **Tasks** own the panel while they run: the factory reset, then a firmware update, then a
   TashTalk flash. Each has its own slot; the highest-priority running one shows, so letting go
   of a reset hold uncovers an update still in progress. Tasks show over every state, asleep
   included.
2. **The display state**, with the **moments** that open some states. A moment is drawn from
   the state before (`ps_view_t.prev`) and `since_ms`: wherever its wave has not reached yet
   still shows the old state.
3. **Acknowledgements**: at most 1.6 s, drawn over the state (screen blend), on any dots they
   need. Never during a task, and not in Needs attention or Job failed, so an alert is never
   hidden. Not over an all-dot moment (Page out, Cancelled, Could not join, Printer back into
   Printing) or a cable test's answer either: together they would draw more than the boot wave. One raised during Booting waits for the boot wave to end, then plays from its start (the
   LocalTalk node comes online about 2 s into a mode-2 boot). A newer one replaces the one
   showing. They show over sleep without waking the panel; the ones a person causes also post
   `ACTIVITY` from their call site.

No frame of any of these draws more than the boot wave's heaviest (host test). FR4 dots use the
normal cap except in red phases (alert cap); mask dots use the mask cap.

**Moments.**

| Moment | When | Pattern | Length |
|---|---|---|---|
| Printer gone | Ready → Printer offline | the white drains toward the printer socket: a front runs from the far corner to the socket in 1.1 s with a white glint (100%, ±130 ms), each dot going dark as it passes, the embers fading in 250–900 ms behind it. FR4 only. | 2 s |
| Printer back | Printer offline → Ready, or Needs attention → Printing | a green wave (hue 130° ±14°, 100%) rolls out of the printer socket, crossing the panel in 1.1 s; ahead of it the old state, behind it green cross-fading to the new state over 150–900 ms after it passes. FR4 only from offline; all dots from attention (Printing's dots). | 2 s |
| Page out | Printing → Ready, the job finished | the inked sheet rises off the top: its bottom edge climbs from row 8.5 to −1.5 in 0.9 s, the ink in bands (33–100%, period 3 rows) scrolling up with it; the job's ink (warm, or the stripes for LocalTalk); Ready below the edge; mask dots carry the ink and go dark below it. | 1 s |
| Cancelled | Printing → Ready, the job cancelled; for a tap of the test button, at the tap | the print freezes where it stood (Printing's frame at the moment of the cancel) and fades out over 0.6 s; Ready fades in 0.3–0.9 s. No page out. | 0.9 s |
| Could not join | Setup after the saved network was tried and failed (from Joining, or straight from the boot wave; `ps_view_t.join_failed`) | two red pulses (hue 2° ±8°, 500 ms each, peak 100%) on all dots, FR4 at the alert cap, then Setup fades in 1.0–1.6 s. FeatherFrame's failed-join signal. | 1.6 s |

Any other change of state opens with no moment: the new state shows as it is (a job cancelled
while it waits for paper goes from Needs attention straight to Printer offline's embers).

"Cancelled" covers a tap of the test button during any job (W-1165) and an IPP Cancel-Job. The
tap's shows at once (`PS_EV_JOB_CANCELLED` from the button): a sheet already in the printer still
comes out, a laser's for up to 17 s, and the job's own end after it changes nothing on the panel.
A LocalTalk job its Mac cancels ends as finished: a Mac that cancels closes the connection like
one that is done, and the two can't be told apart.

**LocalTalk printing.** Printing keeps its print head for every job, and the ink says whose job
it is: AirPrint and the test page ink warm (as above); a LocalTalk (PAP) job inks each row in
its stripe, the head's row at 35%, the two rows behind at 35% and 22%, the rest at 12%, over the glow as above (so the
stripes show across the panel, not only near the head).

**Tasks** (besides the reset, above).

| Task | When | Pattern |
|---|---|---|
| Firmware downloading / installing | an update is arriving or being written; arg is progress 0..1000 | pink (hue 300° ±8°, saturation 90%) fills the FR4 dots from the bottom: the level's line sits at row `8 − 8.6p`, soft over one row; below it 56%, with a lavender (hue 270° ±4°) shimmer band running up through the filled part every 0.8 s, mixing to full lavender at its crest; above it 7%, on the glow. Mask dark. |
| … length unknown | arg is `LG_PROGRESS_NONE` | a lavender band climbs from below the grid to above it every 1.2 s over a 12% pink floor, on the glow |
| Verifying | the image is in; checking it | the FR4 dots pulse pink, 35% to 100%, every 0.8 s, each dot offset up to 250 ms |
| Verified | installed, set to boot | green (100%) rises through the pink (71%) from the bottom in 0.5 s, holds, fades out 1.2–2.0 s; dark until the restart |
| TashTalk flashing | the PIC is being written (about 2 s) | the four stripes at 35% on all dots, with a white bar sweeping left to right across the columns every 0.5 s |
| TashTalk OK | the flash verified | a green ripple out of the LocalTalk socket, crossing the panel in 0.9 s and leaving a 35% wash behind, fading out 0.8–1.6 s; then the state |
| TashTalk failed | the flash failed | Job failed's red glitch and pulse for 3 s, then the state |

A firmware task holds its slot until it is replaced or cleared (`LG_ACT_FW_NONE`); Verified
holds until the restart. The update's own flow decides when; W-1048 drives it.

**Acknowledgements.**

| Acknowledgement | When | Pattern | Length |
|---|---|---|---|
| LocalTalk on | the node has its node ID (at boot in DIP mode 2, or when mode 2 is switched on) | the stripes come out of the LocalTalk socket, down from the top as seen from the front: a front runs from row −1.5 to 8.5 in 0.7 s, rows above it at 72% with a crest to 100%; holds; fades out 1.0–1.6 s. All dots. | 1.6 s |
| A Mac heard | an NBP LkUp answered (a Chooser looking), or a frame from a node not heard since boot; at most once every 6 s | an arc of stripes out of the LocalTalk socket, crossing the panel in 0.9 s (100% at the crest, ±0.7 rows), fading out 0.8–1.1 s. All dots. On rev 2026.11 with LocalTalk on both ports (W-1186, 2026-11-23) the arc comes out of the socket that heard it, J2's for port 1 with its own 6 s, J4's for port 2 and for EtherTalk's Macs (`led_grid_blip_at`). | 1.1 s |
| Busy | the test button tapped during a head cleaning or while a stopped job's last sheet finishes; or 3 s after a tap, when AirWriter is still doing something else (looking for printers, an update that hasn't let go) | two orange pulses (hue 30° ±4°, 300 ms each, peak 100%) on the dots around the test button (distance 0.5–1.6) | 0.6 s |
| Saved | settings saved on the web page; for Wi-Fi, just before its restart | a white ring closes into the test button in 0.6 s (100% at the ring), then the dots around the button glow 75% and fade out by 0.9 s. FR4 only: under the mask white turns mint. | 0.9 s |

**The test button.** A tap while anything prints stops it (W-1165), and the panel shows
Cancelled at once:
- the test page: the page stops (the write is aborted and the queue purged, as a Cancel-Job
  does), it ends as cancelled, and W-1041's resync runs before the next job;
- an AirPrint job to any printer: as a Cancel-Job, and its phone or Mac reads it as cancelled
  at the printer (SPEC 3.4);
- a vintage Mac's job to the port's printer: the rest is dropped and the Mac's connection is
  ended, as when the printer gives up (`at_job_stop`), and the job ends cancelled;
- a vintage Mac's job the relay carries to a LaserWriter: the printer's connection is cancelled
  and the Mac's ends with it (`pap_relay_stop`).

What is already in the printer comes out: a laser's sheet once it has started, the few lines in
an ImageWriter's buffer. A tap while that finishes, or during a head cleaning, shows Busy and
does nothing else. During a firmware update (which gives way to it), a cable test, a TashTalk
flash or the board's own questions to the printer, a tap waits up to 3 s for its turn, then shows
Busy. Otherwise a tap tests the cable when the printer is not ready (W-1055) and prints the test
page when it is. Each kind of job takes a tap and its own end under one lock, so a tap as a job
finishes never lands on the next one. A hold is the factory reset (unchanged).

**Held back** (Wells, 2026-10-16), not built: update kept (the trial passed), update refused,
update rolled back, and DIP switch flipped. Their `lg_act_t` values stay, because W-1048 calls
them, and they draw nothing: the state shows.

**Stays dark on purpose**: Get-Printer-Attributes polls (Home Assistant's every 30 s), W-1039's
CTRL-X unstick, W-1041's resync, the bench AEP echo. **Can't be seen on rev A**: a LocalTalk
cable on its own. Nothing is on the bus until a Mac speaks, and "A Mac heard" covers that.

#### The factory reset (W-1045)

The reset uses all dots, mask at 4×, FR4 at the alert cap in its red phases and at the normal
cap for white.

| Action | When | Pattern |
|---|---|---|
| Reset countdown | test button held past a tap (1 s) | a hand sweeps clockwise from 12 o'clock round the test button over 7 s, lighting each dot it passes (soft edge, the newest dots glowing, the rest of the track resting on the glow); orange (hue 38°) through the first half, running to red by the end (`38·(1 − p^1.5)`, ±3° per dot); the lit dots beat 1 Hz rising to 3 Hz |
| Reset cancelled | let go during the countdown | the sweep winds back to 12 o'clock and fades in 0.4 s; the state returns |
| Point of no return, then done | 8 s held: settings erased | FR4 dots flash white and mask dots red (180 ms); the red drains inward into the test button (1 s); two full white beats on the FR4 dots (180 ms each); dark until the button is let go and the board restarts (the boot wave, then Setup) |
| Reset confirmed at boot | after the bootloader's factory reset (button held through power-up) | the same flash, drain and beats once the boot wave ends (2 s), then the state |
| Reset failed | the erase failed | Job failed's red glitch and pulse for 3 s, then the board restarts |

### AirWriter LC's one light (W-1109)

The LC fits one LED of the 37, D26 under the test button, seen bare through a frosted dot in
its clear acrylic top: its colours are true (no FR4, no mask), and it has no position, so
there are no sweeps, ripples or print head. `lg_render_one16` draws the same view and options
as the panel in time and colour alone: the same colours and meanings, the panel's caps and
glow, the alert cap in Needs attention and in a task's red. Wells approved it on 2026-11-14
from previews of every state drawn by the firmware's code; its brightness is tuned on the
first LC.

| | Pattern |
|---|---|
| Booting | round the colour wheel every 4 s (hue `90·t`), in over 0.6 s, easing to 60% between 3 and 4 s, out over 1.3 s once the board settles |
| Setup | blue at 25%, flashing to 100% twice every 2.4 s; once a phone joins, steady at 88% ±12% over 4.2 s |
| Joining Wi-Fi | a blue ping every 0.9 s from a 10% floor |
| Wi-Fi connected | green, cross-fading to Ready between 2.2 and 3.2 s |
| Ready | warm white breathing between 43% and 100% over 7 s; Rainbow status lights: round the wheel every 14 s, the same breath |
| Printer offline | an amber ember (hue 34°) at 15%, swelling to full once every 10 s |
| Printing | the ink (warm, or LocalTalk's stripe for each line) at 12–35%, with a white flick each 1.5 s as the head would pass the button |
| Needs attention | amber (hue 24°) over a 12% floor, two pulses every 2 s, at the alert cap |
| The last job failed | red blinking 200 ms on and off for 1.2 s, then pulsing 33–100% every 2 s |
| Printer back, printer gone | green, or a white glint, at 550 ms (when the panel's wave would reach the button), then the state |
| Page out, cancelled | the ink's bands for 0.5 s, then Ready; the print freezes and fades over 0.6 s |
| Couldn't join | two red 500 ms pulses, then Setup |
| Asleep | the state fades out over 10 s; then one slow white breath every 6 s (Rainbow: a slow hue), the old Mac laptops' sleep light |
| Cable test | two swells as it runs, then green glowing and fading, or two red blinks; with no LocalTalk chip, two red blinks at once |
| Reset | orange running to red, brighter and beating 1 Hz to 3 Hz; done: a white flash, the red draining over 1 s, two white beats, dark |
| Update | pink rising with the download, a lavender shimmer every 0.8 s; checking, a pink pulse; done, green, then dark until the restart |
| TashTalk flash | LocalTalk's four stripes in turn, a white flick each; done, green |
| Acknowledgements | a Mac heard: the four stripes quickly; LocalTalk on: the stripes in turn, blue first and green last, then fading; busy: two orange pulses; saved: white gathering in and fading |

A task wins over the state, and an acknowledgement shows over it except while booting, in Needs
attention or the last job failed, or during the cable test or a moment. The rest of the LC's
chain stays dark. The settings page is named AirWriter LC.

## Architecture

Units and their interfaces. Pure cores stay host-testable in `tools/rip`, as now.

**`printer_state_core`** (rewritten, pure C)
- Inputs are events: `WIFI_SETUP_AP`, `WIFI_JOINING`, `WIFI_UP`, `WIFI_DOWN`, `LINE_READY`,
  `LINE_NOT_READY`, `JOB_START`, `JOB_DONE`, `JOB_FAILED`, `ACTIVITY`, plus
  `ps_set_ap_stations(n)`.
- `ps_update(now_ms)` derives the view and runs every timer lazily: boot length, offline
  debounce, stall attention, failed hold, sleep. A state change counts as activity. The core
  owns time-since-line-change, so `serial_out` no longer decides "blocked".
- Output: `ps_view_t { state; prev; cancelled; join_failed; spin_out; spin_out_ms;
  phone_joined; greeted; asleep; since_ms; asleep_ms }`, the one view the LEDs, IPP and the web
  status all read. `greeted` marks a stretch of Ready entered from Joining, or from Booting after
  `PS_EV_WIFI_FRESH`, which the panel opens with the green Wi-Fi-connected moment. `spin_out` and
  `spin_out_ms` say the boot wave is going out and for how long; `join_failed` that Setup follows a
  failed join of the saved network. `prev` is the display state before this one (Booting at first),
  which the panel's moments key off (W-1049).
- `PS_EV_JOB_CANCELLED` ends a job as `JOB_DONE` does and sets `cancelled`; `JOB_START` clears
  it. Only the panel reads it (Cancelled instead of Page out).
- Booting ends on the core's own clock (W-1049's quiet power-on): the boot wave starts going out at
  the latest of `boot_ms − boot_out_ms` and the moment the board settled, or at
  `boot_cap_ms − boot_out_ms`, whichever is earlier, and Booting ends `boot_out_ms` later.
  `ps_timing_t` gains `boot_cap_ms` (30 000), `boot_out_ms` (1 300), `settle_ready_ms` (1 000) and
  `settle_offline_ms` (10 000), appended to `PS_TIMING_DEFAULT`.
- `PS_EV_WIFI_JOINING` is posted only when there are credentials to try, so Setup after it is a
  failed join (`join_failed`). `PS_EV_WIFI_FRESH` (main, at power-on, when `settings` says Wi-Fi
  was saved before this restart) lets the green open the first Ready.
- `STALL_ABORT` is not the core's to enforce: the serial writer fails a write after that long
  without FIFO progress.

**`serial_out`**
- Reports HSKo edges (`on_line(ready)`, sampled every 100 ms) instead of `on_state(BLOCKED)`.
- `serial_writer` rides out a stall and fails only after `STALL_ABORT` with no FIFO progress
  (new Kconfig `AIRWRITER_STALL_ABORT`, default 600). `AIRWRITER_STALL_TIMEOUT` (30) becomes
  the attention threshold and keeps its name.

**`job_pipe`**: `PUSH_TIMEOUT` and the end-of-job wait both follow `STALL_ABORT` + margin.

**`main`**
- Wi-Fi: backoff reconnect after `WIFI_UP` has been seen; AP station events; posts the
  matching events. The boot-time 60 s join → setup-AP path is unchanged.
- The boot animation runs while Wi-Fi starts, so the two overlap.
- A 100 ms task calls `ps_update`, logs state changes and maps them to IPP.
- `test_page`, DIP changes and IPP job operations post `ACTIVITY`.

**`ipp_server`**
- A callback `on_job_op` for Print-Job, Validate-Job and Create-Job (→ `ACTIVITY`).
- `ipp_server_set_stopped(reason)` stays; `main` maps the attention and offline states to it.

**`led_grid_core`**
- `lg_render(const ps_view_t *, const lg_opts_t *, t_ms, frame)`: one renderer per state,
  materials as above, the boot wave as a one-shot keyed off `since_ms`. `lg_opts_t { gamer }`.
- Gamer mode is DIP7 (`dip_config_t.gamer`; DIP8 stays spare), read live like the other
  switches and handed to the LED task with `led_grid_set_gamer()`.
- **Test patterns do not ship.** The W-1034 rainbow and the boot-animation spike stay on their
  branches; patterns are previewed rendered in chat, not on the device.
- W-1049: `lg_opts_t { gamer; src; task[LG_FAMS]; blip; blip_ms }`. `task` holds one
  `lg_slot_t { act; arg; ms }` per family (reset, firmware, TashTalk, in priority order) and
  `lg_family(act)` says which. `lg_act_over()` and `lg_blip_over()` say when a one-shot is done.
  `src` (`LG_SRC_AIRPRINT`, `LG_SRC_LOCALTALK`) picks Printing's ink. The renderer draws the
  first running task if there is one, else the state with its moment and the acknowledgement.

**`led_grid`** (the ESP glue), all callable from any task:
- `led_grid_action(lg_act_t act, uint16_t arg)` sets that act's family slot. The same act again
  updates `arg` and keeps its clock (firmware progress); a different act restarts it.
- `led_grid_blip(lg_blip_t b)` shows an acknowledgement from now.
- `led_grid_set_source(lg_src_t s)`: whose job the next Printing is; set before `JOB_START`.

**`localtalk`**: `localtalk_cfg_t.on_event(lt_event_t)`, called on the LocalTalk task:
`LT_EV_ONLINE` (the node ID is ours), `LT_EV_LOOKUP` (an NBP LkUp answered: `st.replies` went
up), `LT_EV_NEW_NODE` (a node's first non-ENQ frame since boot: its `heard` bit was set). Raised
in `localtalk.c` by comparing the node's counters after each frame and tick; `lt_node` itself
does not change. `main` turns LOOKUP and NEW_NODE into one "A Mac heard" at most every 6 s (and
`ACTIVITY`), and ONLINE into "LocalTalk on".

**`webui`** calls `led_grid` directly (it `REQUIRES led_grid`): saving settings or Wi-Fi shows
Saved. `POST /update` is W-1048's: it moves into `fw_update.c` and drives the firmware task
there, so W-1049 leaves it alone and its firmware patterns are checked on the bench once both
branches are in.

**`main`** (W-1049): sets the source at each job's begin (`doc_begin`, `lt_print_begin`, the
test page); posts `JOB_CANCELLED` for a cancelled IPP job or test page; runs the test button as
above (tap: print, cancel or Busy); wraps the TashTalk flash in `PIC_FLASHING` then `PIC_OK` or
`PIC_FAILED`; maps the LocalTalk events.

**Web status JSON**: `"ps"` takes the new names (`booting`, `setup`, `joining`, `attention`,
`failed`, `printing`, `offline`, `ready`) plus `"asleep": bool`; the human `"state"` strings
follow ("Needs attention", "Printer offline", …). The web page's labels update to match.

## Testing

Host (`tools/rip`, `make test`):
- `test_printer_state`: every transition in the table, each timer edge (2.9 s vs 3.1 s offline
  debounce, 29 s vs 31 s attention, the 60 s failed hold, the 300 s sleep), priority between
  overlapping states, activity resetting sleep, and a job surviving a stall and resuming.
- `test_led_grid`: per state — the cap holds; FR4-only states leave mask dots dark; the boot wave
  ends dark at 3.0 s; asleep lights at most three FR4 dots, three mid-breath, never one twice at once.
- `test_led_grid`, W-1049: for every moment, task and acknowledgement — caps hold (alert cap
  only in red phases), no frame draws more than the boot wave's heaviest, FR4-only patterns leave
  mask dots dark, and each one ends on time with the state's own frame after it. Task priority
  (a reset hold covers an update, which shows again after the cancel; firmware covers
  TashTalk). Acknowledgements are dropped during a task and in Booting, Needs attention and
  Job failed. LocalTalk ink differs from AirPrint ink. Firmware progress lights more as it rises.
  The held-back acts draw the state.
- `test_printer_state`, W-1049: `prev` across transitions; `cancelled` set by `JOB_CANCELLED`
  and cleared by `JOB_START`. The power-on paths: a quiet boot (Wi-Fi and a ready printer) goes
  Booting → Ready with nothing between and no green; no printer goes Booting → Printer offline;
  no credentials goes to Setup at 3.0 s; a failed join goes to Setup with `join_failed`; no Wi-Fi
  by the cap goes to Joining at 30 s; the green opens the first Ready only after
  `PS_EV_WIFI_FRESH`; a fast boot still ends at 3.0 s exactly.
- `test_led_grid`, W-1049: the boot wave waiting past 3 s stays lit at no more than its heaviest
  frame, and goes dark `boot_out_ms` after it starts going out.
- `test_serial_writer`: a write rides out a stall and succeeds when the line returns; fails only
  past the stall limit.
- `make regress`: both `stream.bin` regressions unchanged (the raster path is untouched).

On board 1:
- Power-on shows the boot wave, then Joining, then Ready (swell). Pull the printer cable → Printer
  offline within ~3 s; reconnect → Ready.
- Deselect the printer mid-job → Needs attention after 30 s; reselect → the job resumes and the
  page prints complete. Note what iOS shows during the pause, and whether its upload survives.
- Router Wi-Fi off for 1 minute → Joining; back on → Ready, with no setup AP.
- Leave idle 5 minutes → two or three dots breathing, a new dot every 2 s; a print or the test button wakes it.
- W-1049, each by eye: printer cable out and in (gone, back); a job to the end (page out); the
  test button tapped twice (cancelled) and during a phone job (Busy); a LocalTalk job (stripes);
  DIP mode 2 on (LocalTalk on) and the Chooser open on the Mac (A Mac heard); a TashTalk flash;
  an OTA once W-1048 is in (pink fill, verified, restart); settings saved; Wi-Fi credentials
  for a network that isn't there (could not join, then Setup).

## Out of scope

- Per-hue colour correction for mask dots (tried in the spike, dropped).
- A rev B HSKo voltage sense to tell off from deselected.
- Spooling the printer stream in PSRAM (the fallback if iOS will not hold a paused upload).
- The case and light-guide lattice, which will change the panel's look; the patterns get a
  re-tune when it exists.
