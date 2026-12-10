#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The print chart's tools against the chart's own picture: a perfect print.

  python3.14 -m unittest tools/chart/test_chart.py
"""
import csv, os, re, subprocess, sys, tempfile, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
NAMES = ("IW_BLACK", "IW_CYAN", "IW_MAGENTA", "IW_YELLOW")


def run(tool, *args):
    return subprocess.run([sys.executable, os.path.join(HERE, tool), *args],
                          capture_output=True, text=True)


def read(path):
    with open(path) as f:
        return f.read()


def rows_of(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def table(path):
    text = read(path)
    return {n: [int(v) for v in re.findall(r"\d+", re.search(r"\[" + n + r"\]\s*=\s*\{([^}]*)\}", text).group(1))]
            for n in NAMES}


class Chart(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        r = run("chart.py", cls.p("chart.urf"), cls.p("chart.png"))
        assert r.returncode == 0, r.stderr
        r = run("measure.py", cls.p("chart.png"), cls.p("chart.json"), cls.p("out"))
        assert r.returncode == 0, r.stderr + r.stdout

    @classmethod
    def p(cls, name):
        return os.path.join(cls.dir.name, name)

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def test_the_reader_reads_the_charts_own_picture(self):
        """Its corner squares are found though touching patches make bigger dark shapes, and
        every patch reads as it was drawn."""
        rows = rows_of(self.p("out.csv"))
        self.assertGreater(len(rows), 200)
        for r in rows:
            if r["group"] != "ink":
                continue
            for c in "rgb":
                self.assertLessEqual(abs(int(r["printed_" + c]) - int(r["asked_" + c])), 3, r["name"])

    def test_a_perfect_print_needs_no_curve(self):
        r = run("curves.py", self.p("out.csv"), self.p("tone.h"))
        self.assertEqual(r.returncode, 0, r.stderr)
        for name, t in table(self.p("tone.h")).items():
            self.assertEqual(len(t), 256)
            self.assertEqual((t[0], t[255]), (0, 255))
            self.assertLessEqual(max(abs(v - i) for i, v in enumerate(t)), 3, name)

    def test_had_takes_the_old_table_into_account(self):
        """A chart printed through a table and measured perfect means that table is right: the
        new one is the old one, not a straight line that would undo it."""
        old = self.p("old.h")
        with open(old, "w") as f:
            f.write("static const uint8_t ribbon_tone[4][256] = {\n")
            for n in NAMES:                               # a darker curve: every tint asked for more
                f.write(f"    [{n}] = {{ " + ", ".join(str(round(255 * (i / 255) ** 1.6)) for i in range(256)) + " },\n")
            f.write("};\n")
        r = run("curves.py", self.p("out.csv"), self.p("new.h"), "--had", old)
        self.assertEqual(r.returncode, 0, r.stderr)
        was, now = table(old), table(self.p("new.h"))
        for n in NAMES:
            self.assertLessEqual(max(abs(a - b) for a, b in zip(was[n], now[n])), 6, n)
        self.assertEqual(run("curves.py", self.p("out.csv"), self.p("new.h"), "--had").returncode, 1)

    def test_an_ink_that_left_no_mark_writes_no_table(self):
        rows = rows_of(self.p("out.csv"))
        for r in rows:
            if r["group"] == "ink" and r["row"] == "C":   # cyan's band came out as paper
                r["printed_r"] = r["printed_g"] = r["printed_b"] = "255"
        with open(self.p("blank.csv"), "w", newline="") as f:
            w = csv.DictWriter(f, rows[0].keys())
            w.writeheader()
            w.writerows(rows)
        keep = self.p("keep.h")
        with open(keep, "w") as f:
            f.write("as it was\n")
        r = run("curves.py", self.p("blank.csv"), keep)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("C's solid patch", r.stderr)
        self.assertEqual(read(keep), "as it was\n")


if __name__ == "__main__":
    unittest.main()
