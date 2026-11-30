// SPDX-License-Identifier: GPL-3.0-or-later
//
// The public page, airwriter.wells.ee/stats: stats.json's totals as HTML. Pure,
// so node --test can draw it. It runs no script and loads nothing: the Worker
// draws the numbers into the markup, and the page's policy (index.js) refuses
// everything but its own inline style.

const REPO = "https://github.com/wr/airwriter/tree/main";
const SHOP = "https://shop.wells.ee/products/airwriter";

const CONN = { port: "Printer port", appletalk: "AppleTalk" };
const BOARD = { "rev-a": "Rev A", "2026.11": "2026.11", "2026.11-lc": "LC", other: "Other" };

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => (
  { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]
));
const num = (n) => (Number.isFinite(n) ? Math.max(0, Math.trunc(n)) : 0);
const fmt = (n) => num(n).toLocaleString("en-US");
// "1 page printed", "2 pages printed": the label without its number.
const label = (n, one, many) => (num(n) === 1 ? one : many);

const CSS = `
@font-face{font-family:"AW Garamond";font-weight:300;src:local("Apple Garamond Light"),local("AppleGaramond-Light")}
:root{--room:#131314;--gold:#d6ad63;--chalk:#ece7dc;--dim:#8d877b;--line:rgba(236,231,220,.14);
--serif:"AW Garamond","Apple Garamond","EB Garamond",Garamond,"Hoefler Text",Georgia,serif;--sans:"Helvetica Neue",Helvetica,Arial,sans-serif}
*{box-sizing:border-box}
body{margin:0;background:var(--room);color:var(--chalk);font:300 clamp(1.15rem,1.05rem + .4vw,1.4rem)/1.42 var(--serif);-webkit-font-smoothing:antialiased}
main{max-width:1040px;margin:0 auto;padding:clamp(40px,8vw,104px) clamp(20px,5vw,72px)}
h1,h2,h3{font-weight:300;color:var(--gold);margin:0;letter-spacing:-.012em;text-wrap:balance}
h1{font-size:clamp(2.6rem,1.4rem + 6vw,6rem);line-height:.95}
h2{font-size:clamp(1.9rem,1.4rem + 2vw,3rem);margin:0 0 .5em}
h3{font-size:1.5rem;margin:0 0 .5em}
.small{font:italic .9375rem/1.35 var(--sans);color:var(--dim)}
.small b{font-weight:400;color:var(--chalk)}
.home{display:inline-block;margin:0 0 28px}
.tiles{display:grid;grid-template-columns:repeat(3,1fr);gap:clamp(16px,4vw,48px);margin:clamp(36px,6vw,72px) 0;border-top:1px solid var(--line);border-bottom:1px solid var(--line);padding:clamp(24px,4vw,44px) 0}
.tiles b{display:block;font-weight:300;font-size:clamp(2.6rem,1.6rem + 5vw,5.5rem);line-height:1;font-variant-numeric:lining-nums tabular-nums}
section{margin:0 0 clamp(48px,8vw,96px)}
table{width:100%;border-collapse:collapse}
th{font:italic .8rem var(--sans);color:var(--dim);text-align:right;padding:0 0 10px;font-weight:400}
th:first-child{text-align:left}
td{padding:12px 0;border-top:1px solid var(--line);vertical-align:middle}
td.m small{display:block;font:italic .8rem var(--sans);color:var(--dim)}
td.n{text-align:right;font-variant-numeric:lining-nums tabular-nums;padding-left:20px;white-space:nowrap}
td.b{width:32%;padding-left:24px}
td.b i{display:block;height:8px;border-radius:4px;background:var(--gold);min-width:3px}
.two{display:grid;grid-template-columns:1fr 1fr;gap:clamp(28px,6vw,80px)}
.d{display:grid;grid-template-columns:5.5em 1fr 3em;gap:12px;align-items:center;padding:7px 0;font:1rem var(--sans)}
.d i{height:8px;border-radius:4px;background:var(--line);overflow:hidden}
.d b{display:block;height:100%;background:var(--chalk)}
.d em{font-style:normal;text-align:right;color:var(--dim);font-variant-numeric:tabular-nums}
ul{margin:0;padding:0 0 0 1.1em}
li{margin:0 0 .3em}
a{color:inherit}
a:focus-visible{outline:2px solid var(--gold);outline-offset:3px}
@media(max-width:640px){.tiles{grid-template-columns:1fr;gap:22px}.two{grid-template-columns:1fr}td.b{display:none}}
`.trim();

function printers(rows) {
  if (!rows.length) return `<p class=small>No reports yet.</p>`;
  const most = Math.max(1, ...rows.map((r) => num(r.pages)));
  const body = rows.map((r) => {
    const width = ((100 * num(r.pages)) / most).toFixed(1);
    return `<tr><td class=m>${esc(r.model)}<small>${esc(CONN[r.conn] || "")}</small></td>`
      + `<td class=n>${fmt(r.boards)}</td><td class=n>${fmt(r.pages)}</td>`
      + `<td class=b>${num(r.pages) ? `<i style="width:${width}%"></i>` : ""}</td></tr>`;
  }).join("");
  return `<table><tr><th>Model</th><th>AirWriters</th><th>Pages</th><th></th></tr>${body}</table>`;
}

// One AirWriter in each: shares of this month's AirWriters.
function shares(title, rows, name) {
  const total = rows.reduce((sum, r) => sum + num(r.count), 0);
  if (!total) return "";
  const body = rows.filter((r) => num(r.count)).map((r) => {
    const pct = Math.round((100 * num(r.count)) / total);
    return `<div class=d><span>${esc(name(r.value))}</span><i><b style="width:${pct}%"></b></i><em>${pct}%</em></div>`;
  }).join("");
  return `<div><h3>${title}</h3>${body}</div>`;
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
    + `<meta name=color-scheme content=dark>`
    + `<meta name=description content="Which vintage Apple printers AirWriters are printing on, counted from anonymous daily reports.">`
    + `<title>AirWriter, by the numbers</title><style>${CSS}</style><main>`
    + `<a class="small home" href="${SHOP}">AirWriter</a>`
    + `<h1>AirWriter, by the numbers.</h1>`
    + `<p class=small style="margin-top:18px">Updates daily</p>`
    + `<div class=tiles>`
    + `<div><b>${fmt(month)}</b><span class=small>${label(month, "AirWriter", "AirWriters")} printing this month</span></div>`
    + `<div><b>${fmt(t?.pages)}</b><span class=small>${label(t?.pages, "page", "pages")} printed</span></div>`
    + `<div><b>${fmt(t?.models)}</b><span class=small>${label(t?.models, "printer model", "printer models")} in use</span></div>`
    + `</div>`
    + `<section><h2>Printers</h2>${printers(rows)}</section>`
    + (dims ? `<section class=two>${dims}</section>` : "")
    + `<section><h2>What’s shared</h2><div class=two>`
    + `<div><h3>Shared</h3><ul><li>Each printer’s model and how it connects</li>`
    + `<li>Pages printed and jobs finished</li>`
    + `<li>Jobs that failed, and why (out of paper, a jam…)</li>`
    + `<li>AirWriter’s version and board</li></ul></div>`
    + `<div><h3>Never shared</h3><ul><li>Names: yours, your printers’, your network’s</li>`
    + `<li>Addresses, serial numbers or any ID</li><li>The log</li>`
    + `<li>Anything about what you print</li></ul></div></div>`
    + `<p class=small style="margin-top:28px;max-width:60ch">Sent about once a day. Switch it off in setup, or any time in <b>About</b> on the settings page. `
    + `<a href="${REPO}/firmware/components/stats">The code that sends it</a> and <a href="${REPO}/stats-worker">the server that counts it</a> are both on GitHub.</p>`
    + `</section></main></html>`;
}
