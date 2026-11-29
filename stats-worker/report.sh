#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The numbers that stay off the public page: failed jobs by model and reason,
# and AppleTalk product names that models.js doesn't list. Reads only.
#
#   ./report.sh           the deployed database
#   ./report.sh --local   wrangler dev's database on this machine
set -e
cd "$(dirname "$0")"
where="${1:---remote}"
case "$where" in --remote|--local) ;; *) echo "usage: $0 [--local]" >&2; exit 2 ;; esac

q() {
    echo
    echo "$1"
    npx wrangler d1 execute airwriter_stats "$where" --command "$2"
}

q "Failed jobs, by model and reason, beside the jobs that finished" "
SELECT f.model, f.conn, f.reason, SUM(f.count) AS failed,
       (SELECT COALESCE(SUM(p.done), 0) FROM printer_daily p
         WHERE p.model = f.model AND p.conn = f.conn) AS done
  FROM failed_daily f
 GROUP BY f.model, f.conn, f.reason
 ORDER BY f.model, f.conn, failed DESC"

q "Failed jobs in the last 30 days" "
SELECT model, conn, reason, SUM(count) AS failed
  FROM failed_daily
 WHERE day >= CAST(strftime('%s', 'now') AS INTEGER) / 86400 - 29
 GROUP BY model, conn, reason
 ORDER BY failed DESC"

q "AppleTalk product names not in models.js, by reports" "
SELECT name, SUM(count) AS reports, MIN(day) AS first_day, MAX(day) AS last_day
  FROM unlisted_daily
 GROUP BY name
 ORDER BY reports DESC"
