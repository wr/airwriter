# Settings page redesign (W-1079)

`W-1079 Settings page: organise by port, like macOS System Settings`. Mockups: the agreed one
is mockup 4 plus Wells's 2026-10-20 notes below; the first is kept for comparison.

## Why

The page was built as the printer's own front panel (W-1072): engraved keys with their
legends above them, everything on tractor paper, one italic condensed face. That worked with
two settings. With AirPrint, four AppleTalk links, updates and recovery it became a wall of
technical text that is hard to scan and, in that italic, hard to read.

## What it is now

A settings app on the macOS 27 pattern: a sidebar docked to the window's edges, a pane per
item, plain language, progressive disclosure, rows that repeat one shape so the eye learns
them once.

The sidebar is organised by what is on the outside of the box and what it does over Wi-Fi:

| Pane | Holds |
|---|---|
| **Printer** | Status (connected, ready or what's wrong, printing), ribbon; model, then name (blank means the model's name); halftone with its printed sample; Test Cable…, Print Test Page |
| **AirPrint** | On/off; the printer's IPP address with Copy; help link |
| **AppleTalk** | One card per way in: AppleTalk Port, Networked Macs, Basilisk II, Infinite Mac; "SheepShaver and Mini vMac are not supported. Learn More…"; help link |
| **Wi-Fi** | The network, connected, lock and signal glyphs, Change…; IP address; host name |
| **About** | The printer icon and name; version, up to date, Check Now, update automatically, install from a file; on for, last started; Erase All Settings…, Restart; DIP switches; links out; the Wells Workshop mark |

Each setting has one home. Power and Software Update are not panes: there is nothing to set
on power, and updates are about the box, so both live in About.

Each sidebar row shows its pane's state (Ready, On, 2 Macs, the network's name, Up to date),
so the whole box can be read without opening anything.

### Rows

- A pane opens with a hero: its icon, its name in Apple Garamond, one sentence and Learn
  More… (the wiki). Nothing else explains; a row says what it is by its label.
- Rows are label left, value or control right, in rounded groups.
- Status is a lamp: a short lit bar, like the ImageWriter's and the Snow White panel lights,
  green for fine, amber for attention, red for failed, unlit for off.
- AirPrint and AppleTalk end with a round help button to the wiki's troubleshooting page.
- On a big screen the page sits in a window on a darker desk; on a phone it fills the screen.
- The cable test shows the cover's port edge (serial, appletalk, power) with a cable from one
  port to the other: a pulse runs along it while it tests, then it turns green or red.
- The DIP switches are drawn as the part on the board: a red body, white sliders, white
  numbers. Each row names what a switch does, then its setting.

### AppleTalk cards

Wells's layout, from macOS's Wi-Fi network row:

```
[icon] Interface                          (switch)
       Short description            [Set Up…]
--------------------------------------------------
1 Mac connected
[mac] Name or address                 detail
```

- AppleTalk Port: mini-DIN 8 icon. Networked Macs (not "Ethernet": AirWriter has none):
  Ethernet socket icon. Basilisk II: its own icon. Infinite Mac: its rainbow infinity.
- Basilisk II and Infinite Mac have Set Up… sheets with the steps. Infinite Mac's sheet holds
  the zone name (New Name, Copy), the timeout (30 minutes, 1 hour, 12 hours, 24 hours, No
  timeout; SPEC §3.13), a line on installing the printer's driver, and **Enable and Open Infinite
  Mac**, which saves the sheet, turns the switch on and opens the zone in a new tab (**Open
  Infinite Mac** once it is on).
- Infinite Mac is off until someone turns it on. Its zone name is made up (adjective, noun,
  four digits) until someone types their own: anyone who opens Infinite Mac with the name can
  print, and Infinite Mac lists no zones, so the name is the only lock. Infinite Mac itself has
  no default; its zone field starts blank.
- "Connected" means heard from in the last 10 minutes. AppleTalk has no connection to watch,
  and an idle Mac says little, so a Mac drops off the list after a quiet spell and comes back
  when it prints or opens the Chooser.

### Look

Platinum neutrals like the ImageWriter's case, with the Platinum theme's dark gray as the
accent (links carry an underline since they are no longer blue). Upright system type for
everything people read; Apple Garamond Light, the face on the printer's badge, for pane titles
and the name. Icon tiles in the colour ribbon's inks and the colours the printer mixes from
them; red is left for failures, as on the panel, and Wi-Fi and updates keep the panel's sky
blue and pink. Each colour theme's buttons, menus and checkbox carry a hint of the system its
Mac ran (the 2026-12-15 amendment). The halftone sample stays on tractor
paper, one screen pixel per printer dot, with its sprocket holes. Light and dark.

## What the firmware gives the page

Existing routes stay as they were; W-1079 adds:

- `/api/status`: `pmodel`, `pname`, `phost` (what the page last saved; a name or host name
  reaches mDNS and the Chooser only after a restart, so the page says so, and offers Restart…
  beside a host name; W-1276), `airprint`,
  `lt_port` (1 on, 0 off, -1 not set: DIP switches 1-2 decide, mode 2 on), `lt` (the port's
  node running and not quiet), `dip` (switches 1-8 as "0"/"1", "" before the first read).
  W-1081 adds `lt_chip`: "ok", "no_chip", "no_tashtalk", "silent" (U7's ID could not be read)
  or "unknown", what U7 said when last asked (at boot, at a node start, after a flash).
  User strings in it (network, printer and job names) are now escaped.
- `POST /api/general` takes `model`, `name` (present and empty: back to the model's name),
  `airprint` and `localtalk` (true/false) beside `host`, `queue`, `dither`, `gain`. The model
  and name are stored apart (NVS `model`, `name`); `queue` keeps the name in effect for older
  firmware. A board from before reads a stored queue that is one of the three models as that
  model, and anything else as a name on an ImageWriter II.
- `POST /api/restart` (lets a printing page finish first), `/api/erase` (as holding the test
  button 8 s), `/api/test` (the test page; 409 while the printer is busy).
- `/api/status` `ap` is the board's own network, `AirWriter-xxxx`, for the erase sheet; in setup
  mode `ssid` is the network it could not join ("" when none was set), which the page shows
  as "Couldn't join" in red. Host names and the printer's URI are escaped like the rest.
- `GET /api/scan` escapes network names (a quote in one used to spoil the list) and answers
  503 when the radio cannot scan. `POST /api/wifi` with no password keeps the stored one only
  for the same network: for any other it means an open one (IDF will not find an open network
  while holding a WPA2 password). `POST /api/general` refuses a host name that is not letters,
  digits and dashes, and every saved string is cut on a character, not mid-emoji.
- `GET /api/lt` and each `/api/et` link gain `macs`: the nodes heard in the last 10 minutes,
  newest first. The cable's carry their node; an EtherTalk link's carry their address and MAC,
  and a Basilisk II peer's its computer's IP (its MAC is `B2` and that IP). Each carries
  `name` too once the Mac has given one: the board asks every node it hears for
  `=:Workstation@*` (System 7 registers the Sharing Setup name so), and the page shows the
  name with the address beside the time.

**AirPrint off** takes `_ipp` (with `_universal`) and `_printer` out of Bonjour, keeps `_http`
for the page, and answers Print-Job and Validate-Job with not-accepting-jobs; on puts them
back under the same printer-uuid. Live, no restart.

**The AppleTalk port's switch** replaces DIP switches 1-2 once used: the node cannot stop once
started (it keeps UART2 and its task), so off is quiet, with TashTalk answering for no node,
frames dropped and a job cut short, and on acquires a node again. Until the switch is used, DIP
mode 2 starts the port as before.

### Empty, error and edge states

Each was looked at in `tools/webui/preview.py` at desktop and phone width, light and dark:

- Printer offline reads "Offline" (W-1116, 2026-10-31: a status name alone, for every printer;
  what to check is the wiki's Offline row; off, unplugged and deselected look the same to the
  board); Print Test Page then says so instead of sending a page. In setup mode the
  printer's line comes from the printer, not the setup.
- The page notices when the board stops answering (two polls, 8 s): a note, "AirWriter isn't
  answering. Trying again…", over what it last heard, at the top on a big screen and the foot
  on a phone.
- After Join, Restart or an install, the wait sheet keeps listening; after 90 s it says what to
  do and offers Reload. Joining from setup mode says up front where the board will be.
- A weak signal lights the Wi-Fi lamp amber. On a phone the network row leads with the network
  name, as macOS's list does, and a long name is cut with an ellipsis everywhere.
- The network list says "No networks found" and tells a failed scan from no answer; Join waits
  for a password on a locked network other than the current one.
- Infinite Mac's relay error is "Can't reach infinitemac.org. Trying again.", the detail in its
  tooltip. Its status line shows the zone name in a chip (mono, the field's border, a clipboard
  glyph) that copies it on a click, "Copied" beside it for a moment, or "Selected" where plain
  http gives the page no clipboard. An update that failed shows its error even with a newer version waiting. Unread DIP
  switches hide their group. A build signed with another key shows auto-update off.

## Not in this change

- Mac names from NBP. AirWriter shows each Mac's AppleTalk address; System 7 and later should
  answer a lookup of `=:Workstation@*` with the Macintosh name, which needs a bench check.
- The captive setup page keeps its own short form.

## Amendments

- **2026-12-15, a hint of each Mac's system, and the tab's icon** (Wells). Each colour theme's
  controls nod to the software of its day, kept to about a tenth so the page stays flat and
  airy. This replaces W-1198's rule that no theme changes a control's shape. Shapes are drawn
  from screenshots of System 7.0 and Mac OS 9.0 and from Mac OS X's early Aqua, and Platinum's
  lamps from a photo of a Performa 630CD.
  - **Platinum, Mac OS 9:** flat gray buttons, menus and checkbox with a lit top left and a
    shaded foot. The main button has the double ring in place of a dark fill. Its lamps are the
    Performa's power light, a square window of smoked plastic set into the case; the photo has
    it off, so how it lights is a guess.
  - **Snow White, System 7:** a pen line around a plain face, a thick ring with a gap around the
    main button, square fields, a square menu with a hard shadow, and an X in the checkbox.
    **Brittle and Yellow** is the same with the ink gone brown. Both keep the lit-bar lamps.
  - **Bondi, Aqua:** pill buttons with a faint sheen, aqua for what is on or chosen (the
    main button, switches, the checkbox, the sidebar's selection), double arrows on menus, and
    round gel beads for lamps.
  - In all but Bondi a press goes dark at once and the button stays put; System 7 and Mac OS 9 had
    no lift to travel. Erase and Remove stay red in every theme, ringed as the main button is.
    Switches stay switches: none of these systems had one.
  - Tried and dropped: the whole Aqua look in Bondi (striped, glossy, its checkboxes in place of
    switches), and flush keys like the Performa's own for Platinum.
  - **The tab's icon** is a printer's own icon with its lamp as a dot in the corner, where every
    tab had the ImageWriter's. The printer is the one that's open, else the most urgent, else
    the first that's on, else the first, a shared one ahead of one that isn't; the dot is gray
    when AirWriter can't be reached or wants the password. With
    no printer it is the Printers tile. Since a tab's dot shows while the page is hidden, a
    hidden page asks every 30 s, where it used to stop asking.
  - Where the system forces its own colours on the page (Windows' contrast themes), every theme
    has the browser's own checkbox, since the themes' boxes are drawn with backgrounds.

- **2026-12-24, Computers** (SPEC §3.23, `W-1299 Settings page: a Computers section that lists the
  vintage computers AirWriter hears, with a picture of each`). Older firmware sends no list, and
  the pane stays hidden without one. See the `computers` states in the preview: `computers`
  has every kind of row, `computers-heard` the list before any computer has answered a check.
  - A pane under Printers, laid out as Printers is: a row per computer with its picture, name,
    model and link, and how long ago it was last active. Rows stay until **Remove Computer…**.
    A green light while a computer answers the board's checks, gray once it stops. One that has
    never answered has no light, and nothing on the page says it is off or disconnected.
  - An empty list has a row for each way in: **Connecting via LocalTalk port** (AppleTalk port on
    rev A) and **Connecting via serial port**, each with what to do. The serial row shows only
    when the board sends `"serial":true` beside `computers`, which waits on W-1241.
  - A name the computer gave can't be changed, nor an Apple IIGS's or an emulator's model. A Mac's
    picture is chosen from the model it gives when asked, and the person can pick another. Whatever
    a computer didn't give, the person sets on its page: one on a serial cable (W-1241) gives
    neither.
  - Printer Sharing's cards have how many computers the list has for each link, as a link to
    Computers; the names move there, and the sidebar's count with them.
  - The Macs' pictures are Apple's own, as the printers' are: compact (without its smile),
    all-in-one, desktop, tower and PowerBook, from Apple's system software (`tools/icon/mkicons.py`
    names each file). The IIe, IIc and IIGS are drawn, since Apple's own don't match: from the
    front, from photos, with few details, Apple's shading and a pale green screen where a Mac's is
    lavender. The IIe is beige, its monitor and a drive unit as wide stacked on the keyboard wedge.
    The IIc is the smallest icon, a little monitor held clear of a thin slab. The IIGS has a
    monitor slightly wider than its tall box, and the box's chin. The Lisa is
    drawn too, beige, with a Mac's lavender screen, and so is the unknown computer. A Mac goes by
    the shape of its case. Basilisk II and Infinite Mac show their own logos.

- **2026-12-23, Print Jobs** (SPEC §3.22). A pane of its own under Printers (`/jobs`): the job
  printing, with **Cancel**, then **Recent**, with **Clear** under it. Each row has a plain page
  icon and no light, since a row is a document and not a printer; the printer is in the small
  line ("Mac (anna) to ImageWriter II · 2 pages"). The heading reads Paused, with the reason in
  the row, while the printer needs something. Hovering over "11 min ago" shows the date. No
  Print Again and no queue. The line under each pane's title is gone from Printers, Printer
  Sharing and Wi-Fi, and the Learn More… links with it; About keeps the wiki links.

- **2026-12-14, a lighter page** (from a review of the page for what could be simpler). The
  board stores the page gzipped (`webui_page.html.gz`, 86 KB of 207) and sends it with an ETag,
  so a reload of the same build is a 304 with no body. The sidebar shows the name alone; the
  panel's picture beside it is gone, and with it the page's `/api/panel` asks, most of its
  requests. The page asks the board one thing every 4 s, every 1.5 s while an update runs (and,
  since 2026-12-15, every 30 s while it is hidden): `/api/state`, the status, printers, LocalTalk, EtherTalk and update in one reply, in place of
  four timers; two with no answer still show the note. A printer's **Print Test Page** sits
  under its Status box, and the keys under the sample end with **Remove Printer…**. About runs
  software, Password (with **Sign Out** beside **Change…**), Appearance, Rainbow status lights,
  statistics, On for and the log, the links out, then **Erase All Settings…** and
  **Restart…** at the foot. Printer Sharing loses its round help button, which went to
  Troubleshooting; Learn More… in the hero stays, and About keeps its Troubleshooting row.

- **2026-12-12, Printer Sharing** (`W-1278 Settings page: one Printer Sharing pane for AirPrint
  and AppleTalk`). AirPrint and AppleTalk are one pane, **Printer Sharing** (`/sharing`), at
  Wells's ask: every way in is a card with its switch, AirPrint first ("Phones and computers,
  with nothing to install."), then AppleTalk's LocalTalk, EtherTalk and Infinite Mac. The
  AirPrint card has no body. One hero ("Print from your phones and computers over AirPrint, and
  from vintage Macs over AppleTalk.", Learn More… to Setup), one help button. The sidebar row
  shows the Macs AppleTalk can see, else On while anything shares, else Off. The pane's icon is
  its own, not AirPrint's (Wells): a pedestrian-crossing sign, the walker cut out of a
  round-cornered diamond as in macOS's Sharing (`g-share`), drawn 1.25 times the other glyphs
  so the sign fills its tile as macOS's does, on the yellow ink, which no other tile used, as
  the road sign is. Each shared printer's AirPrint address left the pane for the printer's own
  page: an **Address** row under Share over AirPrint, the `ipp://` address small under its
  label, with **Copy**. It shows while the printer is shared, which is when the board gives
  one. `/airprint` and `/appletalk` still load the page and open Printer Sharing, so a saved
  link works.

- **2026-12-12, Restart… beside a new host name** (`W-1276 Settings page: restart from the Wi-Fi
  pane after saving a new host name`). A saved host name waits for a restart, and the Wi-Fi pane
  said so with nowhere to do it but About. While `phost` differs from the name in use, the pane
  shows "Saved. Restart AirWriter to use the new host name." and a **Restart…** key under it,
  which opens About's own Restart sheet; both go once the new name answers. The old name stops
  answering at the restart, so a page opened at the old `.local` name waits at the new one and
  opens there. It can only learn that the new name answers, not read what it says, since that is
  another origin. A page opened at an IP address waits there, as before. Asked by Wells on
  board 1.

- **2026-12-04, a sample for every printer** (`W-1245 Settings page: every printer shows a
  halftone sample, and the sample is the test page's picture`). The sample was drawn for
  ImageWriters only, for no reason but that it was built for the ImageWriter II. A StyleWriter
  and a LaserWriter now have one too, a plain sheet with no sprocket holes, one screen pixel a
  dot at 360 or 300 dots an inch, through the curves and screens the board uses for that
  printer, Apple's included, and in a StyleWriter's four inks with a color cartridge in. On
  every printer the picture is the test page's four balls on a checkered floor, traced in the
  browser as the host traces it for the board (`tp_scene.c`), in place of one ball and a ramp:
  Wells asked for the test page's picture, then for it smaller, so it sits at the left, 42% of
  the sheet's width, with the halftone's name and description beside it. The test page prints
  its pictures in black on every printer; the sample is in color when the printer prints color.
  The line about the printer's dots is left off where it does not fit, and the 300's crisp text
  and lines are not in the sample.

- **2026-11-29, a checkbox** (`W-1161 Anonymous printer statistics: counts from each AirWriter,
  and a public page`; SPEC §3.21). **Share anonymous statistics** is the page's first checkbox,
  where its other settings are switches: Wells asked for a checkbox, and for as little on the
  page as would do. One style (`.chk`): a key-style box, the accent when checked, a label and
  one small line under it. It is in two places and nowhere else. On setup's Wi-Fi step, between
  the title and the buttons, with "Printer models and page counts, with nothing that identifies
  you." and no link, since the setup network has no internet; **Continue** from the Printers
  step now shows this step bare, and **Choose a Network…** opens the sheet, where before the
  sheet opened over it at once. In About, under Rainbow status lights, with "Printer models and
  page counts." and **Learn More…** to airwriter.wells.ee/stats. Chosen from mocks of the Wi-Fi
  step and the network sheet; "You’re All Set" can’t hold it, because the board is leaving its
  setup network as that step shows.

- **2026-11-25, colour themes** (`W-1198 Settings page: colour themes, with Platinum as its own
  look`; SPEC §3.19). The page comes in four cases, picked from four tiles under **Appearance**
  on About, above Rainbow status lights. Each tile is a small window in that theme's sidebar,
  pane and card colours (Wells chose tiles over a pop-up menu and over round swatches).
  **Platinum** is the page's own look and what a board shows with nothing chosen: the
  ImageWriter II's cool, neutral gray, lighter than the warm gray it replaces, which is gone.
  **Snow White** is the IIc's cream, **Brittle and Yellow** that plastic after thirty years by a
  window, **Bondi** the first iMac. Each has a dark version that follows the device.
  Each theme is a palette plus one piece of the case, drawn from photos of the machines and
  kept off the content: a Performa's dot speaker grille at the foot of Platinum's sidebar; the
  IIc's groove vents there for Snow White and for the yellowed theme, which also yellows the
  sidebar more than the rest and has a hairline crack in the window's corner; for Bondi a Bondi
  blue gradient behind the window, the front bezel's faint stripes on the sidebar and a frosted
  selection. The themes are cases first: their controls carry only a hint of each Mac's system
  (2026-12-15, above). Tried and dropped: Mac OS 8 window chrome for Platinum, grooves around
  the window, a sticker's ghost on the yellowed sidebar, and the iMac port panel's ripple
  pattern.
  The choice is the board's, so every browser shows the same one; the browser keeps the last
  theme it was told, so a reload starts in it.

- **2026-11-16, no DIP switches on any board** (`W-1162 Remove the DIP switch code: rev A boards ignore S1, the page's switches decide`; SPEC §3.19). About loses its DIP
  Switches group, and `/api/status` its `dip`. Rainbow status lights, a switch on About, shows
  on every board. The AppleTalk port's switch alone decides: `lt_port` is 1 or 0, never -1, and
  a board that never used the switch reads it as on.

- **2026-11-16, Report a Problem… and printers not yet confirmed** (`W-1154 Settings page: Report
  a Problem on every printer, and a line for printers not yet confirmed`; SPEC §3.15). Every
  printer's detail gains **Report a Problem…**, a key beside Test Cable… and Print Test Page
  (Wells chose it over a row of its own). It opens a sheet: "Report a problem with the Color
  StyleWriter 2500" / "Download the log, then attach it to your report on GitHub." / **Cancel**,
  **Download Log**, **Open Report…**. Open Report… opens a new GitHub issue titled with the
  printer's model, with blanks for what happened, what you expected and what you printed from,
  then the printer, connection, firmware and board, and "Log: drag airwriter-xxxx-log.txt here."
  The issue uses the model, never the name the owner gave the printer, so nothing personal is
  posted. The page still makes no request of its own: GitHub takes no file by address, so the
  person attaches the log. A printer the wiki's Supported Printers page marks **Yes\*** shows one
  quiet line under Status, with the info mark: "Expected to work, but not yet confirmed on this
  model." No keys and no question: `docs/voice-and-tone.md` principle 4 has it as its one
  settings-page exception. The models confirmed are a list in `app.js`, kept to the wiki.

  How it got here, for whoever picks it up: the first ask was a box for starred printers asking
  for bug reports, then a yes/no question ("Does your Color StyleWriter 2500 print?") with a
  report either way. Wells dropped the "yes" report: nobody opens a GitHub issue to say a
  printer works, and a page that sends nothing can't collect it any other way. Confirmations
  moved to `W-1161 Opt-in printer statistics: a public printers leaderboard, and stars that come
  off by themselves`, where the board itself reports what printed, if its owner switches that on.
  Problems need a log on any printer, so the report went to every printer's page and the starred
  box shrank to a line. Wells approved it on board 1.

- **2026-11-23, EtherTalk, with Basilisk II's Macs in it** (`W-1189 Settings page: call
  Networked Macs EtherTalk, with Basilisk II's Macs in it`; SPEC §3.13). AppleTalk has three
  cards: AppleTalk Port, EtherTalk, Infinite Mac. "Networked Macs" read as any Mac, and modern
  Macs print over AirPrint; EtherTalk is Apple's name for what a vintage Mac speaks on a network,
  the pair to LocalTalk, and a modern Mac never uses it. (This design ruled out "Ethernet"
  because AirWriter has none; EtherTalk names the Mac's side.) The EtherTalk card holds the
  Wi-Fi link and Basilisk II's tunnel: one switch sets `radio` and `tunnel` together, and is on
  while either is (a board set before may have one off). Its list is both links' Macs, newest
  first. An emulated Mac, Basilisk II's here and Infinite Mac's in its own card, shows as a
  compact Mac on a modern screen (`g-emac`), a real one as the compact Mac; Wells chose it over a
  Mac in a window and an outlined Mac. Basilisk II's own icon is a smudge at 16 px.
  Basilisk II's card, its icon and its Set Up… sheet are gone: its two Ports settings are on the
  wiki's Vintage Macs (LocalTalk) page. Infinite Mac keeps its own card and switch because it
  reaches out to the internet. A printer heard over the tunnel is still "Basilisk II" in
  Printers. Wells approved it on board 1.
