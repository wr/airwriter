// SPDX-License-Identifier: GPL-3.0-or-later
//
// node --test, from stats-worker/. Which hostname answers what (W-1231): the
// page's host never takes a report, since the rate limit is on the other.

import { test } from "node:test";
import assert from "node:assert/strict";

import worker from "../src/index.js";

// A database with one printer and nothing else, which counts what it is asked.
const db = () => {
  const seen = { batches: 0 };
  const stmt = { bind() { return stmt; } };
  return {
    seen,
    prepare() { return stmt; },
    async batch(list) {
      seen.batches++;
      return [
        { results: [{ ever: 1, week: 1, month: 1, pages: 7, jobs: 3 }] },
        { results: [{ model: "ImageWriter II", conn: "port", boards: 1, pages: 7, jobs: 3 }] },
        { results: [{ kind: "fw", value: "v0.6.0", count: 1 }, { kind: "board", value: "rev-a", count: 1 }] },
      ].slice(0, Math.max(list.length, 3));
    },
  };
};
const ask = (url, init, env = { DB: db() }) => worker.fetch(new Request(url, init), env);
const report = {
  method: "POST", headers: { "content-type": "application/json" },
  body: JSON.stringify({ v: 1, fw: "v0.6.0", board: "rev-a", last: 0, printers: [] }),
};

test("airwriter.wells.ee/stats is the page, with a policy that loads only its own pictures", async () => {
  for (const path of ["/stats", "/stats/"]) {
    const r = await ask("https://airwriter.wells.ee" + path);
    assert.equal(r.status, 200);
    assert.match(r.headers.get("content-type"), /^text\/html/);
    assert.match(r.headers.get("content-security-policy"), /default-src 'none'/);
    const html = await r.text();
    assert.match(html, /ImageWriter II<\/div>/);
    assert.match(r.headers.get("content-security-policy"), /img-src 'self'/);
    assert.match(html, /<b>7<\/b><span class=small>pages printed/);
  }
  assert.equal((await ask("https://airwriter.wells.ee/stats", { method: "HEAD" })).status, 200);
});

test("airwriter.wells.ee/ goes to the shop, and nothing else is there", async () => {
  const home = await ask("https://airwriter.wells.ee/");
  assert.equal(home.status, 302);
  assert.equal(home.headers.get("location"), "https://shop.wells.ee/products/airwriter");
  for (const path of ["/api/stats.json", "/stats/x", "/ingest", "/favicon.ico"]) {
    assert.equal((await ask("https://airwriter.wells.ee" + path)).status, 404, path);
  }
});

test("the page's host never takes a report", async () => {
  const env = { DB: db() };
  const r = await ask("https://airwriter.wells.ee/ingest", report, env);
  assert.equal(r.status, 404);
  assert.equal(env.DB.seen.batches, 0);
});

test("stats.airwriter.wells.ee keeps its two routes and has no page", async () => {
  const json = await ask("https://stats.airwriter.wells.ee/api/stats.json");
  assert.equal(json.status, 200);
  assert.equal(json.headers.get("access-control-allow-origin"), "https://airwriter.wells.ee");
  assert.equal((await json.json()).pages, 7);
  assert.equal((await ask("https://stats.airwriter.wells.ee/ingest", report)).status, 200);
  assert.equal((await ask("https://stats.airwriter.wells.ee/stats")).status, 404);
  assert.equal((await ask("https://stats.airwriter.wells.ee/")).status, 404);
});

test("wrangler dev answers every route on localhost", async () => {
  assert.equal((await ask("http://localhost:8787/stats")).status, 200);
  assert.equal((await ask("http://localhost:8787/api/stats.json")).status, 200);
  assert.equal((await ask("http://localhost:8787/ingest", report)).status, 200);
  assert.equal((await ask("http://localhost:8787/")).status, 404);
});
