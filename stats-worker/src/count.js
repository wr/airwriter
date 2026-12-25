// SPDX-License-Identifier: GPL-3.0-or-later
//
// The counting, as pure functions: no Worker APIs, no clock, no database.
// index.js gives these a parsed body and today's day number and runs the SQL
// they return. `node --test` holds them (test/count.test.js).

import { PORT_MODELS, APPLETALK_MODELS, APPLETALK_IMAGEWRITERS, OTHER_APPLETALK } from "../models.js";

export const MAX_BODY = 2048;        // bytes; a real report is under 1 KB
export const MAX_PRINTERS = 6;       // the most printers one AirWriter shares
export const MAX_PAGES = 500;        // a printer, a report
export const MAX_JOBS = 100;         // each job count, a printer, a report
export const BOARDS = ["rev-a", "2026.11", "2026.11-lc"];
export const REASONS = ["paper", "jam", "cartridge", "cover", "offline", "cut_short", "error"];

const PORT = new Set(PORT_MODELS);
const APPLETALK = new Set([...APPLETALK_MODELS, ...APPLETALK_IMAGEWRITERS]);
const DAY_MS = 86_400_000;

// ---- days ----------------------------------------------------------------

// Whole UTC days since 1970-01-01.
export function dayNumber(ms) {
  return Math.floor(ms / DAY_MS);
}

// UTC weeks start on Monday. Day 0 was a Thursday, so day 4 starts week 1.
export function weekNumber(day) {
  return Math.floor((day + 3) / 7);
}

// UTC calendar months, counted from January 1970.
export function monthNumber(day) {
  const d = new Date(day * DAY_MS);
  return d.getUTCFullYear() * 12 + d.getUTCMonth();
}

// The first day of the week and of the month that `day` is in.
export function weekStart(day) {
  return weekNumber(day) * 7 - 3;
}
export function monthStart(day) {
  const d = new Date(day * DAY_MS);
  return Date.UTC(d.getUTCFullYear(), d.getUTCMonth(), 1) / DAY_MS;
}

// What one report adds to the day's AirWriter counts, each 0 or 1. `last` is
// the day number this server gave the board for its last report, 0 for a board
// that has never sent one.
//
// A `last` this server can't have given (not a whole number, below zero, or
// after today) adds nothing: the report's page counts still land and the
// answer carries today's number, so a board with a damaged value counts again
// from its next report. Counting it as new would let junk raise the all-time
// number.
export function usageFlags(last, today) {
  const none = { active: 0, new: 0, weekly: 0, monthly: 0 };
  if (!Number.isInteger(last) || last < 0 || last > today) return none;
  if (last === 0) return { active: 1, new: 1, weekly: 1, monthly: 1 };
  return {
    active: last !== today ? 1 : 0,
    new: 0,
    weekly: weekNumber(last) < weekNumber(today) ? 1 : 0,
    monthly: monthNumber(last) < monthNumber(today) ? 1 : 0,
  };
}

// ---- the body ------------------------------------------------------------

export function clampCount(v, max) {
  if (typeof v !== "number" || !Number.isFinite(v) || v < 0) return 0;
  return Math.min(Math.floor(v), max);
}

// The public name for a printer, and its own name when that one stays private.
// null: no such printer, drop the entry.
export function publicModel(model, conn) {
  if (typeof model !== "string" || !/^[\x20-\x7e]{1,32}$/.test(model)) return null;
  if (conn === "port") return PORT.has(model) ? { model } : null;
  if (conn === "appletalk") {
    return APPLETALK.has(model) ? { model } : { model: OTHER_APPLETALK, unlisted: model };
  }
  return null;
}

// Checks a parsed body and returns { ok: true, report } with every value
// bounded and every unknown key gone, or { ok: false, error }.
//
// Refused: anything but an object, `v` other than 1, an `fw` that is not a
// release version (a dev build's is longer), `printers` that is not a list or
// has more than six entries. A printer entry that is no good is dropped and
// the rest of the report stands.
export function validate(body) {
  if (!body || typeof body !== "object" || Array.isArray(body)) return bad("not an object");
  if (body.v !== 1) return bad("v");
  if (typeof body.fw !== "string" || !/^v\d{1,3}\.\d{1,3}\.\d{1,3}$/.test(body.fw)) return bad("fw");
  const list = body.printers === undefined ? [] : body.printers;
  if (!Array.isArray(list) || list.length > MAX_PRINTERS) return bad("printers");

  // One entry per public model and connection: a second one is added to the
  // first and the sums clamped, so a report adds at most one AirWriter and
  // 500 pages to a model however it is written.
  const merged = new Map();
  const unlisted = new Set();
  for (const p of list) {
    if (!p || typeof p !== "object" || Array.isArray(p)) continue;
    const name = publicModel(p.model, p.conn);
    if (!name) continue;
    if (name.unlisted) unlisted.add(name.unlisted);

    const key = p.conn + "\n" + name.model;
    let e = merged.get(key);
    if (!e) {
      e = { model: name.model, conn: p.conn, first: false, pages: 0, done: 0, canceled: 0, failed: {} };
      for (const r of REASONS) e.failed[r] = 0;
      merged.set(key, e);
    }
    const pages = clampCount(p.pages, MAX_PAGES);
    const done = clampCount(p.done, MAX_JOBS);
    e.pages = Math.min(e.pages + pages, MAX_PAGES);
    e.done = Math.min(e.done + done, MAX_JOBS);
    e.canceled = Math.min(e.canceled + clampCount(p.canceled, MAX_JOBS), MAX_JOBS);
    // `first` means a first print, so it needs a printed page or a job that
    // finished (a vintage Mac's job counts no pages: the board can't see them).
    if (p.first === true && (pages > 0 || done > 0)) e.first = true;
    const failed = p.failed && typeof p.failed === "object" ? p.failed : {};
    for (const r of REASONS) {
      e.failed[r] = Math.min(e.failed[r] + clampCount(failed[r], MAX_JOBS), MAX_JOBS);
    }
  }

  return {
    ok: true,
    report: {
      fw: body.fw,
      board: BOARDS.includes(body.board) ? body.board : "other",
      last: body.last,
      printers: [...merged.values()],
      unlisted: [...unlisted],
    },
  };
}

function bad(error) {
  return { ok: false, error };
}

// ---- the SQL -------------------------------------------------------------

// Every statement a checked report runs, as { sql, args }, for one batch.
// At most 16: the day's totals, two for the version and board, two a printer
// and one an unlisted name.
export function statements(report, today) {
  const flags = usageFlags(report.last, today);
  const out = [];

  let pages = 0, jobs = 0;
  for (const p of report.printers) {
    pages += p.pages;
    jobs += p.done;
  }
  out.push({
    sql: `INSERT INTO totals_daily (day, active, "new", weekly, monthly, pages, jobs)
          VALUES (?, ?, ?, ?, ?, ?, ?)
          ON CONFLICT(day) DO UPDATE SET
            active = active + excluded.active, "new" = "new" + excluded."new",
            weekly = weekly + excluded.weekly, monthly = monthly + excluded.monthly,
            pages = pages + excluded.pages, jobs = jobs + excluded.jobs`,
    args: [today, flags.active, flags.new, flags.weekly, flags.monthly, pages, jobs],
  });

  // The version ticks with `active`, once an AirWriter a day, so an update
  // shows the next day: one day's rows are AirWriters, and days don't add up.
  // The board never changes, so it ticks with `monthly`, and a month's sum is
  // AirWriters.
  const dims = [];
  if (flags.active) dims.push(["fw", report.fw]);
  if (flags.monthly) dims.push(["board", report.board]);
  for (const [kind, value] of dims) {
    out.push({
      sql: `INSERT INTO dim_daily (day, kind, value, count) VALUES (?, ?, ?, 1)
            ON CONFLICT(day, kind, value) DO UPDATE SET count = count + 1`,
      args: [today, kind, value],
    });
  }

  for (const p of report.printers) {
    out.push({
      sql: `INSERT INTO printer_daily (day, model, conn, boards, pages, done, canceled)
            VALUES (?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(day, model, conn) DO UPDATE SET
              boards = boards + excluded.boards, pages = pages + excluded.pages,
              done = done + excluded.done, canceled = canceled + excluded.canceled`,
      args: [today, p.model, p.conn, p.first ? 1 : 0, p.pages, p.done, p.canceled],
    });
    const reasons = REASONS.filter((r) => p.failed[r] > 0);
    if (reasons.length) {
      out.push({
        sql: `INSERT INTO failed_daily (day, model, conn, reason, count)
              VALUES ${reasons.map(() => "(?, ?, ?, ?, ?)").join(", ")}
              ON CONFLICT(day, model, conn, reason) DO UPDATE SET count = count + excluded.count`,
        args: reasons.flatMap((r) => [today, p.model, p.conn, r, p.failed[r]]),
      });
    }
  }

  for (const name of report.unlisted) {
    out.push({
      sql: `INSERT INTO unlisted_daily (day, name, count) VALUES (?, ?, 1)
            ON CONFLICT(day, name) DO UPDATE SET count = count + 1`,
      args: [today, name],
    });
  }
  return out;
}
