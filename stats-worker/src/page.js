// SPDX-License-Identifier: GPL-3.0-or-later
//
// The public page, airwriter.wells.ee/stats: stats.json's totals as HTML. Pure,
// so node --test can draw it. It runs no script: the Worker draws the numbers
// into the markup, and the page's policy (index.js) refuses everything but its
// own inline style and its own pictures (/img, which assets.mjs fills).

import { iconFor } from "../models.js";

const GITHUB = "https://github.com/wr/airwriter";
const WIKI = GITHUB + "/wiki";
const SHOP = "https://shop.wells.ee/products/airwriter";

const BOARD = { "rev-a": "Rev A", "2026.11": "2026.11", "2026.11-lc": "LC", other: "Other" };

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => (
  { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]
));
const num = (n) => (Number.isFinite(n) ? Math.max(0, Math.trunc(n)) : 0);
const fmt = (n) => num(n).toLocaleString("en-US");
// "1 page printed", "2 pages printed": the label without its number.
const label = (n, one, many) => (num(n) === 1 ? one : many);

const CSS = `
:root{color-scheme:light dark;--bg:#f5f5f3;--group:#fff;--line:rgba(40,40,35,.12);--fg:#1c1c1a;--fg2:#666662;--bar:#3a3a38;--track:#e4e4e0;
--shadow:0 1px 2px rgba(30,30,25,.07),0 0 0 .5px rgba(30,30,25,.08);
--font:-apple-system,BlinkMacSystemFont,"SF Pro Text","Helvetica Neue","Segoe UI",Roboto,sans-serif;
--display:"Apple Garamond","Hoefler Text",Garamond,Georgia,serif}
@media(prefers-color-scheme:dark){:root{--bg:#1d1d1d;--group:#2c2c2c;--line:rgba(235,235,235,.10);--fg:#efefed;--fg2:#a0a09d;--bar:#d8d8d5;--track:#3d3d3c;--shadow:0 0 0 .5px rgba(255,250,235,.07)}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font:400 15px/1.4 var(--font);-webkit-font-smoothing:antialiased}
main{max-width:660px;margin:0 auto;padding:20px 20px 48px;display:flex;flex-direction:column;gap:20px}
a{color:inherit}
a:focus-visible{outline:2px solid var(--fg);outline-offset:3px;border-radius:3px}
nav{display:flex;align-items:center;gap:18px;font-size:14px}
nav a{color:var(--fg2);text-decoration:none}
nav a:hover{color:var(--fg);text-decoration:underline}
nav .home{margin-right:auto;display:flex;align-items:center;gap:10px;font:300 26px/1 var(--display);color:var(--fg)}
nav .home:hover{text-decoration:none}
nav .home img{width:35px;height:60px}
header{padding:14px 0 2px}
h1{margin:0;font:300 30px/1.1 var(--display);text-wrap:balance}
h2{margin:0 0 8px 14px;font:600 13px/1.2 var(--font);color:var(--fg2)}
.box{background:var(--group);border-radius:12px;box-shadow:var(--shadow);overflow:hidden}
.tiles{display:grid;grid-template-columns:repeat(3,1fr)}
.tiles div{padding:14px}
.tiles div+div{border-left:1px solid var(--line)}
.tiles b{display:block;font:300 34px/1.1 var(--display);font-variant-numeric:lining-nums tabular-nums}
.small{font-size:13px;color:var(--fg2)}
p.small{margin:0 14px}
.box+p.small{margin-top:8px}
table{width:100%;border-collapse:collapse}
th{font:400 12px var(--font);color:var(--fg2);text-align:right;padding:9px 14px 7px}
th:first-child{text-align:left}
td{padding:9px 14px;border-top:1px solid var(--line);vertical-align:middle}
td.m div{display:flex;align-items:center;gap:10px}
td.m img{flex:none;width:32px;height:32px;image-rendering:pixelated}
td.n{text-align:right;font-variant-numeric:tabular-nums;white-space:nowrap}
td.b{width:26%;padding-left:0}
td.b i{display:block;height:6px;border-radius:3px;background:var(--bar);min-width:3px}
.two{display:grid;grid-template-columns:1fr 1fr;gap:20px}
.d{display:grid;grid-template-columns:4.5em 1fr 2.6em;gap:10px;align-items:center;padding:9px 14px}
.d+.d{border-top:1px solid var(--line)}
.d i{height:6px;border-radius:3px;background:var(--track);overflow:hidden}
.d b{display:block;height:100%;background:var(--bar)}
.d em{font-style:normal;text-align:right;color:var(--fg2);font-variant-numeric:tabular-nums}
@media(max-width:560px){.tiles div{padding:12px 10px}.tiles b{font-size:28px}.tiles .small{display:block;font-size:12px}.two{grid-template-columns:1fr}td.b,th:last-child{display:none}}
`.trim();

// One row per model, most pages first: an ImageWriter II on the port and one
// on its LocalTalk card are the same printer to a reader.
function byModel(rows) {
  const m = new Map();
  for (const r of rows) {
    const e = m.get(r.model);
    if (!e) { m.set(r.model, { ...r }); continue; }
    e.boards = num(e.boards) + num(r.boards);
    e.pages = num(e.pages) + num(r.pages);
    e.jobs = num(e.jobs) + num(r.jobs);
  }
  return [...m.values()].sort((a, b) => num(b.pages) - num(a.pages) || num(b.jobs) - num(a.jobs));
}

function printers(all) {
  const rows = byModel(all);
  if (!rows.length) return `<p class=small>No reports yet.</p>`;
  const most = Math.max(1, ...rows.map((r) => num(r.pages)));
  const body = rows.map((r) => {
    const width = ((100 * num(r.pages)) / most).toFixed(1);
    return `<tr><td class=m><div><img src="/img/${iconFor(r.model)}.png" width=32 height=32 alt="">${esc(r.model)}</div></td>`
      + `<td class=n>${fmt(r.boards)}</td><td class=n>${fmt(r.pages)}</td>`
      + `<td class=b>${num(r.pages) ? `<i style="width:${width}%"></i>` : ""}</td></tr>`;
  }).join("");
  return `<div class=box><table><tr><th>Model</th><th>Devices</th><th>Pages</th><th></th></tr>${body}</table></div>`;
}

// One AirWriter in each: shares of this month's AirWriters.
function shares(title, rows, name) {
  const total = rows.reduce((sum, r) => sum + num(r.count), 0);
  if (!total) return "";
  const body = rows.filter((r) => num(r.count)).map((r) => {
    const pct = Math.round((100 * num(r.count)) / total);
    return `<div class=d><span>${esc(name(r.value))}</span><i><b style="width:${pct}%"></b></i><em>${pct}%</em></div>`;
  }).join("");
  return `<section><h2>${title}</h2><div class=box>${body}</div></section>`;
}

// `t` is stats.json's object (index.js's totals()).
export function renderPage(t) {
  const month = num(t?.airwriters?.month?.count);
  const rows = Array.isArray(t?.printers) ? t.printers : [];
  const dims = [
    shares("Version", Array.isArray(t?.versions) ? t.versions : [], (v) => v),
    shares("Board", Array.isArray(t?.boards) ? t.boards : [], (v) => BOARD[v] || "Other"),
  ].join("");

  return `<!doctype html><html lang=en><meta charset=utf-8>`
    + `<meta name=viewport content="width=device-width,initial-scale=1">`
    + `<meta name=color-scheme content="light dark">`
    + `<meta name=description content="Which vintage Apple printers AirWriters are printing on, counted from anonymous daily reports.">`
    + `<title>AirWriter statistics</title><style>${CSS}</style><main>`
    + `<nav><a class=home href="${SHOP}"><img src="/img/airwriter.webp" width=35 height=60 alt="">AirWriter</a>`
    + `<a href="${SHOP}">Shop</a><a href="${WIKI}">Wiki</a><a href="${GITHUB}">GitHub</a></nav>`
    + `<header><h1>Statistics</h1></header>`
    + `<div class="box tiles">`
    + `<div><b>${fmt(month)}</b><span class=small>${label(month, "AirWriter", "AirWriters")} printing this month</span></div>`
    + `<div><b>${fmt(t?.pages)}</b><span class=small>${label(t?.pages, "page", "pages")} printed</span></div>`
    + `<div><b>${fmt(t?.models)}</b><span class=small>${label(t?.models, "printer model", "printer models")} in use</span></div>`
    + `</div>`
    + `<section><h2>Printers</h2>${printers(rows)}`
    + `<p class=small><a href="${WIKI}/Supported-Printers">Supported printers</a> are listed in the wiki.</p></section>`
    + (dims ? `<div class=two>${dims}</div>` : "")
    + `<p class=small>Anonymous counts from AirWriters with <b>Share anonymous statistics</b> on. `
    + `<a href="${GITHUB}/tree/main/stats-worker#readme">What’s counted</a></p>`
    + `</main></html>`;
}
