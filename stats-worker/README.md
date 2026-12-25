# airwriter-stats

The server behind AirWriter's anonymous statistics: a Cloudflare Worker and a D1 database. Each
AirWriter with **Share anonymous statistics** checked sends its counts here once a day, and the
public page at airwriter.wells.ee/stats shows the totals. It is deployed by hand and is no part
of any firmware build.

| Route | From | |
|---|---|---|
| `POST /ingest` | AirWriters | Adds a report's counts to the day's counters and answers `{"day":N}`, today's day number. |
| `GET /api/stats.json` | anyone | The totals, cached for 5 minutes. |

Those two answer at stats.airwriter.wells.ee. The Worker has a second hostname for people:

| Route | |
|---|---|
| `GET airwriter.wells.ee/stats` | The public page: the same totals, drawn by the Worker (`src/page.js`). It runs no script and loads only its own pictures. |
| `GET airwriter.wells.ee/img/*` | The page's pictures: each printer's icon and the AirWriter. `assets.mjs` copies them into `public/` before a deploy; they are never committed here. |
| `GET airwriter.wells.ee/` | Goes to the shop's AirWriter page, until the landing page is here. |

Anything else is a 404, and `/ingest` on the page's hostname is one too.

## What it keeps

Counters for each UTC day (`schema.sql`), and nothing else:

- AirWriters that sent a report that day, that week, that month, and for the first time
- pages printed and jobs finished
- AirWriters by firmware version each day, and by board each month
- for each printer model and connection: AirWriters that have printed on it, pages, jobs finished
  and jobs canceled
- failed jobs by model and reason (out of paper, a jam, the cartridge, a cover, offline, cut
  short, anything else)
- AppleTalk printer product names that `models.js` doesn't list

The last two never leave the database. `stats.json` has no failures in it, and a printer that
isn't on the list is "Other LaserWriter" there.

## What it never keeps

- An address. The Worker reads two request headers, `content-type` and `content-length`.
- An ID. A report carries the day number of that AirWriter's last report, which is how the
  first report of a day, a week and a month are told from the rest. Every AirWriter that
  reported on a given day carries the same number.
- A report. Its counts are added to the day's rows and the body is gone. Nothing is logged.
- A name somebody typed. A port printer's model has to be one of AirWriter's own
  (`models.js`), and a key the Worker doesn't know is dropped.

A week starts on Monday, UTC. The page's versions are those of the last full UTC day with a
report, so an update shows the next day; its boards are this month's.

## What a report can add

Anyone can post to `/ingest`, so each report is bounded (`src/count.js`):

- 2 KB at most, and JSON
- `v` is 1 and `fw` is a release version (`v0.6.0`), or the report is refused
- 6 printers at most, or the report is refused
- 500 pages and 100 of each job count for a printer
- one AirWriter at most in each count, whatever `last` is. A `last` after today adds none
- a board that isn't `rev-a`, `2026.11` or `2026.11-lc` is counted as `other`

## Test

```sh
cd stats-worker
node --test
```

The tests need only Node, 22.13 or later. One of them reads the model names out of `firmware/components/` and
fails if `models.js` has a different list.

To try the Worker on your own machine:

```sh
npm install
npm run db:init:local
npm run dev

curl -s localhost:8787/ingest -H 'content-type: application/json' -d '{
  "v":1, "fw":"v0.6.0", "board":"rev-a", "last":0,
  "printers":[
    {"model":"ImageWriter II", "conn":"port", "first":true,
     "pages":12, "done":5, "canceled":1,
     "failed":{"paper":1, "jam":0, "cartridge":0, "cover":0, "offline":0, "cut_short":0,
               "error":0}}
  ]}'
curl -s localhost:8787/api/stats.json
open http://localhost:8787/stats
./report.sh --local
```

To watch a board on the bench report to it, build its firmware with
`CONFIG_AIRWRITER_STATS_URL` set to `http://<this machine>:8787/ingest`, start the Worker with
`npx wrangler dev --ip 0.0.0.0`, and put `BENCH=1` in a `.dev.vars` file here so a dev build's
version is taken. Neither is ever deployed, and `release.sh` refuses a release built with
another address.

## Deploy

1. `npm install`, then `npx wrangler login`.
2. `npm run db:create`. Paste the `database_id` it prints into `wrangler.jsonc`, over the
   placeholder.
3. `npm run db:init:remote` makes the tables. It is safe to run again after a change to
   `schema.sql`: it only adds tables that are missing.
4. `npm run deploy`. The `routes` entry in `wrangler.jsonc` puts the Worker at
   `stats.airwriter.wells.ee` and the page at `airwriter.wells.ee`, and makes each DNS record
   and certificate, so wells.ee has to be a zone on the same Cloudflare account.
5. Add the rate limit below.
6. `curl -s https://stats.airwriter.wells.ee/api/stats.json` answers with zeros, and
   https://airwriter.wells.ee/stats shows them.

## Rate limit

Cloudflare counts posts per address so the Worker doesn't have to see one. In the dashboard,
under the wells.ee zone, **Security** → **WAF** → **Rate limiting rules** → **Create rule**:

| | |
|---|---|
| If incoming requests match | Hostname equals `stats.airwriter.wells.ee` and URI Path equals `/ingest` |
| With the same | IP |
| When rate exceeds | 10 requests per 10 seconds (the free plan's only period) |
| Then | Block, for 10 seconds |

An AirWriter posts once a day, and once more each time it is switched on.

## The private numbers

```sh
./report.sh           # the deployed database
./report.sh --local   # wrangler dev's
```

It prints failed jobs by model and reason, and the AppleTalk names that aren't in `models.js`.
It only reads. When a real LaserWriter's name turns up there, add it to `APPLETALK_MODELS` and
deploy. An ImageWriter on its LocalTalk card reports as "ImageWriter II" on AppleTalk, which
`APPLETALK_IMAGEWRITERS` lists. Reports from then on count under its own name.

## After a flood

Find the day's number (days since 1970-01-01, UTC) and delete its rows from each table:

```sh
npx wrangler d1 execute airwriter_stats --remote --command "DELETE FROM totals_daily WHERE day = 20786"
```

The same for `dim_daily`, `printer_daily`, `failed_daily` and `unlisted_daily`. AirWriters that
first reported that day drop out of the all-time count.
