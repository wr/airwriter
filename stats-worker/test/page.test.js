// SPDX-License-Identifier: GPL-3.0-or-later
//
// node --test, from stats-worker/. The public page, drawn from totals.

import { test } from "node:test";
import assert from "node:assert/strict";

import { renderPage } from "../src/page.js";

const totals = () => ({
  generatedAt: "2026-11-30T00:00:00.000Z",
  airwriters: { month: { month: "2026-11", count: 4 }, week: { weekStart: "2026-11-30", count: 2 }, allTime: 5 },
  pages: 2752, jobs: 310, models: 2,
  printers: [
    { model: "ImageWriter II", conn: "port", boards: 3, pages: 2140, jobs: 250 },
    { model: "LaserWriter IIg", conn: "appletalk", boards: 1, pages: 612, jobs: 60 },
  ],
  versions: [{ value: "v0.6.0", count: 3 }, { value: "v0.5.0", count: 1 }],
  boards: [{ value: "2026.11", count: 2 }, { value: "2026.11-lc", count: 1 }, { value: "rev-a", count: 1 }],
});
const empty = () => ({
  airwriters: { month: { count: 0 }, week: { count: 0 }, allTime: 0 },
  pages: 0, jobs: 0, models: 0, printers: [], versions: [], boards: [],
});

test("the page shows the totals, each printer and how it connects", () => {
  const html = renderPage(totals());
  assert.match(html, /<b>4<\/b><span class=small>AirWriters printing this month/);
  assert.match(html, /<b>2,752<\/b><span class=small>pages printed/);
  assert.match(html, /<b>2<\/b><span class=small>printer models in use/);
  assert.match(html, /ImageWriter II<small>Printer port<\/small>/);
  assert.match(html, /LaserWriter IIg<small>AppleTalk<\/small>/);
  // The longest bar is the model with the most pages; the rest are its share.
  assert.match(html, /<td class=n>2,140<\/td><td class=b><i style="width:100\.0%">/);
  assert.match(html, /<td class=n>612<\/td><td class=b><i style="width:28\.6%">/);
});

test("versions and boards are shares of the month's AirWriters, boards by their names", () => {
  const html = renderPage(totals());
  assert.match(html, /<span>v0\.6\.0<\/span><i><b style="width:75%"><\/b><\/i><em>75%<\/em>/);
  assert.match(html, /<span>2026\.11<\/span><i><b style="width:50%">/);
  assert.match(html, /<span>LC<\/span>/);
  assert.match(html, /<span>Rev A<\/span>/);
});

test("with no reports the page says so and draws no empty section", () => {
  const html = renderPage(empty());
  assert.match(html, /<b>0<\/b><span class=small>AirWriters printing this month/);
  assert.match(html, /No reports yet\./);
  assert.doesNotMatch(html, /<h2>Version<\/h2>|<h2>Board<\/h2>|<table>/);
  assert.doesNotMatch(html, /undefined|NaN|null/);
});

test("totals with parts missing still draw", () => {
  for (const t of [undefined, null, {}, { printers: "x", versions: 3 }]) {
    const html = renderPage(t);
    assert.match(html, /^<!doctype html>/);
    assert.doesNotMatch(html, /undefined|NaN/);
  }
});

test("one of a thing is singular", () => {
  const t = empty();
  t.airwriters.month.count = 1; t.pages = 1; t.models = 1;
  const html = renderPage(t);
  assert.match(html, /<b>1<\/b><span class=small>AirWriter printing this month/);
  assert.match(html, /<b>1<\/b><span class=small>page printed/);
  assert.match(html, /<b>1<\/b><span class=small>printer model in use/);
});

test("a printer with jobs and no pages has a row and no bar", () => {
  const t = empty();
  t.printers = [{ model: "ImageWriter II", conn: "port", boards: 1, pages: 0, jobs: 2 }];
  assert.match(renderPage(t), /<td class=n>0<\/td><td class=b><\/td>/);
});

test("nothing from the totals reaches the page as markup", () => {
  const t = totals();
  t.printers[0].model = `<script>alert(1)</script>`;
  t.printers[0].conn = `"><img src=x>`;
  t.versions[0].value = `<b onmouseover="x">v</b>`;
  t.boards[0].value = `<i>`;
  t.pages = `<svg>`;
  const html = renderPage(t);
  assert.doesNotMatch(html, /<script|<img|<svg|onmouseover="x"/);
  assert.match(html, /&lt;script&gt;alert\(1\)&lt;\/script&gt;/);
});

test("the page runs no script and loads nothing", () => {
  const html = renderPage(totals());
  assert.doesNotMatch(html, /<script|<link|<img|<iframe|url\(|@import|src=/);
});

test("the page links back to AirWriter, and says where its counts come from in one line", () => {
  const html = renderPage(totals());
  assert.match(html, /<a class=home href="https:\/\/shop\.wells\.ee\/products\/airwriter">AirWriter<\/a>/);
  assert.match(html, /href="https:\/\/github\.com\/wr\/airwriter\/wiki">Wiki</);
  assert.equal(html.match(/<p class=small>/g).length, 1);
  assert.match(html, /stats-worker#readme">What’s counted<\/a>/);
});
