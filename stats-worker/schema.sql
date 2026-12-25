-- SPDX-License-Identifier: GPL-3.0-or-later
--
-- AirWriter's anonymous statistics: the D1 schema.
--
-- Every table is counters for one UTC day, keyed by the day's number
-- (floor(unix seconds / 86400)). /ingest adds to them. No table has a row for
-- a report, a board or an address, and nothing here can tell two AirWriters
-- apart.

-- AirWriters and what they printed, a row a day. active, new, weekly and
-- monthly each go up by one on an AirWriter's first report of the day, ever,
-- of the UTC week (Monday first) and of the UTC month, so a week's weekly sum
-- is the number of AirWriters that reported that week, and new summed over all
-- time the number that ever have. jobs is jobs that finished.
CREATE TABLE IF NOT EXISTS totals_daily (
  day     INTEGER PRIMARY KEY,
  active  INTEGER NOT NULL DEFAULT 0,
  "new"   INTEGER NOT NULL DEFAULT 0,
  weekly  INTEGER NOT NULL DEFAULT 0,
  monthly INTEGER NOT NULL DEFAULT 0,
  pages   INTEGER NOT NULL DEFAULT 0,
  jobs    INTEGER NOT NULL DEFAULT 0
);

-- Firmware versions and boards, each on its own. 'fw' is one for an AirWriter's
-- first report of the UTC day, so a day's rows are AirWriters and days don't add
-- up. 'board' is one for its first of the UTC month, so a month's sum is
-- AirWriters. value for 'board' is rev-a, 2026.11, 2026.11-lc or other.
CREATE TABLE IF NOT EXISTS dim_daily (
  day   INTEGER NOT NULL,
  kind  TEXT    NOT NULL,              -- 'fw' | 'board'
  value TEXT    NOT NULL,
  count INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (day, kind, value)
);

-- Printing by model and connection. model is one of models.js's names or
-- "Other LaserWriter". boards goes up by one the first time an AirWriter
-- reports a printed page on the model.
CREATE TABLE IF NOT EXISTS printer_daily (
  day      INTEGER NOT NULL,
  model    TEXT    NOT NULL,
  conn     TEXT    NOT NULL,           -- 'port' | 'appletalk'
  boards   INTEGER NOT NULL DEFAULT 0,
  pages    INTEGER NOT NULL DEFAULT 0,
  done     INTEGER NOT NULL DEFAULT 0,
  canceled INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (day, model, conn)
);

-- Private: jobs that ended on a fault. Never in stats.json. reason is paper,
-- jam, cartridge, cover, offline, cut_short or error.
CREATE TABLE IF NOT EXISTS failed_daily (
  day    INTEGER NOT NULL,
  model  TEXT    NOT NULL,
  conn   TEXT    NOT NULL,
  reason TEXT    NOT NULL,
  count  INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (day, model, conn, reason)
);

-- Private: AppleTalk product names that are not on models.js's list, and how
-- many reports carried each. Never in stats.json, where they are all "Other
-- LaserWriter".
CREATE TABLE IF NOT EXISTS unlisted_daily (
  day   INTEGER NOT NULL,
  name  TEXT    NOT NULL,
  count INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (day, name)
);
