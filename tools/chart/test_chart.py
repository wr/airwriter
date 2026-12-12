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

    def test_a_perfect_print_gets_only_the_lift(self):
        """A print that covers the true tone needs no correcting, only the target's lift
        halfway to MacPalette: every tint asked for less, the lightest for about half."""
        r = run("curves.py", self.p("out.csv"), self.p("tone.h"))
        self.assertEqual(r.returncode, 0, r.stderr)
        for name, t in table(self.p("tone.h")).items():
            self.assertEqual(len(t), 256)
            self.assertEqual((t[0], t[255]), (0, 255))
            self.assertTrue(all(a <= b for a, b in zip(t, t[1:])), name)
            for tint, asked in ((10, 5), (20, 11), (30, 18), (50, 35), (70, 57), (90, 78)):
                got = (255 - t[255 - round(2.55 * tint)]) / 2.55
                self.assertLessEqual(abs(got - asked), 3, (name, tint, got))

    def test_had_takes_the_old_table_into_account(self):
        """A chart printed through a table and measured perfect means that table is right: the
        new one is the old one with the lift, not the lift alone, which would undo it."""
        old = self.p("old.h")
        with open(old, "w") as f:
            f.write("static const uint8_t ribbon_tone[4][256] = {\n")
            for n in NAMES:                               # a darker curve: every tint asked for more
                f.write(f"    [{n}] = {{ " + ", ".join(str(round(255 * (i / 255) ** 1.6)) for i in range(256)) + " },\n")
            f.write("};\n")
        r = run("curves.py", self.p("out.csv"), self.p("new.h"), "--had", old)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(run("curves.py", self.p("out.csv"), self.p("lift.h")).returncode, 0)
        was, lift, now = table(old), table(self.p("lift.h")), table(self.p("new.h"))
        for n in NAMES:
            self.assertLessEqual(max(abs(was[n][l] - v) for l, v in zip(lift[n], now[n])), 6, n)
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

    # black.py against a ribbon made up to rule: black covers a tint t of 1 - lin(1 - t) of the
    # paper, and each shade row darkens by its black as pure - (pure - SOLID) * cover^p, each
    # hue with its own pure colour and p. Yellow's light inks need the most black.
    SOLID = 0.17
    RIBBON = {"red": (0.38, 0.6), "yellow": (0.89, 0.8), "green": (0.43, 0.5), "cyan": (0.55, 0.5),
              "blue": (0.24, 0.4), "magenta": (0.29, 2.0), "skin": (0.55, 0.9), "sky": (0.47, 0.6),
              "leaf": (0.5, 1.2)}

    @classmethod
    def ruled(cls, out, table=None):
        """The chart as that ribbon prints it, through `table` (W-1269's black if None)."""
        sys.path.insert(0, HERE)
        import black
        import numpy as np
        table = table or {n: black.deep() for n, _ in black.HUES}
        colours = dict(black.HUES + black.SOFT)
        cover = lambda k: 1 - float(black.lin(1 - k))
        rows = rows_of(cls.p("out.csv"))
        for r in rows:
            step = int(r["step"]) / 100 if r["step"] else 0
            if r["group"] == "ink" and r["row"] == "K":
                r["lightness"] = f"{1 - (1 - cls.SOLID) * cover(step):.4f}"
            elif r["group"] == "shade":
                pure, p = cls.RIBBON[r["row"]]
                rgb = [round(c * (1 - step)) for c in colours[r["row"]]]
                k = black.black_of(rgb, table)
                y = cls.SOLID if k >= 1 else pure - (pure - cls.SOLID) * cover(k) ** p
                r["lightness"] = f"{y:.4f}"
        with open(out, "w", newline="") as f:
            w = csv.DictWriter(f, rows[0].keys())
            w.writeheader()
            w.writerows(rows)
        return black, np

    def test_black_makes_each_colour_as_dark_as_its_gray(self):
        black, np = self.ruled(self.p("ruled.csv"))
        r = run("black.py", self.p("ruled.csv"), self.p("black.h"))
        self.assertEqual(r.returncode, 0, r.stderr)
        t = black.had(self.p("black.h"))
        cover = lambda k: 1 - float(black.lin(1 - k))
        gray = lambda y: 1 - (1 - self.SOLID) * cover(1 - float(black.enc(y)))
        floor = black.deep()
        for name, colour in black.HUES:
            pure, p = self.RIBBON[name]
            lum = float(black.lin(np.array(colour) / 255) @ black.LUMA)
            self.assertEqual((t[name][0], t[name][255]), (255, 0), name)
            for mx in range(20, 250, 10):
                want = gray(float(black.lin(mx / 255)) * lum)
                if t[name][mx] <= floor[mx] or want >= pure:
                    continue                            # W-1269's black, or none, is enough
                got = pure - (pure - self.SOLID) * cover(t[name][mx] / 255) ** p
                self.assertLessEqual(abs(float(black.lstar(got) - black.lstar(want))), 1.5, (name, mx))
        self.assertGreater(t["yellow"][128], 2 * t["green"][128])
        self.assertTrue(all((t[n] >= floor).all() for n in t))

    def test_black_had_takes_the_old_table_into_account(self):
        """The same ribbon printed through the new table gives the same table back."""
        black, _ = self.ruled(self.p("ruled.csv"))
        run("black.py", self.p("ruled.csv"), self.p("first.h"))
        first = black.had(self.p("first.h"))
        self.ruled(self.p("again.csv"), first)
        r = run("black.py", self.p("again.csv"), self.p("second.h"), "--had", self.p("first.h"))
        self.assertEqual(r.returncode, 0, r.stderr)
        for n, v in black.had(self.p("second.h")).items():
            self.assertLessEqual(int(abs(v - first[n]).max()), 3, n)

    def test_a_black_that_left_no_mark_writes_no_black_table(self):
        self.ruled(self.p("ruled.csv"))
        rows = rows_of(self.p("ruled.csv"))
        for r in rows:
            if r["group"] == "ink" and r["row"] == "K":
                r["lightness"] = "1.0"
        with open(self.p("noblack.csv"), "w", newline="") as f:
            w = csv.DictWriter(f, rows[0].keys())
            w.writeheader()
            w.writerows(rows)
        keep = self.p("keep_black.h")
        with open(keep, "w") as f:
            f.write("as it was\n")
        r = run("black.py", self.p("noblack.csv"), keep)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("K row", r.stderr)
        self.assertEqual(read(keep), "as it was\n")


if __name__ == "__main__":
    unittest.main()
