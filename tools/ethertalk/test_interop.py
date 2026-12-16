#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The board's PAP client against the fake LaserWriter, on this computer
(W-1082). tools/rip/build/lwhost runs the firmware's own EtherTalk link and
PAP client; etpeer.py's LaserWriter answers it over a pipe. Each scenario is
the board's phase 1 in small: lookup, query (binary and hex), print, busy,
paper out, a PostScript error, cancel, a printer that goes silent. Then
etpeer's print-ps sends the fake a query and a page over one connection, as a
Mac's LaserWriter driver does (W-1095). Last, the fake ImageWriter with the
LocalTalk Option Card (W-1090): its status word, an ImageWriter stream arriving
byte for byte, busy, paper out, cancel, a card that never answers the
client's reads, and a page after a job that was cut, however the cut one's
connection ended: led by a resync and a form feed, none of it printed as text,
and after a whole one the page alone. And etpeer's tunnel print to that fake over a wire that loses
packets (W-1275): every byte once, and an end never released is an error.

    make -C tools/rip interop
"""
import asyncio, contextlib, io, os, pathlib, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import etpeer  # noqa: E402

RIP = HERE.parent / "rip" / "build"
NAME = "LaserWriter II NT"
IW_NAME = "ImageWriter II"
FIXTURES = HERE.parent.parent / "fixtures"
failed = 0


def check(cond, what):
    global failed
    if cond:
        print(f"ok  interop {what}")
    else:
        failed += 1
        print(f"FAIL interop {what}")


async def scenario(args, fake_kw=None, during=None, timeout=150, iw=False):
    """Runs lwhost with args against a fresh fake; returns (exit code, its
    stderr lines, the fake). `during(fake, lines)` runs beside them. iw: the
    fake is an ImageWriter with the LocalTalk card, looked up as one."""
    if iw:
        args = args + ["--type", "ImageWriter"]
    proc = await asyncio.create_subprocess_exec(
        RIP / "lwhost", *args, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE)
    pipe = await etpeer.Pipe(proc.stdout, proc.stdin).open()
    fake = (etpeer.ImageWriter(pipe, IW_NAME, **(fake_kw or {})) if iw
            else etpeer.LaserWriter(pipe, NAME, **(fake_kw or {})))
    lines = []

    async def read_err():
        while True:
            line = await proc.stderr.readline()
            if not line:
                return
            lines.append(line.decode(errors="replace").rstrip("\n"))

    async def serve():
        await fake.acquire()
        await fake.serve()

    tasks = [asyncio.create_task(serve()), asyncio.create_task(read_err())]
    if during:
        tasks.append(asyncio.create_task(during(fake, lines)))
    try:
        code = await asyncio.wait_for(proc.wait(), timeout)
    except asyncio.TimeoutError:
        proc.kill()
        code = -1
    await asyncio.sleep(0.2)
    for t in tasks:
        t.cancel()
    return code, lines, fake


class Wire:
    """Two etpeer peers on one wire in this process: each end hears the other."""

    def __init__(self, mac, q, peer_q):
        self.mac, self.q, self.peer_q = mac, q, peer_q

    @staticmethod
    def pair():
        a, b = asyncio.Queue(), asyncio.Queue()
        return Wire(b"B2\x00\x00\x00\x02", a, b), Wire(b"B2\x00\x00\x00\x03", b, a)

    async def open(self):
        return self

    async def send(self, frame):
        self.peer_q.put_nowait(frame)

    async def recv(self, timeout):
        try:
            return await asyncio.wait_for(self.q.get(), timeout)
        except asyncio.TimeoutError:
            return None

    async def close(self):
        pass


async def print_ps_jobs(out, jobs):
    """etpeer's print-ps, a Mac's LaserWriter driver, against the fake
    (W-1095): every job on one connection. Returns what print-ps printed."""
    mac_end, lw_end = Wire.pair()
    fake = etpeer.LaserWriter(lw_end, NAME, out=out)
    mac = etpeer.Mac(mac_end)

    async def serve():
        await fake.acquire()
        await fake.serve()

    task = asyncio.create_task(serve())
    await asyncio.sleep(2.5)                   # the fake has its address
    await mac.acquire()
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        try:
            await asyncio.wait_for(mac.print_ps(NAME, jobs), 60)
        except (asyncio.TimeoutError, SystemExit):
            pass                               # a fake that took one job: the check says so
        await asyncio.sleep(0.5)
    task.cancel()
    return buf.getvalue()


def has(lines, prefix):
    return next((l for l in lines if l.startswith(prefix)), None)


async def wait_for(lines, prefix, seconds=60):
    for _ in range(int(seconds * 20)):
        if has(lines, prefix):
            return True
        await asyncio.sleep(0.05)
    return False


async def main():
    with tempfile.TemporaryDirectory() as t:
        tmp = pathlib.Path(t)
        page = tmp / "page.ps"
        subprocess.run([sys.executable, HERE.parent / "rip" / "test" / "make_fixture.py",
                        tmp / "checker.urf"], check=True, capture_output=True)
        subprocess.run([RIP / "rip", "--in", tmp / "checker.urf", "--printer", "laser",
                        "--ps", page], check=True, capture_output=True)
        data = page.read_bytes()

        code, lines, _ = await scenario(["lookup"])
        check(code == 0 and has(lines, f"found {NAME} "), "lookup finds it")

        code, lines, _ = await scenario(["query", NAME])
        q = has(lines, "query ") or ""
        check(code == 0 and "binary=1" in q and "level=1" in q and "complete=1" in q
              and "product=LaserWriter II NT" in q, f"query: {q}")

        code, lines, _ = await scenario(["query", NAME], {"hex_only": True})
        q = has(lines, "query ") or ""
        check(code == 0 and "binary=0" in q and "complete=1" in q, f"query, hex only: {q}")
        check("start_page=on" in q, "query: it prints a start page")

        # W-1099: the start page job, read back; a password refuses it.
        code, lines, fake = await scenario(["start-page", NAME, "off"])
        q = has(lines, "query ") or ""
        check(code == 0 and "start_page=off" in q and "refused=0" in q and not fake.start_page,
              f"start page off: {q}")
        code, lines, fake = await scenario(["start-page", NAME, "off"], {"password": True})
        q = has(lines, "query ") or ""
        check("start_page=unknown" in q and "refused=1" in q and fake.start_page,
              f"start page, password: {q}")

        out = tmp / "jobs"
        code, lines, fake = await scenario(["print", NAME, str(page)], {"out": out})
        job = out / "job-1.ps"
        check(code == 0 and has(lines, "ended ok") and job.exists() and job.read_bytes() == data,
              f"print: {len(data)} bytes arrive as sent")

        code, lines, _ = await scenario(["print", NAME, str(page)], {"busy": 5})
        check(code == 0 and has(lines, "status status: busy") and has(lines, "ended ok"),
              "busy for 5 s, then prints")

        async def paper(fake, lines):
            await wait_for(lines, "opened")
            await asyncio.sleep(3)
            fake.command("ok")
        big = tmp / "big.ps"
        big.write_bytes(data * 6)
        code, lines, _ = await scenario(["print", NAME, str(big)], {"paper": True}, during=paper)
        check(code == 0 and any("out of paper" in l for l in lines) and has(lines, "ended ok"),
              "paper out says so, and the job finishes once paper is back")

        code, lines, _ = await scenario(["print", NAME, str(page)], {"error": True})
        check(any(l.startswith("output %%[ Error: undefined") for l in lines)
              and has(lines, "ended ok"), "a PostScript error comes back as output")

        out = tmp / "cancel"
        code, lines, _ = await scenario(["print", NAME, str(big), "--cancel-after", "4096"],
                                        {"out": out})
        job = out / "job-1.ps"
        check(code == 0 and has(lines, "ended canceled") and job.exists()
              and len(job.read_bytes()) < len(big.read_bytes()), "cancel: EOF early, a short job")

        async def drop(fake, lines):
            await wait_for(lines, "opened")
            fake.command("drop")           # out of paper from the start: nothing pulled
        code, lines, _ = await scenario(["print", NAME, str(big), "--dead-ms", "5000"],
                                        {"paper": True}, during=drop, timeout=60)
        check(has(lines, "ended dead") is not None, "a printer gone silent ends the job")

        # Its fake takes many jobs a connection, as a real LaserWriter does
        # (W-1095): the driver's query, then the page, then CloseConn.
        out = tmp / "jobs2"
        query = b"%!PS-Adobe-2.0 Query\r%%Title: Query for Laser Prep\r%%EndComments\rtrue =\r"
        said = await print_ps_jobs(out, [query, data])
        check((out / "job-1.ps").exists() and (out / "job-1.ps").read_bytes() == query
              and (out / "job-2.ps").exists() and (out / "job-2.ps").read_bytes() == data
              and "job 2: sent" in said and "closed after 2 jobs" in said,
              "print-ps: a query and a page over one connection, each its own job")

        await imagewriter(tmp)
        await tunnel_print(tmp)

    sys.exit(1 if failed else 0)


async def imagewriter(tmp):
    """W-1090: the board's PAP client prints an ImageWriter stream to the fake card."""
    small = (FIXTURES / "checker.expected.bin").read_bytes()
    big = tmp / "big.iw"
    big.write_bytes((FIXTURES / "ios-20260804-232652.expected.bin").read_bytes())

    code, lines, _ = await scenario(["lookup"], iw=True)
    check(code == 0 and has(lines, f"found {IW_NAME} "), "ImageWriter: lookup finds it")

    code, lines, _ = await scenario(["status", IW_NAME], iw=True)
    check(code == 0 and has(lines, "word 0x0080"), "ImageWriter: its word, a colour ribbon, ready")
    code, lines, _ = await scenario(["status", IW_NAME], {"colour": False}, iw=True)
    check(has(lines, "word 0x0000") is not None, "ImageWriter: a black ribbon")

    out = tmp / "iw"
    code, lines, _ = await scenario(["print", IW_NAME, str(FIXTURES / "checker.expected.bin")],
                                    {"out": out}, iw=True)
    job = out / "job-1.iw"
    check(code == 0 and has(lines, "ended ok") and job.exists() and job.read_bytes() == small,
          f"ImageWriter: the checker's {len(small)} bytes arrive as sent")

    code, lines, _ = await scenario(["print", IW_NAME, str(big)], {"out": tmp / "iwbusy"},
                                    during=lambda f, l: busy_once(f), iw=True)
    check(code == 0 and has(lines, "word 0x8080") and has(lines, "ended ok")
          and (tmp / "iwbusy" / "job-1.iw").read_bytes() == big.read_bytes(),
          "ImageWriter: busy with another Mac's job, then prints")

    async def paper(fake, lines):
        await wait_for(lines, "opened")
        await asyncio.sleep(3)
        fake.command("ok")
    out = tmp / "iwpaper"
    fake_kw = {"out": out}
    code, lines, fake = await scenario(["print", IW_NAME, str(big)], fake_kw,
                                       during=lambda f, l: (f.command("paper"), paper(f, l))[1],
                                       iw=True)
    check(code == 0 and has(lines, "ended ok") and (out / "job-1.iw").read_bytes() == big.read_bytes(),
          "ImageWriter: out of paper holds the job, which finishes once paper is back")

    out = tmp / "iwcancel"
    code, lines, _ = await scenario(["print", IW_NAME, str(big), "--cancel-after", "4096"],
                                    {"out": out}, iw=True)
    job = out / "job-1.iw"
    check(code == 0 and has(lines, "ended canceled") and job.exists()
          and len(job.read_bytes()) < len(big.read_bytes()), "ImageWriter: cancel ends it short")

    # The next job after one: the card gives the printer one stream, so a strip the first
    # left unfinished would take the second's start for its dots and print the rest as text.
    page = FIXTURES / "colour.expected.bin"
    lead = bytes(1280) + b".\x18\x0c"
    async def two(args, out, kw=None, during=None):
        code, lines, fake = await scenario(["print", IW_NAME, str(page), "--then", str(page)] + args,
                                           {"out": out, **(kw or {})}, during=during, iw=True)
        job = out / "job-2.iw"
        return (code, lines, fake, (out / "job-1.iw").read_bytes() if job.exists() else b"",
                job.read_bytes() if job.exists() else b"")

    async def again(fake, lines):                  # ready once more when the first job is over
        await wait_for(lines, "ended canceled")
        fake.command("ok")

    def mid_strip(job):
        p = etpeer.Paper()
        p.feed(job)
        return 0 < len(job) < page.stat().st_size and p.owed > 0

    code, lines, fake, first, second = await two([], tmp / "iwtwo")
    check(code == 0 and first == second == page.read_bytes() and not fake.paper.text,
          "ImageWriter: a page after a whole one is the page alone")
    code, lines, fake, first, second = await two(["--cancel-after", "4096"], tmp / "iwcut")
    check(code == 0 and has(lines, "ended canceled") and has(lines, "ended ok") and mid_strip(first)
          and second == lead + page.read_bytes() and not fake.paper.text,
          "ImageWriter: a page after a canceled one is a resync, a form feed and the page")
    code, lines, fake, first, second = await two(["--cancel-after", "4096"], tmp / "iwheld",
                                                 {"hold": 4096}, again)
    check(code == 0 and any("asked for nothing in 10 s" in l for l in lines) and has(lines, "ended ok")
          and mid_strip(first) and second == lead + page.read_bytes() and not fake.paper.text,
          "ImageWriter: and after one canceled while the printer asked for nothing")

    # A card that never answers the client's reads: the job still ends, 30 s after its EOF.
    out = tmp / "iwmute"
    code, lines, _ = await scenario(["print", IW_NAME, str(FIXTURES / "checker.expected.bin")],
                                    {"out": out, "mute": True}, iw=True)
    check(code == 0 and has(lines, "ended ok") and (out / "job-1.iw").read_bytes() == small,
          "ImageWriter: a card that never answers reads still ends the job")


class Lossy(Wire):
    """One end of a wire that loses the datagrams lose(ddp) picks, as Wi-Fi does. late(ddp)
    returns a test for a later datagram: a second copy is sent after the first that passes."""

    def __init__(self, mac, q, peer_q, lose, late=None):
        super().__init__(mac, q, peer_q)
        self.lose, self.late, self.held = lose, late or (lambda d: None), None

    async def send(self, frame):
        ddp = frame[22:]                       # Ethernet, 802.2 and SNAP, then DDP
        if not self.lose(ddp):
            self.peer_q.put_nowait(frame)
        if self.held and self.held[1](ddp):
            self.peer_q.put_nowait(self.held[0])
            self.held = None
        elif not self.held:
            after = self.late(ddp)
            if after:
                self.held = (frame, after)


def atp_of(d, kind, fn=None):
    """d is an ATP packet of kind (TREQ, TRESP, TREL) and, if fn, that PAP function."""
    return (d[12] == etpeer.DDP_ATP and d[13] & 0xC0 == kind
            and (fn is None or d[18] == fn))


async def tunnel(out, data, mac_loses, fake_loses, fake_late=None):
    """etpeer's tunnel print of data to the fake card over a lossy wire, on the board's own
    timers scaled to a tenth: the card asks again after 1.5 s and drops a quiet connection
    after 6, and tunnel print holds the end for 6.5. Returns what it printed, and its exit
    message if it gave up."""
    a, b = asyncio.Queue(), asyncio.Queue()
    mac_end = Lossy(b"B2\x00\x00\x00\x02", a, b, mac_loses)
    iw_end = Lossy(b"B2\x00\x00\x00\x03", b, a, fake_loses, fake_late)
    fake, mac = etpeer.ImageWriter(iw_end, IW_NAME, out=out), etpeer.Mac(mac_end)
    fake.PULL_RETRY, fake.IDLE_CLOSE, mac.EOF_HOLD = 1.5, 6.0, 6.5

    async def serve():
        await fake.acquire()
        await fake.serve()

    task = asyncio.create_task(serve())
    await asyncio.sleep(2.5)                   # the fake has its address
    await mac.acquire()
    async def send():
        # Caught in here: before Python 3.12 wait_for runs this as a task of its own, and a
        # SystemExit from a task leaves the event loop.
        try:
            await mac.print_file(data)
        except SystemExit as e:
            return str(e)
        return None

    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        gave_up = await asyncio.wait_for(send(), 120)
        await asyncio.sleep(0.5)
    task.cancel()
    return buf.getvalue(), gave_up


async def tunnel_print(tmp):
    """W-1275: tunnel print answers a read the card asks again with the same bytes, and holds
    the job's end until the card releases it."""
    data = (FIXTURES / "ios-20260804-232652.expected.bin").read_bytes()
    lost = {"data": 0, "end": 0, "retry": 0}
    asked = set()

    def mac_loses(d):                          # the third answer, and the end's first
        if not atp_of(d, etpeer.TRESP, etpeer.PAP_DATA):
            return False
        if d[19]:
            lost["end"] += 1
            return lost["end"] == 1
        lost["data"] += 1
        return lost["data"] == 3

    def card_loses(d):                         # and the card's first time asking for it again
        if not atp_of(d, etpeer.TREQ, etpeer.PAP_SEND_DATA):
            return False
        tid = d[15:17]
        again = tid in asked
        asked.add(tid)
        if again and lost["end"] == 1 and not lost["retry"]:
            lost["retry"] = 1
            return True
        return False
    def card_late(d):                          # its fifth ask, again after its sixth
        if not atp_of(d, etpeer.TREQ, etpeer.PAP_SEND_DATA):
            return None
        lost["asks"] = lost.get("asks", 0) + 1
        if lost["asks"] == 5:
            lost["late"] = d[19:21]
            return lambda e: atp_of(e, etpeer.TREQ, etpeer.PAP_SEND_DATA) and e[19:21] != d[19:21]
        return None
    out = tmp / "tunnel"
    said, gave_up = await tunnel(out, data, mac_loses, card_loses, card_late)
    job = out / "job-1.iw"
    check(gave_up is None and lost["retry"] == 1 and job.exists() and job.read_bytes() == data
          and "2 answers lost on the way and sent again" in said and f"sent {len(data)} bytes" in said,
          "tunnel print: an answer lost mid-job, an ask arriving again late, and the end's "
          "answer with the card's next ask: every byte once, in order")

    out = tmp / "tunnel-unreleased"
    said, gave_up = await tunnel(out, data, lambda d: False, lambda d: atp_of(d, etpeer.TREL))
    check(gave_up is not None and "never released" in gave_up and "timed out" in said
          and "sent " not in said,
          "tunnel print: an end the card never releases, the card gone by then, is an error")


async def busy_once(fake):
    """Busy (another Mac's job) as the board first opens: its OpenConn hears the word."""
    fake.command("busy 8")


if __name__ == "__main__":
    asyncio.run(main())
