// SPDX-License-Identifier: GPL-3.0-or-later
//
// node --test, from stats-worker/. The public page, drawn from totals.

import { test } from "node:test";
import assert from "node:assert/strict";

import { readFileSync, existsSync } from "node:fs";

import { renderPage } from "../src/page.js";
import {
  PORT_MODELS, APPLETALK_MODELS, OTHER_APPLETALK, PORT_ICONS, LW_ICONS, LW_ICON_OTHER, iconFor,
} from "../models.js";
import { icons, iconFile } from "../assets.mjs";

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

test("the page shows the totals and each printer with its icon", () => {
  const html = renderPage(totals());
  assert.match(html, /<b>4<\/b><span class=small>AirWriters printing this month/);
  assert.match(html, /<b>2,752<\/b><span class=small>pages printed/);
  assert.match(html, /<b>2<\/b><span class=small>printer models in use/);
  assert.match(html, /<img src="\/img\/icon\.png" width=32 height=32 alt="">ImageWriter II<\/div><\/td>/);
  assert.match(html, /<img src="\/img\/lw2\.png" width=32 height=32 alt="">LaserWriter IIg<\/div><\/td>/);
  assert.match(html, /<th>Model<\/th><th>Devices<\/th><th>Pages<\/th>/);
  // How a printer connects isn't shown.
  assert.doesNotMatch(html, /Printer port|AppleTalk/);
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

test("a model on the port and on AppleTalk is one row", () => {
  const t = totals();
  t.printers.push({ model: "ImageWriter II", conn: "appletalk", boards: 1, pages: 900, jobs: 9 });
  const html = renderPage(t);
  assert.equal(html.match(/>ImageWriter II</g).length, 1);
  assert.match(html, />ImageWriter II<\/div><\/td><td class=n>4<\/td><td class=n>3,040<\/td>/);
});

test("nothing from the totals reaches the page as markup", () => {
  const t = totals();
  t.printers[0].model = `<script>alert(1)</script>`;
  t.printers[0].conn = `"><img src=x>`;
  t.versions[0].value = `<b onmouseover="x">v</b>`;
  t.boards[0].value = `<i>`;
  t.pages = `<svg>`;
  const html = renderPage(t);
  assert.doesNotMatch(html, /<script|<svg|onmouseover="x"|<img(?! src="\/img\/[a-z0-9]+\.(png|webp)" width=\d+ height=\d+ alt="">)/);
  assert.match(html, /&lt;script&gt;alert\(1\)&lt;\/script&gt;/);
});

test("the page runs no script and loads only its own pictures", () => {
  const html = renderPage(totals());
  assert.doesNotMatch(html, /<script|<link|<iframe|url\(|@import/);
  for (const m of html.matchAll(/src=("[^"]*"|\S+)/g)) {
    assert.match(m[1], /^"\/img\/[a-z0-9]+\.(png|webp)"$/);
  }
});

test("the page links back to AirWriter, and says where its counts come from in one line", () => {
  const html = renderPage(totals());
  assert.match(html, /<a class=home href="https:\/\/shop\.wells\.ee\/products\/airwriter"><img src="\/img\/airwriter\.webp" width=35 height=60 alt="">AirWriter<\/a>/);
  assert.match(html, /href="https:\/\/github\.com\/wr\/airwriter\/wiki">Wiki</);
  // Two small lines: the wiki's supported printers, and this one.
  assert.equal(html.match(/<p class=small>/g).length, 2);
  assert.match(html, /stats-worker#readme">What’s counted<\/a>/);
});

// ---- the icons -------------------------------------------------------------

test("every model has an icon, and assets.mjs has the file for each", () => {
  assert.deepEqual(Object.keys(PORT_ICONS), PORT_MODELS);
  for (const model of [...PORT_MODELS, ...APPLETALK_MODELS, OTHER_APPLETALK]) {
    assert.ok(icons().includes(iconFor(model)), model);
  }
  for (const name of icons()) assert.ok(existsSync(iconFile(name)), name);
  assert.equal(iconFor("LaserWriter"), "lw");
  assert.equal(iconFor("LaserWriter Personal 320"), "lw4600");
  assert.equal(iconFor("LaserWriter Personal NTR"), "plw");
  assert.equal(iconFor(OTHER_APPLETALK), LW_ICON_OTHER);
});

test("the LaserWriters' icons are the firmware's, row for row", () => {
  const core = readFileSync(
    new URL("../../firmware/components/printers/printers_core.c", import.meta.url), "utf8");
  const table = /k_lw_icons\[\] = \{([\s\S]*?)\n\};/.exec(core);
  assert.ok(table, "k_lw_icons");
  const rows = [...table[1].matchAll(/\{ "([^"]*)",\s*"([^"]*)" \}/g)].map((m) => [m[1], m[2]]);
  assert.deepEqual(LW_ICONS, rows);
  assert.equal(/#define LW_ICON_OTHER "([^"]*)"/.exec(core)[1], LW_ICON_OTHER);
});

test("under the printers, a line links to the wiki's supported printers", () => {
  for (const t of [totals(), empty()]) {
    assert.match(renderPage(t), /<a href="https:\/\/github\.com\/wr\/airwriter\/wiki\/Supported-Printers">Supported printers<\/a>/);
  }
  assert.doesNotMatch(renderPage(totals()), /<header><h1>Statistics<\/h1><p>/);
});
