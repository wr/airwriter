// SPDX-License-Identifier: GPL-3.0-or-later
//
// AirWriter's anonymous statistics: a Cloudflare Worker.
//
//   POST /ingest          an AirWriter's counts since its last report
//   GET  /api/stats.json  the public totals
//
// and, on airwriter.wells.ee, the page people read (W-1231):
//
//   GET  /stats           the public totals as a page (page.js)
//   GET  /img/*           its pictures, which Cloudflare serves from public/
//                         (assets.mjs) before a request reaches this Worker
//   GET  /                the shop's AirWriter page, until the landing page is here
//
// The two hostnames share nothing else: /ingest answers only on the first,
// where Cloudflare's rate limit is.
//
// What it keeps is a counter a day and nothing else (schema.sql). It reads two
// request headers, content-type and content-length, and never the sender's
// address or any other. It logs nothing from a report. Nothing ties one report
// to another. The counting is in count.js.

import {
  MAX_BODY, dayNumber, weekStart, monthStart, validate, statements,
} from "./count.js";
import { renderPage } from "./page.js";

const SITE_HOST = "airwriter.wells.ee";
const SITE_ORIGIN = "https://" + SITE_HOST;
const SHOP = "https://shop.wells.ee/products/airwriter";
// `wrangler dev` answers every route on one host.
const LOCAL = new Set(["localhost", "127.0.0.1"]);
const DAY_MS = 86_400_000;

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    const local = LOCAL.has(url.hostname);
    if (url.hostname === SITE_HOST || local) {
      const read = request.method === "GET" || request.method === "HEAD";
      if (read && (url.pathname === "/stats" || url.pathname === "/stats/")) {
        return page(env);
      }
      if (read && url.pathname === "/" && !local) return Response.redirect(SHOP, 302);
      if (!local) return new Response("Not found", { status: 404 });
    }
    if (request.method === "POST" && url.pathname === "/ingest") {
      return ingest(request, env);
    }
    if (request.method === "GET" && url.pathname === "/api/stats.json") {
      return stats(env);
    }
    return new Response("Not found", { status: 404 });
  },
};

// ---- ingest --------------------------------------------------------------

async function ingest(request, env) {
  // JSON only. A web page elsewhere can't send this type without asking first,
  // and that question gets a 404, so browsers can't be made to post here.
  const type = request.headers.get("content-type") || "";
  if (!/^application\/json\b/i.test(type)) {
    return new Response("JSON only", { status: 415 });
  }
  // Refuse a long body before reading it when the sender gives a length; the
  // check after reading covers one sent in chunks.
  const declared = Number(request.headers.get("content-length"));
  if (Number.isFinite(declared) && declared > MAX_BODY) {
    return new Response("Too large", { status: 413 });
  }
  const raw = await request.arrayBuffer();
  if (raw.byteLength > MAX_BODY) return new Response("Too large", { status: 413 });

  let body;
  try { body = JSON.parse(new TextDecoder().decode(raw)); }
  catch { return new Response("Bad JSON", { status: 400 }); }
  // On a bench only (BENCH=1 in a local .dev.vars, never deployed): a dev
  // build's version, v0.6.0-3-gabc1234-dirty, is read as its release's, so a
  // board on the bench can be watched reporting to `wrangler dev`.
  if (env.BENCH === "1" && body && typeof body.fw === "string") {
    body.fw = body.fw.replace(/^(v\d+\.\d+\.\d+)-.*$/, "$1");
  }
  const checked = validate(body);
  if (!checked.ok) return new Response("Bad report", { status: 400 });

  const day = dayNumber(Date.now());
  try {
    await env.DB.batch(
      statements(checked.report, day).map((s) => env.DB.prepare(s.sql).bind(...s.args))
    );
  } catch {
    return new Response("Store error", { status: 500 });
  }
  return new Response(JSON.stringify({ day }), {
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}

// ---- stats ---------------------------------------------------------------

async function stats(env) {
  return new Response(JSON.stringify(await totals(env), null, 2), {
    headers: {
      "Content-Type": "application/json; charset=utf-8",
      "Cache-Control": "public, max-age=300",
      "Access-Control-Allow-Origin": SITE_ORIGIN,
    },
  });
}

// The page is the same totals, drawn here: no script on it, and nothing for
// it to load.
async function page(env) {
  return new Response(renderPage(await totals(env)), {
    headers: {
      "Content-Type": "text/html; charset=utf-8",
      "Cache-Control": "public, max-age=300",
      "Content-Security-Policy":
        "default-src 'none'; img-src 'self'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
      "X-Content-Type-Options": "nosniff",
      "Referrer-Policy": "no-referrer",
    },
  });
}

async function totals(env) {
  const day = dayNumber(Date.now());
  const weekLo = weekStart(day);
  const monthLo = monthStart(day);

  const [totals, printers, dims] = await env.DB.batch([
    env.DB.prepare(
      `SELECT
         COALESCE(SUM("new"), 0) ever,
         COALESCE(SUM(CASE WHEN day >= ?1 THEN weekly END), 0) week,
         COALESCE(SUM(CASE WHEN day >= ?2 THEN monthly END), 0) month,
         COALESCE(SUM(pages), 0) pages,
         COALESCE(SUM(jobs), 0) jobs
       FROM totals_daily`
    ).bind(weekLo, monthLo),
    env.DB.prepare(
      `SELECT model, conn, SUM(boards) boards, SUM(pages) pages, SUM(done) jobs
       FROM printer_daily
       GROUP BY model, conn HAVING SUM(pages) > 0 OR SUM(done) > 0
       ORDER BY pages DESC, jobs DESC, model, conn`
    ),
    // Boards are this month's. Versions are one day's, the last full day with a
    // report: today's are still coming in, and two days would count an
    // AirWriter twice. After 30 days with no report there are none.
    env.DB.prepare(
      `SELECT kind, value, SUM(count) count FROM dim_daily
       WHERE (kind = 'board' AND day >= ?1)
          OR (kind = 'fw' AND day = (SELECT MAX(day) FROM dim_daily
                WHERE kind = 'fw' AND day < ?2 AND day >= ?2 - 30))
       GROUP BY kind, value ORDER BY count DESC, value`
    ).bind(monthLo, day),
  ]);

  const t = totals.results[0] || {};
  const iso = (d) => new Date(d * DAY_MS).toISOString().slice(0, 10);
  const dim = (kind) => dims.results
    .filter((r) => r.kind === kind)
    .map((r) => ({ value: r.value, count: r.count }));

  return {
    generatedAt: new Date().toISOString(),
    // AirWriters that sent a report in this UTC month and week so far (weeks
    // start on Monday), and ever.
    airwriters: {
      month: { month: iso(monthLo).slice(0, 7), count: t.month || 0 },
      week: { weekStart: iso(weekLo), count: t.week || 0 },
      allTime: t.ever || 0,
    },
    // All time. `jobs` is jobs that finished.
    pages: t.pages || 0,
    jobs: t.jobs || 0,
    models: new Set(printers.results.map((r) => r.model)).size,
    // All time, most pages first. `boards`: AirWriters that have printed on it.
    printers: printers.results.map((r) => ({
      model: r.model, conn: r.conn, boards: r.boards, pages: r.pages, jobs: r.jobs,
    })),
    // AirWriters by firmware version on the last full day with a report, and
    // this month's by board, each alone.
    versions: dim("fw"),
    boards: dim("board"),
  };
}
