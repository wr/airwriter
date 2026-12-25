# Statistics

2026-11-29. `W-1161 Anonymous printer statistics: counts from each AirWriter, and a public page`
(until this design, "Opt-in printer statistics: a public printers leaderboard, and stars that
come off by themselves"). The issue's shape of 2026-11-15 stands except where Wells
changed it on 2026-11-29: on by default with a checkbox in setup, published on a page like
Mojito's instead of the wiki, and as little in the firmware as will do it (a checkbox, no page of
its own). Stars coming off by themselves are left out of this design (Wells: skip). Lines marked "my call" are technical choices Wells hasn't seen.

**Amended 2026-12-11** by `W-1090 AirPrint to ImageWriters with the LocalTalk Option Card`: an
ImageWriter on its LocalTalk card is reported as "ImageWriter II" on AppleTalk, published from
the Worker's `APPLETALK_IMAGEWRITERS`, and the page's Printers rows are one per model across
connections, as "How it connects isn't shown" below always meant (SPEC §3.21).

**Amended 2026-12-24**: versions are counted on an AirWriter's first report of each UTC day, not
of the month, so an update shows the next day instead of the next month. The page's Version bars
are the last full UTC day with a report in the past 30; an AirWriter that sent none that day
isn't in them. Boards never change and stay monthly.

## What changes, in one paragraph

Every AirWriter counts what it prints: pages and jobs for each printer model, and how jobs that
failed ended. Once a day, when idle, it sends those counts to a small server Wells runs, with
its firmware version and board. Nothing in what it sends says which AirWriter it came from. A
public page at airwriter.wells.ee/stats shows the totals: which printers are in use, on how many
AirWriters, and how many pages they have printed. Sharing is on from the start. Setup has a
checkbox for it before AirWriter joins Wi-Fi, and About has the same one afterwards.

## Why

A settings page that sends nothing can't say a printer works, and nobody opens a GitHub issue
to say so (`W-1154 Settings page: ask owners of not-yet-confirmed printers to report bugs, with
diagnostics`). Ten of the fourteen printers AirWriter lists have never printed in front of
Wells. The board knows when a page prints, so it can say so itself. The same counts make a page
worth visiting (which vintage printers are still printing, and how much), and tell Wells
privately which models fail and how.

## Goals, non-goals, anti-goals

- **Goals.** A public page of real numbers. For Wells, failures by model and reason. Nothing
  sent that names a person, a printer, a network or a place, and no way for the server to tell
  two AirWriters apart. A checkbox the person sees before anything is sent, and can change at
  any time. As little firmware as does it: counters, one small post, one setting.
- **Non-goals.** Stars that come off by themselves (left out by Wells; the page's counts are
  there when that is picked up). Crash reports or the log. Anything about what was printed.
  Boards already set up: three exist, two of them Wells's, so an updated board is simply on.
  A count of unique people. A view on the settings page of what will be sent (Wells: no detail
  page; the public page and the code say what is shared).
- **Anti-goals**, which would make this a failure even if it builds:
  - a print job delayed, slowed or failed because statistics were being sent
  - a name somebody typed or chose (a printer's, a network's, the host name), an address, a
    serial or anything from the log leaving the board
  - a board that behaves any differently when the server is down or gone for good
  - the settings page itself making a request off the board (the rule stands: this is the
    board's own connection, like the update check)
  - a public number that misleads, a failure rate above all
  - a dev build, a bench board or a fork's build counted as an AirWriter in use

## Approaches considered

| | Approach | Verdict |
|---|---|---|
| Default | On, a checkbox in setup and in About | **Chosen** by Wells |
| | Off until turned on | Rejected by Wells: too few boards would ever report |
| Counting AirWriters | No identifier: the board sends the day of its last report and the server derives "first ever, first this week, first this month" from it | **Chosen** (my call) |
| | A random ID made on the board | Rejected: on by default, an ID that follows a board is the one thing worth not having. Mojito gets exact weekly and monthly counts without one |
| Where it goes | A Cloudflare Worker with a D1 database, as Mojito's `stats-worker` | **Chosen** by Wells |
| Where it's published | A page on airwriter.wells.ee that fetches one JSON file from the Worker, as mojito.wells.ee/stats | **Chosen** by Wells |
| | The wiki | Rejected by Wells |
| Where the checkbox is in setup | On the Wi-Fi step, under its title | **Chosen** by Wells, from mocks |
| | In the network sheet, under the password | Rejected by Wells |
| | On "You're All Set", as the issue said | Not possible: that step shows as the board leaves its setup network, so a change there can't be saved |
| When it sends | 10 minutes after joining Wi-Fi if idle, then every 24 hours | **Chosen** (my call): the update check's timing and rules |
| | A fixed time of day | Rejected: the board has no clock |

## How it works

### What is sent

One JSON body, under 2 KB, `POST https://stats.airwriter.wells.ee/ingest`:

```json
{"v":1, "fw":"v0.6.0", "board":"rev-a", "last":20421,
 "printers":[
  {"model":"ImageWriter II", "conn":"port", "first":true,
   "pages":12, "done":5, "canceled":1,
   "failed":{"paper":1}}
 ]}
```

- `fw`: the release version. `board`: `rev-a`, `2026.11` or `2026.11-lc`.
- `last`: the server's day number from this board's last accepted report, 0 if it has never
  sent one. The server answers each report with today's number and the board keeps it. It is
  how the server counts AirWriters without telling them apart (below).
- `printers`: one entry per model and connection that has anything to count since the last
  accepted report, at most 6. `model` is the board's own name for a port printer (the thirteen
  in `printers_core.h`) or an AppleTalk printer's product name as the printer gives it, cut to
  32 printable characters. `conn` is `port` or `appletalk`. Two printers of one model on one
  connection are one entry.
- `first`: this board has never before reported a printed page on this model.
- `pages`, `done`, `canceled`: pages printed, jobs finished, jobs the person canceled. Test
  pages count. A vintage Mac's job counts as a job with no pages: its driver makes the pages
  and the board doesn't see them.
- `failed`: jobs that ended on a fault, by the printer's status when the job ended, as
  the board already has it (`PR_FAULT_*`): out of paper, a jam, the cartridge, a cover open,
  offline or switched off, the sender gone before the end, anything else `error`. Only the
  reasons that happened are listed. No new fault codes are added to the job paths for this.

Never sent: a printer's name, the host name, the network's name, any address, the serial, the
password, anything from the log, a time, or anything about a document. The body is built only
from the model tables and the counters, and a host test fails if a printer record's name can
reach it, as the log's test does for log lines.

A report with no printers still goes, once a day, so an AirWriter that is on but not printing
counts as in use.

### Counting AirWriters without an ID

The server keeps only per-day totals. From `last` and today's day number it adds one to:

- `new` when `last` is 0
- `weekly` when `last` falls in an earlier UTC week than today, `monthly` likewise
- `active` when `last` is not today

So a week's `weekly` sum is the exact number of AirWriters that reported that week, and
`new` summed over all time is the number that have ever reported, with no row per board. A
board switched off and on five times in a day reports five times and counts once. `first` works
the same way per model: the server adds it to that model's `boards`, the number of AirWriters
that have printed on it. The board remembers which models it has reported as first, in a
list beside the counters (built so: a bit on each printer's saved record would have changed the
printer list's stored form, and two records of one model would have counted twice). Erasing all settings forgets both, so a board erased and set up again counts as new once more. That is
accepted.

### On the board

- **Counters** change only when a job ends, on the job paths' existing end points, and are
  saved to NVS (`stats` namespace) within 30 seconds while no job is on, never during one, as
  the log leaves flash alone. Each saturates at 65535.
- **Sending** runs on the update check's task and timer, with no task of its own, and by its
  rules (SPEC §3.12): 10 minutes after
  the first Wi-Fi join, then every 24 hours of uptime; only when the board has had no job for
  10 minutes; never in setup mode; never while an update is being checked or installed, so two
  TLS connections never share the internal RAM (`W-1094 Internal RAM nearly runs out during
  AirPrint jobs`). TLS as the update check does it (`esp_http_client`, the certificate bundle),
  a 10 second timeout, the body in a static buffer.
- **A 2xx** subtracts what was sent from the counters and stores the answer's day number. Jobs
  that ended during the send stay counted for next time.
- **Anything else** changes nothing: the counters keep adding up, and the next try is in an
  hour, then daily. Nothing shows on the panel or the page. The log gets one line either way
  (`stats: sent`, `stats: not sent, <why>`).
- **A job that arrives during a send** prints at once. The send takes no lock a job waits on.
- **Only release builds signed with the release key send.** A dev build, a build with a bench
  option on, or a fork's build counts locally and never sends. `CONFIG_AIRWRITER_STATS_URL`
  points a bench build at a local Worker.
- **Unchecked** stops both the counting and the sending and clears the counters. Checked again
  starts from zero, but not as a new AirWriter: the day of the last report is kept.

### The checkbox

**Share anonymous statistics**, checked unless the person unchecks it; `airwriter`/`stats` in
NVS, `{"stats":false}` on `/api/general`, `stats` in `/api/status`. Erasing all settings checks
it again. A checkbox is a control the page doesn't have yet (its settings are switches); it gets
one style, used in both places.

- **In setup,** on the Wi-Fi step, under the title and above **Choose a Network…**, so it is
  seen before anything is tapped and saved while the phone is still on the setup
  network. Built so: **Continue** used to open the network sheet over this step at once, which
  would have hidden the checkbox, so the step now shows bare and **Choose a Network…** opens
  the sheet (one more tap in setup; Wells hasn't seen this yet). Nothing is sent until 10 minutes after the board joins Wi-Fi, so nobody's AirWriter
  reports before they have seen it. The setup network has no internet, so there is no link: one
  line under the label carries what is shared.
- **In About,** the same checkbox, under Rainbow status lights, with **Learn More…** to the
  public page.

That is all the page gets: no pane, no row that opens anything, no view of what is waiting to be
sent. Wells chose the Wi-Fi step from mocks of both places; they are not in the repo.

### The server

`stats-worker/` in this repo, deployed by hand with `wrangler` and not part of any firmware
build. Public like the firmware, so anyone can read what is kept. Built like Mojito's
(`~/Projects/mojito/stats-worker`): one Worker, one D1 database, per-UTC-day counters and
nothing else.

| Route | From | |
|---|---|---|
| `POST /ingest` | boards | Checks the shape, clamps every count (500 pages and 100 jobs a printer a report), adds to the day's counters, answers `{"day":N}`. Never reads or stores the sender's address. |
| `GET /api/stats.json` | the public page | The totals below, cached for 5 minutes. |

Tables, each keyed by day: `totals_daily` (`active`, `new`, `weekly`, `monthly`, `pages`,
`jobs`), `dim_daily` (firmware version, board), `printer_daily` (model, connection: `boards`,
`pages`, `done`, `canceled`), `failed_daily` (model, connection, reason).

- **Model names.** A port printer's name must be one of the board's thirteen. An AppleTalk
  product name is published only if it is on a list of Apple's models kept in the Worker;
  anything else is counted publicly as "Other LaserWriter" and kept under its own name
  privately, so the list can grow. Anyone can post to `/ingest`, and this keeps made-up names
  off the public page.
- **Junk.** The clamps bound what one post can add. Cloudflare's rate limiting caps posts per
  address without the Worker seeing the address. A flood is handled by deleting a day's rows.
  No signature on reports: a key in public firmware proves nothing.
- **Private to Wells.** `failed_daily` and the unlisted names are never in `stats.json`.
  `stats-worker/report.sh` reads them with `wrangler d1 execute` (my call: no private endpoint
  to guard).

### The public page

airwriter.wells.ee/stats.

**Amended 2026-11-30** (`W-1231 Statistics: a public page at airwriter.wells.ee/stats`): v0.6.0
shipped About's **Learn More…** before the landing page had a repo, so the Worker draws the
page itself (`stats-worker/src/page.js`) on a second hostname, airwriter.wells.ee, from the
totals `stats.json` gives. It shows real numbers or zeros, never samples, runs no script and
loads only its own pictures: Apple's icon beside each printer and the AirWriter beside its name
in the bar, which `stats-worker/assets.mjs` copies out of the firmware's icons and the settings
page's sources before a deploy (Wells asked for pictures on the built page). `/` there goes to the shop's AirWriter page, and `/ingest` answers only on
stats.airwriter.wells.ee, where the rate limit is. When the landing page has a repo it takes
the hostname and the page moves there. Its look is the settings page's Platinum, light or dark
with the reader's device, not the landing page's dark room: Wells turned the mock's look down
on the built page (type too big, the text adrift on black, too much room given to what is and
isn't shared, no way back to AirWriter). So it has a bar of links (AirWriter, Shop, Wiki,
GitHub), boxes as the settings page has, and one line on where the counts come from, linking
to `stats-worker/README.md` for what is kept. Titles are Apple Garamond where a reader has it
installed, a system serif otherwise.
The plan before this: in the landing page's repo, built as Mojito's is, static with sample
numbers baked in and replaced by `stats.json` when the fetch succeeds.

- **Tiles:** AirWriters printing (this month), pages printed (all time), printer models in use.
- **Printers:** a row per model, most pages first: its icon, the model, AirWriters that have
  printed on it (the **Devices** column), pages. How it connects isn't shown (W-1231). Under
  them, a line linking to the wiki's Supported Printers page.
- **Bars:** firmware versions (the last full day's) and boards (this month's), each on its own. Nothing is cross-tabulated.
- **What's shared:** one line naming the checkbox, with a link to `stats-worker/README.md`
  for what is kept and what never is (W-1231; lists of both before it).
- **Not shown:** failures in any form, and "Other LaserWriter" names.

With a handful of boards the page shows small numbers; no long-tail trim, because a model on
one AirWriter is the interesting row. No row is shown for versions or boards
until an AirWriter has reported this month.

## Unverified

- What a print job that starts during the connection leaves in internal RAM. Idle, it fits
  with room: on board 1 (rev A, AppleTalk and EtherTalk on) three update checks, the same kind
  of connection on the same task, cost about 24 KB at their peak and left 107 KB free with a
  32 KB largest block. Jobs alone have left about 40 KB at their lowest, so the two together
  would leave roughly 16 KB by arithmetic. Measure it on the built code; if a job is at risk,
  the job's start closes the connection.
- The report itself on a board, and the deployed server: both are built and tested on the
  host only.
- That Worker and D1 use stays inside Cloudflare's free plan at AirWriter's scale.
- That the pages of a job that stopped short are right on each printer: they are the pages
  whose last byte reached the printer, read from the same count the phone's "Printing 1 of 5"
  uses.
- The AppleTalk product names in the Worker's list against real printers. They are the names
  Apple's Printer Descriptions give; only the Personal LaserWriter NTR's has been read off one.
- What the EU's rules ask of statistics that are on by default. Not checked here; on by default
  is Wells's decision, and the design keeps no identifier and no address so there is nothing
  about a person on the server.

## Testing

- **Host** (`make -C tools/rip test`): the counters, saturation, subtracting a sent report while
  jobs land, the body for each printer mix, the name rule above, `last` and `first`.
- **Worker:** its counting as pure functions under `node --test` (day, week and month edges, the
  clamps, the model list), and `wrangler dev` with a posted sample.
- **Preview:** the checkbox in setup and About, checked and not, at both widths and both
  schemes.
- **On board 1**, a bench build pointed at a local Worker: after a printed page the report
  lands, the counters clear, a second report the same day doesn't add
  an AirWriter; the server stopped changes nothing on the board; a job sent during a report
  prints on time; unchecked sends nothing.

## Docs that move with it

SPEC §3 gets a section; AGENTS.md's tables get `stats`; the settings-redesign
design gets an amendment for the checkbox; `docs/traps.md` only if the RAM measurement finds
one. The wiki's Setup page gets one line on the checkbox. The shop's description is unchanged.
