// SPDX-License-Identifier: GPL-3.0-or-later
//
// node --test, from stats-worker/. The whole Worker on a real SQLite database
// made from schema.sql: which day's versions and which month's boards the
// totals give.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { DatabaseSync } from "node:sqlite";

import worker from "../src/index.js";

// D1's prepare, bind and batch, on SQLite in memory.
function d1() {
  const db = new DatabaseSync(":memory:");
  db.exec(readFileSync(new URL("../schema.sql", import.meta.url), "utf8"));
  const stmt = (sql, args = []) => ({
    bind: (...a) => stmt(sql, a),
    run: () => ({ results: db.prepare(sql).all(...args) }),
  });
  return { prepare: (sql) => stmt(sql), batch: async (list) => list.map((s) => s.run()) };
}

const HOST = "https://stats.airwriter.wells.ee";

test("versions are the last full day's, and boards the month's", async (t) => {
  t.mock.timers.enable({ apis: ["Date"] });
  const env = { DB: d1() };
  const on = (date) => t.mock.timers.setTime(Date.parse(date + "T12:00:00Z"));
  const send = async (fw, last) => {
    const r = await worker.fetch(new Request(HOST + "/ingest", {
      method: "POST", headers: { "content-type": "application/json" },
      body: JSON.stringify({ v: 1, fw, board: "rev-a", last, printers: [] }),
    }), env);
    assert.equal(r.status, 200);
    return (await r.json()).day;
  };
  const totals = async () => (await worker.fetch(new Request(HOST + "/api/stats.json"), env)).json();

  on("2026-12-01");
  let a = await send("v0.6.0", 0);
  let b = await send("v0.6.0", 0);
  assert.deepEqual((await totals()).versions, []);        // today isn't over

  on("2026-12-02");
  assert.deepEqual((await totals()).versions, [{ value: "v0.6.0", count: 2 }]);
  a = await send("v0.7.0", a);
  b = await send("v0.6.0", b);
  await send("v0.7.0", a);                                // on again the same day
  assert.deepEqual((await totals()).versions, [{ value: "v0.6.0", count: 2 }]);

  on("2026-12-03");
  const next = await totals();
  assert.deepEqual(next.versions, [{ value: "v0.6.0", count: 1 }, { value: "v0.7.0", count: 1 }]);
  assert.deepEqual(next.boards, [{ value: "rev-a", count: 2 }]);

  // Days with no reports keep the last one's, into the next month, for 30 days.
  on("2027-01-01");
  const later = await totals();
  assert.equal(later.versions.length, 2);
  assert.deepEqual(later.boards, []);
  on("2027-01-02");
  assert.deepEqual((await totals()).versions, []);
});
