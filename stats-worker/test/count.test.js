// SPDX-License-Identifier: GPL-3.0-or-later
//
// node --test, from stats-worker/.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

import {
  MAX_BODY, MAX_PAGES, MAX_JOBS, REASONS,
  dayNumber, weekNumber, monthNumber, weekStart, monthStart,
  usageFlags, clampCount, publicModel, validate, statements,
} from "../src/count.js";
import { PORT_MODELS, APPLETALK_MODELS, APPLETALK_IMAGEWRITERS, OTHER_APPLETALK } from "../models.js";

const day = (iso) => dayNumber(Date.parse(iso + "T00:00:00Z"));
const flags = (last, today) => usageFlags(last, today);

// The design's sample report.
const sample = () => ({
  v: 1, fw: "v0.6.0", board: "rev-a", last: 20421,
  printers: [{
    model: "ImageWriter II", conn: "port", first: true,
    pages: 12, done: 5, canceled: 1,
    failed: { paper: 1, jam: 0, cartridge: 0, cover: 0, offline: 0, cut_short: 0, error: 0 },
  }],
});
const report = (body) => {
  const r = validate(body);
  assert.equal(r.ok, true);
  return r.report;
};

// ---- days ----------------------------------------------------------------

test("the day number is whole UTC days since 1970", () => {
  assert.equal(dayNumber(0), 0);
  assert.equal(dayNumber(86_399_999), 0);
  assert.equal(dayNumber(86_400_000), 1);
  assert.equal(dayNumber(Date.parse("2026-11-29T23:59:59Z")), 20786);
  assert.equal(dayNumber(Date.parse("2026-11-30T00:00:00Z")), 20787);
});

test("a week starts on Monday, UTC", () => {
  const sun = day("2026-11-29"), mon = day("2026-11-30");
  assert.equal(new Date(mon * 86_400_000).getUTCDay(), 1);
  assert.equal(weekNumber(mon), weekNumber(sun) + 1);
  assert.equal(weekNumber(day("2026-12-06")), weekNumber(mon));       // the Sunday after
  assert.equal(weekNumber(day("2026-12-07")), weekNumber(mon) + 1);
  assert.equal(weekStart(day("2026-12-03")), mon);
  assert.equal(weekStart(mon), mon);
  assert.equal(weekStart(sun), day("2026-11-23"));
});

test("a month is the UTC calendar month", () => {
  assert.equal(monthNumber(day("2026-12-01")), monthNumber(day("2026-11-30")) + 1);
  assert.equal(monthNumber(day("2027-01-01")), monthNumber(day("2026-12-31")) + 1);
  assert.equal(monthNumber(day("2028-02-29")), monthNumber(day("2028-02-01")));
  assert.equal(monthStart(day("2026-11-29")), day("2026-11-01"));
  assert.equal(monthStart(day("2026-11-01")), day("2026-11-01"));
});

// ---- last ----------------------------------------------------------------

test("last 0 is a new AirWriter: one of each", () => {
  assert.deepEqual(flags(0, day("2026-11-29")), { active: 1, new: 1, weekly: 1, monthly: 1 });
});

test("last today adds nothing", () => {
  const t = day("2026-11-29");
  assert.deepEqual(flags(t, t), { active: 0, new: 0, weekly: 0, monthly: 0 });
});

test("last yesterday is active, and weekly or monthly only across an edge", () => {
  // Saturday to Sunday: the same week and month.
  assert.deepEqual(flags(day("2026-11-28"), day("2026-11-29")),
    { active: 1, new: 0, weekly: 0, monthly: 0 });
  // Sunday to Monday: a new week, the same month.
  assert.deepEqual(flags(day("2026-11-29"), day("2026-11-30")),
    { active: 1, new: 0, weekly: 1, monthly: 0 });
  // Monday 30 November to Tuesday 1 December: the same week, a new month.
  assert.deepEqual(flags(day("2026-11-30"), day("2026-12-01")),
    { active: 1, new: 0, weekly: 0, monthly: 1 });
  // Sunday 31 January to Monday 1 February 2027: both.
  assert.deepEqual(flags(day("2027-01-31"), day("2027-02-01")),
    { active: 1, new: 0, weekly: 1, monthly: 1 });
});

test("last far in the past counts once in each, and is not new", () => {
  const t = day("2026-11-29");
  assert.deepEqual(flags(1, t), { active: 1, new: 0, weekly: 1, monthly: 1 });
  assert.deepEqual(flags(t - 400, t), { active: 1, new: 0, weekly: 1, monthly: 1 });
});

test("a last this server can't have given adds nothing", () => {
  const t = day("2026-11-29");
  const none = { active: 0, new: 0, weekly: 0, monthly: 0 };
  for (const last of [t + 1, t + 100000, 1e308, -1, 1.5, NaN, Infinity, "0", "20421",
                      null, undefined, true, [], {}]) {
    assert.deepEqual(flags(last, t), none, String(last));
  }
});

test("no last adds more than one to anything", () => {
  const t = day("2026-11-29");
  for (const last of [0, 1, t - 1, t, t + 1, -5, 2.5, "x", null]) {
    for (const n of Object.values(flags(last, t))) assert.ok(n === 0 || n === 1);
  }
});

// ---- the body ------------------------------------------------------------

test("the sample report passes as it is", () => {
  assert.deepEqual(report(sample()), {
    fw: "v0.6.0", board: "rev-a", last: 20421,
    printers: [{
      model: "ImageWriter II", conn: "port", first: true, pages: 12, done: 5, canceled: 1,
      failed: { paper: 1, jam: 0, cartridge: 0, cover: 0, offline: 0, cut_short: 0, error: 0 },
    }],
    unlisted: [],
  });
});

test("v other than 1 is refused", () => {
  for (const v of [undefined, 0, 2, "1", 1.5, null, true]) {
    assert.equal(validate({ ...sample(), v }).ok, false, String(v));
  }
});

test("a body that is not an object is refused", () => {
  for (const b of [null, undefined, 1, "x", [], [sample()], true]) {
    assert.equal(validate(b).ok, false);
  }
});

test("fw has to be a release version", () => {
  for (const fw of ["v0.6.0", "v1.0.0", "v12.34.567"]) {
    assert.equal(validate({ ...sample(), fw }).ok, true, fw);
  }
  for (const fw of [undefined, "", "0.6.0", "v0.6", "v0.6.0-3-gabc123", "v0.6.0-dirty",
                    "v0.6.0 ", "v1.2.3.4", "v1234.0.0", 6, null]) {
    assert.equal(validate({ ...sample(), fw }).ok, false, String(fw));
  }
});

test("a board that is not one of the three is other", () => {
  for (const board of ["rev-a", "2026.11", "2026.11-lc"]) {
    assert.equal(report({ ...sample(), board }).board, board);
  }
  for (const board of [undefined, "", "rev-b", "REV-A", "my board", 7, null, {}]) {
    assert.equal(report({ ...sample(), board }).board, "other");
  }
});

test("a report with no printers passes, and counts the AirWriter", () => {
  for (const body of [{ v: 1, fw: "v0.6.0", board: "rev-a", last: 0 },
                      { v: 1, fw: "v0.6.0", board: "rev-a", last: 0, printers: [] }]) {
    const r = report(body);
    assert.deepEqual(r.printers, []);
    const s = statements(r, 20786);
    assert.equal(s.length, 3);
    assert.deepEqual(s[0].args, [20786, 1, 1, 1, 1, 0, 0]);
  }
});

test("more than six printers, or printers that is not a list, is refused", () => {
  const p = sample().printers[0];
  assert.equal(validate({ ...sample(), printers: Array(6).fill(p) }).ok, true);
  assert.equal(validate({ ...sample(), printers: Array(7).fill(p) }).ok, false);
  assert.equal(validate({ ...sample(), printers: Array(1000).fill(p) }).ok, false);
  for (const printers of [{}, "x", 3, null]) {
    assert.equal(validate({ ...sample(), printers }).ok, false);
  }
});

test("counts are clamped: 500 pages and 100 of each job count", () => {
  const b = sample();
  Object.assign(b.printers[0], { pages: 100000, done: 5000, canceled: 101 });
  for (const r of REASONS) b.printers[0].failed[r] = 1e9;
  const p = report(b).printers[0];
  assert.equal(p.pages, MAX_PAGES);
  assert.equal(p.done, MAX_JOBS);
  assert.equal(p.canceled, MAX_JOBS);
  for (const r of REASONS) assert.equal(p.failed[r], MAX_JOBS);
});

test("a count that is not a count is 0", () => {
  for (const v of [-1, -0.5, NaN, Infinity, -Infinity, "12", null, undefined, true, [], {}]) {
    assert.equal(clampCount(v, 500), 0, String(v));
  }
  assert.equal(clampCount(12.9, 500), 12);
  assert.equal(clampCount(500, 500), 500);
  assert.equal(clampCount(501, 500), 500);
  const b = sample();
  Object.assign(b.printers[0], { pages: "12", done: -3, canceled: null, failed: "paper" });
  const p = report(b).printers[0];
  assert.deepEqual([p.pages, p.done, p.canceled, p.failed.paper], [0, 0, 0, 0]);
});

test("unknown keys are dropped", () => {
  const b = sample();
  b.name = "Kitchen ImageWriter";
  b.host = "imagewriter-1a2b";
  b.printers[0].name = "Kitchen ImageWriter";
  b.printers[0].failed.on_fire = 3;
  const r = report(b);
  assert.deepEqual(Object.keys(r).sort(), ["board", "fw", "last", "printers", "unlisted"]);
  assert.deepEqual(Object.keys(r.printers[0]).sort(),
    ["canceled", "conn", "done", "failed", "first", "model", "pages"]);
  assert.deepEqual(Object.keys(r.printers[0].failed), REASONS);
  assert.ok(!JSON.stringify(statements(r, 20786)).includes("Kitchen"));
});

test("a made-up port model is dropped, and the rest of the report stands", () => {
  const b = sample();
  b.printers.push({ model: "DeskJet 500", conn: "port", first: true, pages: 9, done: 1 });
  b.printers.push({ model: "LaserWriter II NT", conn: "port", first: true, pages: 9 });
  b.printers.push({ model: "imagewriter ii", conn: "port", first: true, pages: 9 });
  const r = report(b);
  assert.deepEqual(r.printers.map((p) => p.model), ["ImageWriter II"]);
  assert.deepEqual(r.unlisted, []);
});

test("every port model and every listed AppleTalk model keeps its name", () => {
  for (const m of PORT_MODELS) assert.deepEqual(publicModel(m, "port"), { model: m });
  for (const m of APPLETALK_MODELS) assert.deepEqual(publicModel(m, "appletalk"), { model: m });
  for (const m of [...PORT_MODELS, ...APPLETALK_MODELS, OTHER_APPLETALK]) {
    assert.match(m, /^[\x20-\x7e]{1,32}$/);
  }
});

test("an ImageWriter on its LocalTalk card keeps its name on AppleTalk", () => {
  for (const m of APPLETALK_IMAGEWRITERS) assert.deepEqual(publicModel(m, "appletalk"), { model: m });
  assert.deepEqual(publicModel("ImageWriter II", "appletalk"), { model: "ImageWriter II" });
  assert.deepEqual(publicModel("ImageWriter LQ", "appletalk"),
    { model: OTHER_APPLETALK, unlisted: "ImageWriter LQ" });
  const b = sample();
  b.printers = [{ model: "ImageWriter II", conn: "appletalk", first: true, pages: 2, done: 1 }];
  const r = report(b);
  assert.deepEqual(r.printers.map((p) => [p.model, p.conn]), [["ImageWriter II", "appletalk"]]);
  assert.deepEqual(r.unlisted, []);
});

test("an unlisted AppleTalk name is Other LaserWriter in public and kept in private", () => {
  const b = sample();
  b.printers = [{ model: "HP LaserJet 4MP", conn: "appletalk", first: true, pages: 3, done: 1,
                  failed: { jam: 2 } }];
  const r = report(b);
  assert.deepEqual(r.printers.map((p) => [p.model, p.conn]), [[OTHER_APPLETALK, "appletalk"]]);
  assert.deepEqual(r.unlisted, ["HP LaserJet 4MP"]);
  const s = statements(r, 20786);
  for (const st of s) {
    const named = st.args.includes("HP LaserJet 4MP");
    assert.equal(named, /unlisted_daily/.test(st.sql), st.sql);
  }
  assert.equal(s.filter((st) => /unlisted_daily/.test(st.sql)).length, 1);
});

test("a model that is not 1 to 32 printable ASCII characters is dropped", () => {
  for (const model of ["", "x".repeat(33), "Laser\nWriter", "LaserWriteré", "Laser\tWriter",
                       "\u0000", 7, null, undefined, ["LaserWriter"]]) {
    assert.equal(publicModel(model, "appletalk"), null, String(model));
    assert.equal(publicModel(model, "port"), null, String(model));
  }
  assert.deepEqual(publicModel("x".repeat(32), "appletalk"),
    { model: OTHER_APPLETALK, unlisted: "x".repeat(32) });
});

test("a connection that is neither port nor appletalk drops the entry", () => {
  for (const conn of [undefined, "", "usb", "PORT", 1, null]) {
    assert.equal(publicModel("ImageWriter II", conn), null);
  }
  const b = sample();
  b.printers.push(null, 5, "x", [], {});
  assert.equal(report(b).printers.length, 1);
});

test("two entries for one model are one, clamped, and one AirWriter at most", () => {
  const b = sample();
  const p = { model: "ImageWriter II", conn: "port", first: true, pages: 400, done: 80,
              canceled: 0, failed: { paper: 70 } };
  b.printers = [p, p, p, p, p, p];
  const r = report(b);
  assert.equal(r.printers.length, 1);
  assert.deepEqual([r.printers[0].pages, r.printers[0].done, r.printers[0].failed.paper],
    [MAX_PAGES, MAX_JOBS, MAX_JOBS]);
  const s = statements(r, 20786).find((st) => /printer_daily/.test(st.sql));
  assert.equal(s.args[3], 1);

  // Two unlisted LaserWriters are one public row and two private names.
  b.printers = [{ model: "Acme A", conn: "appletalk", first: true, pages: 300 },
                { model: "Acme B", conn: "appletalk", first: true, pages: 300 }];
  const u = report(b);
  assert.equal(u.printers.length, 1);
  assert.equal(u.printers[0].pages, MAX_PAGES);
  assert.deepEqual(u.unlisted, ["Acme A", "Acme B"]);
});

test("first counts only with a printed page or a finished job", () => {
  const b = sample();
  b.printers[0].pages = 0;
  assert.equal(report(b).printers[0].first, true);    // a vintage Mac's job: done, no pages
  b.printers[0].done = 0;
  assert.equal(report(b).printers[0].first, false);
  b.printers[0].pages = 1;
  b.printers[0].first = 1;
  assert.equal(report(b).printers[0].first, false);
  b.printers[0].first = true;
  assert.equal(report(b).printers[0].first, true);
});

test("the size limit is 2 KB", () => {
  assert.equal(MAX_BODY, 2048);
  assert.ok(JSON.stringify(sample()).length < 1024);
});

// ---- the SQL -------------------------------------------------------------

const squash = (s) => s.replace(/\s+/g, " ").trim();

test("the statements for the sample", () => {
  const today = day("2026-11-29");                    // 20786; last is a year before
  const s = statements(report(sample()), today);
  assert.deepEqual(s.map((st) => [squash(st.sql).split(" (")[0], st.args]), [
    ["INSERT INTO totals_daily", [today, 1, 0, 1, 1, 12, 5]],
    ["INSERT INTO dim_daily", [today, "fw", "v0.6.0"]],
    ["INSERT INTO dim_daily", [today, "board", "rev-a"]],
    ["INSERT INTO printer_daily", [today, "ImageWriter II", "port", 1, 12, 5, 1]],
    ["INSERT INTO failed_daily", [today, "ImageWriter II", "port", "paper", 1]],
  ]);
  // One "?" for each value, and every insert adds to a row that is there.
  for (const st of s) {
    assert.equal(st.sql.split("?").length - 1, st.args.length, st.sql);
    assert.match(st.sql, /ON CONFLICT\(.+\) DO UPDATE SET/);
  }
});

test("the next day's report counts its version again, and not its board", () => {
  const today = day("2026-11-29");
  const s = statements(report({ ...sample(), fw: "v0.7.0", last: today - 1 }), today);
  assert.deepEqual(s.filter((st) => /dim_daily/.test(st.sql)).map((st) => st.args),
    [[today, "fw", "v0.7.0"]]);
});

test("the same report again that day adds pages and no AirWriter", () => {
  const today = day("2026-11-29");
  const b = sample();
  b.last = today;
  b.printers[0].first = false;
  const s = statements(report(b), today);
  assert.deepEqual(s[0].args, [today, 0, 0, 0, 0, 12, 5]);
  assert.ok(!s.some((st) => /dim_daily/.test(st.sql)));
  assert.equal(s.find((st) => /printer_daily/.test(st.sql)).args[3], 0);
});

test("a last from the future still adds the pages, and no AirWriter", () => {
  const today = day("2026-11-29");
  const s = statements(report({ ...sample(), last: today + 5 }), today);
  assert.deepEqual(s[0].args, [today, 0, 0, 0, 0, 12, 5]);
});

test("the fullest reports stay small, and no failure row is 0", () => {
  const b = sample();
  b.last = 0;
  b.printers = ["a", "b", "c", "d", "e", "f"].map((x) => ({
    model: "Acme " + x, conn: "appletalk", first: true, pages: 1, done: 1, canceled: 1,
    failed: Object.fromEntries(REASONS.map((r) => [r, 1])),
  }));
  // Six unlisted names are one public printer.
  assert.equal(statements(report(b), 20786).length, 1 + 2 + 2 + 6);

  b.printers = PORT_MODELS.slice(0, 6).map((model) => ({
    model, conn: "port", first: true, pages: 1, done: 1, canceled: 1,
    failed: Object.fromEntries(REASONS.map((r) => [r, 1])),
  }));
  const s = statements(report(b), 20786);
  assert.equal(s.length, 1 + 2 + 6 * 2);
  for (const st of s) assert.ok(st.args.length <= 100);

  const none = statements(report({ ...sample(), printers: [{ model: "ImageWriter", conn: "port" }] }), 20786);
  assert.ok(!none.some((st) => /failed_daily/.test(st.sql)));
});

// ---- the firmware's names ------------------------------------------------

test("the port models are the firmware's, name for name", () => {
  const src = (p) => readFileSync(
    new URL("../../firmware/components/" + p, import.meta.url), "utf8");

  // pr_model_name(): the ImageWriters by PR_MODEL_* order, after "" for none.
  const core = src("printers/printers_core.c");
  const fn = core.slice(core.indexOf("const char *pr_model_name(int m)"));
  const iw = /static const char \*const n\[\] = \{([^}]*)\}/.exec(fn);
  assert.ok(iw, "pr_model_name's table");
  const imagewriters = [...iw[1].matchAll(/"([^"]*)"/g)].map((m) => m[1]).filter(Boolean);
  // ...then the QuickDraw LaserWriters' and the StyleWriters' own tables.
  assert.match(fn.slice(0, fn.indexOf("\n}")), /qd_spec\(.*\n.*qs->name;\n.*sw_spec\(.*\n.*sp->name/);

  const stylewriters = [...src("stylewriter/sw_model.c")
    .matchAll(/^\s*\[SW_\w+\]\s*=\s*\{\s*"([^"]+)"/gm)].map((m) => m[1]);
  const qd = src("qdlaser/qd_model.c");
  const lasers = [...qd.slice(qd.indexOf("s_spec[QD_MODELS]"))
    .matchAll(/\.name\s*=\s*"([^"]+)"/g)].map((m) => m[1]);

  assert.equal(imagewriters.length, 3);
  assert.equal(stylewriters.length, 7);
  assert.equal(lasers.length, 3);
  assert.deepEqual([...PORT_MODELS].sort(), [...imagewriters, ...stylewriters, ...lasers].sort());
  assert.equal(new Set(PORT_MODELS).size, PORT_MODELS.length);

  // One name for each PR_MODEL_* but NONE.
  const en = /typedef enum \{([^}]*)\} pr_model_t;/.exec(src("printers/include/printers_core.h"));
  assert.ok(en, "pr_model_t");
  const models = [...en[1].replace(/\/\/.*$/gm, "").matchAll(/PR_MODEL_\w+/g)]
    .map((m) => m[0]).filter((m) => m !== "PR_MODEL_NONE");
  assert.equal(models.length, PORT_MODELS.length);
});
