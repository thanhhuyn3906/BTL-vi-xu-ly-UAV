"""Dau-cuoi: sim + tools/uav4_host.py (docs/DAC-TA.md muc 10). Ma 77 = bo qua.
Dung: test_e2e.py <uav4_sim.exe> <uav4_host.py> <thu muc tam> [--day-du]"""
import codecs
import os
import pathlib
import re
import select
import socket
import statistics
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

sys.dont_write_bytecode = True
from simlib import STATUS_RE, STOP4, Client, Sim, check, done

CSV_HEAD = "pc_time_s,board_ms,state,link,set1,set2,set3,set4,out1,out2,out3,out4,rpm,fs,rxerr"
KNOWN = re.compile(r"PING|STATUS|ARM|DISARM|RESET|STOP|HELP|!|(THROTTLE|UP|DOWN) \d+|SET M\d \d+|"
                   r"CAL (BEGIN|HIGH) M\d|CAL LOW")
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
# bat lai Ctrl+C (tien trinh cha co the da tat) roi chay cong cu nhu binh thuong
CTRL_WRAP = ("import ctypes,runpy,sys; ctypes.windll.kernel32.SetConsoleCtrlHandler(None,0); "
             "sys.argv=sys.argv[1:]; runpy.run_path(sys.argv[0], run_name='__main__')")
CTRL_SEND = ("import ctypes,sys; k=ctypes.windll.kernel32; k.FreeConsole(); assert k.AttachConsole(int(sys.argv[1])); "
             "k.SetConsoleCtrlHandler(None,1); assert k.GenerateConsoleCtrlEvent(0,0)")

# --run chi nghe BAN PHIM that (khong phai pipe): cho cong cu doc console an cua rieng no ...
CONSOLE_WRAP = ("import os,runpy,sys; os.dup2(os.open('CONIN$', os.O_RDWR), 0); "
                "sys.argv=sys.argv[1:]; runpy.run_path(sys.argv[0], run_name='__main__')")
# ... roi bom phim vao dung console do (khong dung ban phim cua may); in ra luc bom
KEY_SEND = r"""
import ctypes, sys, time
from ctypes import wintypes as w
k = ctypes.windll.kernel32
k.FreeConsole()
assert k.AttachConsole(int(sys.argv[1]))
k.CreateFileW.restype = w.HANDLE
h = w.HANDLE(k.CreateFileW("CONIN$", 0xC0000000, 3, None, 3, 0, None))
class Key(ctypes.Structure):
    _fields_ = [("down", w.BOOL), ("repeat", w.WORD), ("vk", w.WORD), ("scan", w.WORD),
                ("char", w.WCHAR), ("state", w.DWORD)]
class Record(ctypes.Structure):
    _fields_ = [("type", w.WORD), ("key", Key)]
keys = [Record(1, Key(down, 1, 13 if c == "\r" else 0, 0, c, 0)) for c in sys.argv[2] + "\r" for down in (1, 0)]
n = w.DWORD()
t = time.monotonic()
assert k.WriteConsoleInputW(h, (Record * len(keys))(*keys), len(keys), ctypes.byref(n))
sys.stdout.write(repr(t))
"""


def status_of(line):
    m = STATUS_RE.match(line)
    if not m:
        return None
    g = m.groups()
    return {"state": g[0], "out1": int(g[6])}


class Proxy:
    """Chen giua cong cu va sim: ghi lai 2 chieu co dau thoi gian, co the sua/lam mat dong.
    up(p, lenh) -> dong gui board (None = nuot). down(p, dong) -> ds dong tra may (None = cat cong)."""

    def __init__(self, board_port, up=None, down=None):
        self.board_port, self.up, self.down = board_port, up, down
        self.up_log, self.down_log = [], []
        self.host = self.board = None
        self.srv = socket.create_server(("127.0.0.1", 0))
        self.port = self.srv.getsockname()[1]
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def send_board(self, line):
        self.board.sendall(line.encode() + b"\n")

    def send_host(self, line):
        self.down_log.append((time.monotonic(), line))
        self.host.sendall(line.encode() + b"\r\n")

    def run(self):
        try:
            self.srv.settimeout(15)
            self.host, _ = self.srv.accept()
            self.board = socket.create_connection(("127.0.0.1", self.board_port))
            hbuf = bbuf = b""
            while True:
                ready = select.select([self.host, self.board], [], [], 0.01)[0]
                if self.host in ready:
                    data = self.host.recv(4096)
                    if not data:
                        return
                    hbuf += data
                    while b"\n" in hbuf:
                        raw, hbuf = hbuf.split(b"\n", 1)
                        word = raw.decode("ascii", "replace").strip().upper()
                        self.up_log.append((time.monotonic(), word))
                        out = self.up(self, word) if self.up else word
                        if out is not None:
                            self.send_board(out)
                if self.board in ready:
                    data = self.board.recv(4096)
                    if not data:
                        return
                    bbuf += data
                    while b"\r\n" in bbuf:
                        raw, bbuf = bbuf.split(b"\r\n", 1)
                        line = raw.decode("ascii", "replace")
                        out = self.down(self, line) if self.down else [line]
                        if out is None:
                            return
                        for item in out:
                            self.send_host(item)
        except (OSError, ValueError):
            pass
        finally:
            for s in (self.host, self.board, self.srv):
                if s is not None:
                    s.close()

    def words(self):
        return [w for _, w in self.up_log]

    def t_sent(self, word, nth=1):
        times = [t for t, w in self.up_log if w == word]
        return times[nth - 1] if len(times) >= nth else None

    def lines(self):
        return [line for _, line in self.down_log]

    def states(self):
        return [(t, s) for t, s in ((t, status_of(x)) for t, x in self.down_log) if s]

    def stopped_cleanly(self):
        """Co '!' va sau '!' dau tien khong con PING/STATUS; toi da 3 lan '!'."""
        w = self.words()
        if "!" not in w:
            return False
        tail = w[w.index("!"):]
        return "PING" not in tail and "STATUS" not in tail and tail.count("!") <= 3


class Tool:
    def __init__(self, script, port, args, ctrl_c=False, console=False, nul=False):
        self.console = console
        wrap = CTRL_WRAP if ctrl_c else CONSOLE_WRAP if console else None
        head = [sys.executable, "-B", "-c", wrap] if wrap else [sys.executable, "-B"]
        self.proc = subprocess.Popen(
            [*head, str(script), f"socket://127.0.0.1:{port}", *args], stdin=subprocess.DEVNULL if nul else subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace",
            env={**os.environ, "PYTHONIOENCODING": "utf-8"}, creationflags=NO_WINDOW)
        self.out = []
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self):
        """Doc theo khuc: thay ca cau hoi chua xuong dong."""
        decode = codecs.getincrementaldecoder("utf-8")("replace").decode
        while True:
            chunk = os.read(self.proc.stdout.fileno(), 4096)
            if not chunk:
                return
            self.out.append(decode(chunk).replace("\r\n", "\n"))

    def type(self, line, pause=0.4):
        """Go 1 dong; tra ve luc dong duoc dua vao (de do han 200 ms)."""
        t0 = time.monotonic()
        if self.console:
            r = subprocess.run([sys.executable, "-c", KEY_SEND, str(self.proc.pid), line], capture_output=True,
                               text=True, timeout=5, creationflags=NO_WINDOW)
            check(r.returncode == 0, f"khong bom duoc phim vao console: {r.stderr[-200:]!r}")
            t0 = float(r.stdout) if r.returncode == 0 else t0
            time.sleep(pause)
            return t0
        try:
            self.proc.stdin.write(line + "\n")
            self.proc.stdin.flush()
        except OSError:
            pass
        time.sleep(pause)
        return t0

    def raw(self, data):
        """Ghi byte tho vao stdin (vd byte hong utf-8); tra ve luc ghi."""
        t0 = time.monotonic()
        try:
            self.proc.stdin.buffer.write(data)
            self.proc.stdin.buffer.flush()
        except OSError:
            pass
        return t0

    def eof(self):
        if self.proc.stdin is None:
            return
        try:
            self.proc.stdin.close()
        except OSError:
            pass

    def ctrl_c(self):
        r = subprocess.run([sys.executable, "-c", CTRL_SEND, str(self.proc.pid)], capture_output=True,
                           timeout=5, creationflags=NO_WINDOW)
        check(r.returncode == 0, f"khong gui duoc Ctrl+C: {r.stderr[-200:]!r}")

    def wait(self, timeout=20):
        try:
            rc = self.proc.wait(timeout)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(5)
            rc = None
        self.reader.join(2)
        return rc

    def text(self):
        return "".join(self.out)

    def has_line(self, line):
        return line in (x.strip() for x in self.text().splitlines())


class Rig:
    """1 sim + 1 proxy + 1 cong cu."""

    def __init__(self, env, args=(), rpm=False, up=None, down=None, setup=None, ctrl_c=False, flag=True,
                 console=False, nul=False):
        self.sim = Sim(env.exe, rpm=rpm)
        if setup:
            c = Client(self.sim.port)
            setup(c)
            c.close()
        self.p = Proxy(self.sim.port, up, down)
        self.tool = Tool(env.tool, self.p.port, [*(["--da-thao-canh"] if flag else []), *args], ctrl_c, console, nul)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        if self.tool.proc.poll() is None:
            self.tool.proc.kill()
        self.tool.eof()                # dong stdin, nuot loi ong da vo
        self.p.srv.close()
        self.sim.close()

    def finish(self, name, code=None, timeout=20):
        rc = self.tool.wait(timeout)
        self.p.thread.join(3)
        if code is None:
            check(rc is not None, f"{name}: cong cu khong thoat")
        else:
            check(rc == code, f"{name}: ma thoat {rc}, can {code}: {self.tool.text()[-300:]!r}")
        odd = [w for w in self.p.words() if w and not KNOWN.fullmatch(w)]
        check(not odd, f"{name}: dong la gui toi board (khoa ghi?): {odd[:4]}")
        return rc

    def board(self, name, states=("DISARMED",)):
        c = Client(self.sim.port)
        s = c.status()
        c.close()
        check(s["state"] in states and s["out"] == STOP4, f"{name}: sau khi thoat board {s['state']} {s['out']}")


def nth_word(word, n, new):
    """up(): thay lan gui thu n cua 'word' bang 'new'."""
    seen = [0]

    def up(_, w):
        if w == word:
            seen[0] += 1
            if seen[0] == n:
                return new
        return w
    return up


def at_first_full(action):
    """down(): goi action(p, dong) tai STATUS dau tien co OUT1=1200, roi tiep tuc cho moi dong sau."""
    hit = [False]

    def down(p, line):
        s = status_of(line)
        first = bool(s and s["out1"] == 1200 and not hit[0])
        if first:
            hit[0] = True
        return action(p, line, first) if hit[0] else [line]
    return down


class E2E:
    def __init__(self, exe, tool, tmp):
        self.exe, self.tool, self.tmp = exe, tool, pathlib.Path(tmp)

    # ---- bai thu ----
    def cycle(self):
        log = self.tmp / "e2e.csv"
        log.unlink(missing_ok=True)
        with Rig(self, ["--run", "cycle 2 20", "--log", str(log)], rpm=True) as r:
            r.finish("cycle 2 20", 0)
            check(r.tool.has_line("RESULT 2/2"), f"cycle: thieu dong RESULT 2/2: {r.tool.text()[-200:]!r}")
            r.board("cycle 2 20")
            pings = [t for t, w in r.p.up_log if w == "PING"]
            gaps = [b - a for a, b in zip(pings, pings[1:])]
            check(len(gaps) > 20 and 0.08 <= statistics.median(gaps) <= 0.13 and max(gaps) < 0.3,
                  f"nhip PING sai: {len(gaps)} khoang, giua {statistics.median(gaps or [0]):.3f}, "
                  f"max {max(gaps or [0]):.3f}")
        rows = [x.split(",") for x in log.read_text().splitlines()] if log.exists() else []
        check(bool(rows) and ",".join(rows[0]) == CSV_HEAD, f"CSV sai dau cot: {rows[:1]}")
        check(len(rows) > 10 and all(len(x) == 15 for x in rows), f"CSV it dong/sai so cot: {len(rows)}")
        check(any(x[2] == "ARMED" for x in rows[1:] if len(x) == 15), "CSV khong co dong ARMED")

    def _ready(self, r):
        """Che do go tay: cho toi khi cong cu hien dau nhac."""
        check(self._wait(lambda: "uav4> " in r.tool.text(), 10), "cong cu khong hien dau nhac")

    def csv_nhip(self):
        log = self.tmp / "e2e_idle.csv"
        log.unlink(missing_ok=True)
        with Rig(self, ["--log", str(log)]) as r:
            self._ready(r)
            time.sleep(2.5)
            r.tool.type("quit", 0)
            r.finish("csv_nhip")
        t = [float(x.split(",")[0]) for x in log.read_text().splitlines()[1:]] if log.exists() else []
        gaps = [b - a for a, b in zip(t, t[1:])]
        check(len(gaps) >= 15 and 0.08 <= statistics.median(gaps) <= 0.13 and max(gaps) < 0.3,
              f"CSV khong 10 dong/s: {len(t)} dong, giua {statistics.median(gaps or [0]):.3f}")

    def _arm_report(self, r, name, n, ok):
        """Dem ARM/ARMED/DISARM that va so loi, ty le in ra."""
        w = r.p.words()
        acks = r.p.lines()
        check(w.count("ARM") == n, f"{name}: gui ARM {w.count('ARM')} lan, can {n}")
        check(acks.count("ACK ARM") == ok, f"{name}: ACK ARM {acks.count('ACK ARM')}, can {ok}")
        check(acks.count("ACK DISARM") >= ok, f"{name}: ACK DISARM {acks.count('ACK DISARM')}, can >= {ok}")
        events = sorted([(t, x) for t, x in r.p.up_log if x in ("ARM", "DISARM")] +
                        [(t, "ARMED") for t, s in r.p.states() if s["state"] == "ARMED"])
        phase, cycles = 0, 0
        for _, e in events:
            if phase == 0 and e == "ARM":
                phase = 1
            elif phase == 1 and e == "ARMED":
                phase = 2
            elif phase == 1 and e == "DISARM":
                phase = 0      # luot hong
            elif phase == 2 and e == "DISARM":
                phase, cycles = 0, cycles + 1
        check(cycles == ok, f"{name}: {cycles} vong ARM -> ARMED -> DISARM, can {ok}")
        line = next((x for x in r.tool.text().splitlines() if "arming" in x.lower() and "%" in x), "")
        pct = re.search(r"(\d+(?:[.,]\d+)?)\s*%", line)
        nums = re.findall(r"(?<![\d.,])\d+(?![\d.,]*\s*%)(?![\d.,])", line)
        check(pct is not None and abs(float(pct[1].replace(",", ".")) - 100 * (n - ok) / n) < 0.01,
              f"{name}: ty le loi arming sai: {line!r}")
        check(str(n - ok) in nums, f"{name}: so loi arming sai: {line!r}")

    def armtest(self):
        with Rig(self, ["--run", "armtest 3"]) as r:
            r.finish("armtest 3", 0, 25)
            self._arm_report(r, "armtest 3", 3, 3)
            r.board("armtest 3")

    def armtest_co_loi(self):
        with Rig(self, ["--run", "armtest 4"], up=nth_word("ARM", 2, "XX")) as r:
            r.finish("armtest 4 loi 1", 1, 30)
            self._arm_report(r, "armtest 4 loi 1", 4, 3)
            r.board("armtest co loi")

    def hold(self):
        n = [0]

        def down(_, line):
            s = status_of(line)
            if s:
                if s["out1"] == 1200:
                    n[0] += 1
                    value = 1000 if n[0] % 2 else 1100
                else:
                    value = 9999      # mau luc dang ramp phai bi bo
                line = re.sub(r"RPM=\S+", f"RPM={value}", line)
            return [line]

        with Rig(self, ["--run", "hold 20 2"], rpm=True, down=down) as r:
            r.finish("hold 20 2", 0)
            text = r.tool.text()

            def num(key):
                m = re.search(key + r"\D*?(\d+(?:\.\d+)?)", text)
                return float(m[1]) if m else -1.0

            avg, std, stab = num("trung bình"), num("lệch chuẩn"), num("ổn định")
            check(1040 <= avg <= 1060, f"hold: RPM trung binh {avg}, can ~1050")
            check(47 <= std <= 52, f"hold: do lech chuan {std}, can ~50")
            check(avg > 0 and abs(stab - 100 * std / avg) < 0.05, f"hold: do on dinh {stab}% != std/tb")
            full = [t for t, s in r.p.states() if s["out1"] == 1200]
            down_t = r.p.t_sent("THROTTLE 0")
            check(bool(full) and down_t is not None and 1.8 <= down_t - full[0] <= 2.6,
                  "hold: khong giu ga dung 2 s")
            r.board("hold")

    def hold_na(self):
        with Rig(self, ["--run", "hold 20 1"]) as r:
            r.finish("hold NA")
            text = r.tool.text()
            check(re.search(r"\bNA\b", text) is not None and "cảm biến" in text and "ổn định" not in text,
                  f"hold khong cam bien: {text[-200:]!r}")
            r.board("hold NA")

    def qua_gioi_han(self):
        with Rig(self, ["--run", "cycle 1 31"]) as r:
            r.finish("cycle 1 31", 1)
            check("THROTTLE 31" not in r.p.lines(), "cycle 1 31")
            # dac ta khong noi cong cu tu choi doi so bang cach nao: DISARM hoac '!' deu an toan
            r.board("cycle 1 31", ("DISARMED", "EMERGENCY_STOP"))

    def qua_gio_5s(self):
        with Rig(self, ["--run", "cycle 1 20"], up=nth_word("THROTTLE 20", 1, "THROTTLE 5")) as r:
            r.finish("qua gio", 1)
            a, b = r.p.t_sent("THROTTLE 20"), r.p.t_sent("THROTTLE 0")
            check(a is not None and b is not None and 4.7 <= b - a <= 5.7,
                  f"han moi chang khong phai 5 s: {None if a is None or b is None else round(b - a, 2)}")
            check(r.tool.has_line("RESULT 0/1"), f"qua gio: {r.tool.text()[-200:]!r}")
            r.board("qua gio")

    def err_giua_bai(self):
        with Rig(self, ["--run", "cycle 3 20"], up=nth_word("THROTTLE 20", 2, "THROTTLE 99")) as r:
            r.finish("ERR giua bai", 1)
            check(r.tool.has_line("RESULT 2/3"), f"ERR o luot 2: {r.tool.text()[-200:]!r}")
            r.board("ERR giua bai")

    def _fault_in_cycle(self, name, down):
        with Rig(self, ["--run", "cycle 2 20"], down=down) as r:
            r.finish(name, 1)
            m = re.search(r"^RESULT ([01])/2\s*$", r.tool.text(), re.M)
            check(m is not None, f"{name}: phai co luot hong: {r.tool.text()[-200:]!r}")
            r.board(name, ("DISARMED", "EMERGENCY_STOP"))

    def fs_tang(self):
        self._fault_in_cycle("FS tang", at_first_full(lambda p, line, first: [line.replace(" FS=0 ", " FS=1 ")]))

    def board_reset(self):
        offset = [0]

        def act(p, line, first):
            m = re.search(r" T=(\d+)$", line)
            if not m:
                return [line]
            if first:
                offset[0] = int(m[1]) - 5
            line = line[:m.start()] + f" T={int(m[1]) - offset[0]}"
            return ["BOOT UAV4", line] if first else [line]

        self._fault_in_cycle("board khoi dong lai", at_first_full(act))

    def roi_armed(self):
        when = []

        def act(p, line, first):
            if first:
                p.send_board("!")
                when.append(time.monotonic())
            return [line]

        with Rig(self, ["--run", "cycle 100 20"], down=at_first_full(act)) as r:
            r.finish("roi ARMED", 1, 15)
            late = [t for t, w in r.p.up_log if w == "THROTTLE 20" and when and t > when[0] + 0.5]
            check(bool(when) and not late and time.monotonic() - when[0] < 8, "roi ARMED ma khong dung bai")
            r.board("roi ARMED", ("EMERGENCY_STOP",))

    def _need_reset(self, name, setup, state):
        with Rig(self, ["--run", "armtest 1"], setup=setup) as r:
            r.finish(name, 1)
            check(re.search(r"\bRESET\b", r.tool.text()) is not None, f"{name}: khong goi y RESET")
            check("RESET" not in r.p.words(), f"{name}: cong cu tu gui RESET")
            r.board(name, (state,))

    def goi_y_reset_estop(self):
        self._need_reset("goi y RESET (ESTOP)", lambda c: check(c.cmd("!", "ACK STOP"), "!"), "EMERGENCY_STOP")

    def goi_y_reset_failsafe(self):
        def setup(c):
            c.send("PING\n")
            check(c.cmd("ARM", "ACK ARM"), "ARM")
        self._need_reset("goi y RESET (FAILSAFE)", setup, "FAILSAFE")

    # ---- CAL, DA THAO, quit ----
    def cal_run_bi_cam(self):
        for run in ("CAL BEGIN M1", "cal high m1", "CAL LOW"):
            with Rig(self, ["--run", run]) as r:
                rc = r.tool.wait(10)
                check(rc == 1, f"--run {run!r}: ma thoat {rc}, can 1")
                check(r.p.words() == [], f"--run {run!r}: van gui cho board {r.p.words()[:5]}")

    def cal_go_tay(self):
        with Rig(self) as r:
            def begins():
                return [w for w in r.p.words() if w.startswith("CAL")]
            self._ready(r)
            r.tool.type("CAL BEGIN M1")
            check(begins() == [], "CAL BEGIN gui truoc khi hoi (--da-thao-canh khong duoc bo qua)")
            r.tool.type("DA THAO")
            check(begins() == [], "tra loi 'DA THAO' ma van gui CAL BEGIN")
            r.tool.type("cal begin m1")
            r.tool.type("DA RUT PIN")
            r.tool.type("CAL BEGIN M2")
            r.tool.type("khong")
            r.tool.type("CAL BEGIN M2")
            r.tool.type("DA RUT PIN")
            r.tool.type("quit", 0)
            r.finish("CAL go tay")
            check(begins() == ["CAL BEGIN M1", "CAL BEGIN M2"], f"CAL go tay gui {begins()}")
            check(r.tool.text().count("DA RUT PIN") >= 4, "khong hoi DA RUT PIN truoc MOI CAL BEGIN")
            r.board("CAL go tay")

    def da_thao_go_tay(self):
        with Rig(self, flag=False) as r:
            def arms():
                return r.p.words().count("ARM")
            self._ready(r)
            r.tool.type("ARM")
            r.tool.type("khong")
            check(arms() == 0, "khong go DA THAO ma van ARM")
            r.tool.type("arm")
            r.tool.type("DA THAO", 0)
            self._wait(lambda: any(s["state"] == "ARMED" for _, s in r.p.states()), 10)
            check(arms() == 1, f"go DA THAO roi ARM gui {arms()} lan")
            r.tool.type("DISARM")
            r.tool.type("ARM")
            check(arms() == 2, "lan ARM sau van hoi lai")
            r.tool.type("quit", 0)
            r.finish("DA THAO go tay")
            r.board("DA THAO go tay", ("DISARMED", "EMERGENCY_STOP"))

    def chua_thao_canh_run(self):
        with Rig(self, ["--run", "armtest 1"], flag=False) as r:
            r.tool.type("khong", 0)
            rc = r.tool.wait(15)
            check(rc not in (0, None) and "ARM" not in r.p.words(), f"--run khong DA THAO van ARM (ma {rc})")

    def _typed_armed(self, r):
        self._ready(r)
        r.tool.type("ARM", 0)
        check(self._wait(lambda: any(s["state"] == "ARMED" for _, s in r.p.states()), 10), "go tay: khong ARMED")
        r.tool.type("THROTTLE 20", 0)
        check(self._wait(lambda: any(s["out1"] == 1200 for _, s in r.p.states()), 5), "go tay: khong len duoc ga 20%")

    def quit(self):
        with Rig(self) as r:
            self._typed_armed(r)
            r.tool.type("quit", 0)          # stdin van mo
            r.finish("quit", None, 5)
            r.board("quit", ("DISARMED", "EMERGENCY_STOP"))

    def _emergency(self, name, r, code=None):
        rc = r.finish(name, code, 8)
        check(rc != 0, f"{name}: ma thoat 0")
        check(r.p.stopped_cleanly(), f"{name}: khong '!' roi ngung PING/STATUS: {r.p.words()[-8:]}")
        r.board(name, ("EMERGENCY_STOP",))

    def het_stdin(self):
        with Rig(self) as r:
            self._typed_armed(r)
            r.tool.eof()
            rc = r.finish("het stdin", None, 8)
            check(r.p.stopped_cleanly(), f"het stdin (ma {rc}): {r.p.words()[-8:]}")
            r.board("het stdin", ("EMERGENCY_STOP",))

    def ctrl_c_go_tay(self):
        with Rig(self, ctrl_c=True) as r:
            self._typed_armed(r)
            r.tool.ctrl_c()
            self._emergency("Ctrl+C go tay", r)

    def ctrl_c_trong_bai(self):
        with Rig(self, ["--run", "cycle 100 20"], ctrl_c=True) as r:
            end = time.monotonic() + 8
            while r.p.t_sent("THROTTLE 20") is None and time.monotonic() < end:
                time.sleep(0.05)
            time.sleep(0.3)
            r.tool.ctrl_c()
            self._emergency("Ctrl+C trong bai", r)

    # ---- mat xac nhan ----
    def _within_1s(self, name, p, since):
        bang = p.t_sent("!")
        dt = None if bang is None or since is None else bang - since
        check(dt is not None and 0.9 <= dt <= 1.35,
              f"{name}: '!' sau {'khong co' if dt is None else f'{dt:.2f} s'}, han 1 s")

    def _status_mute(self):
        """down(): khi mute, nuot dong STATUS (ACK van qua) va nho luc STATUS cuoi."""
        box = {"mute": False, "at": None, "last": None}

        def down(p, line):
            if box["at"] is not None and time.monotonic() >= box["at"]:
                box["mute"] = True
            if line.startswith("STATE="):
                if box["mute"]:
                    return []
                box["last"] = time.monotonic()
            return [line]
        return box, down

    def mat_status_trong_bai(self):
        box, down = self._status_mute()

        def up(_, w):
            if w == "THROTTLE 20" and box["at"] is None:
                box["at"] = time.monotonic() + 0.2
            return w

        with Rig(self, ["--run", "cycle 100 20"], up=up, down=down) as r:
            self._emergency("mat STATUS trong bai", r, 1)
            self._within_1s("mat STATUS trong bai", r.p, box["last"])

    def mat_status_go_tay(self):
        box, down = self._status_mute()
        with Rig(self, down=down) as r:
            self._typed_armed(r)
            box["mute"] = True
            self._emergency("mat STATUS go tay", r)
            self._within_1s("mat STATUS go tay", r.p, box["last"])

    def _disarm_fail(self, name, up):
        with Rig(self, ["--run", "armtest 1"], up=up) as r:
            self._emergency(name, r, 1)
            self._within_1s(name, r.p, r.p.t_sent("DISARM"))

    def disarm_mat(self):
        self._disarm_fail("lenh DISARM mat", lambda p, w: None if w == "DISARM" else w)

    def disarm_ack_gia(self):
        def up(p, w):
            if w == "DISARM":
                p.send_host("ACK DISARM")      # co ACK nhung STATUS van ARMED
                return "PING"
            return w
        self._disarm_fail("DISARM co ACK ma van ARMED", up)

    def mat_cong(self):
        at = [None]

        def down(_, line):
            if line == "ACK THROTTLE" and at[0] is None:
                at[0] = time.monotonic() + 0.3
            return None if at[0] is not None and time.monotonic() >= at[0] else [line]

        with Rig(self, ["--run", "cycle 100 20"], down=down) as r:
            r.finish("mat cong", 2)
            r.board("mat cong", ("FAILSAFE",))

    def cong_khong_mo_duoc(self):
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
        s.close()
        tool = Tool(self.tool, port, ["--da-thao-canh", "--run", "armtest 1"])
        rc = tool.wait(20)
        check(rc == 2, f"cong dong: ma thoat {rc}, can 2: {tool.text()[-200:]!r}")

    # ---- dung khan bang ban phim (muc 10) ----
    @staticmethod
    def _wait(cond, timeout):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if cond():
                return True
            time.sleep(0.01)
        return bool(cond())

    @staticmethod
    def _results(r):
        return [(int(a), int(b)) for a, b in re.findall(r"(?:^|> |: )RESULT (\d+)/(\d+)[ \t\r]*$", r.tool.text(), re.M)]

    def _stop_now(self, name, r, text):
        """Go 'text' vao stdin: board phai nhan '!' trong 200 ms. Tra ve False neu khong."""
        t0 = r.tool.type(text, 0)
        self._wait(lambda: any(w == "!" and t >= t0 for t, w in r.p.up_log), 1.5)
        bang = next((t for t, w in r.p.up_log if w == "!" and t >= t0), None)
        check(bang is not None and bang - t0 <= 0.2,
              f"{name}: go {text!r} -> board nhan '!' sau {'>1,5 s' if bang is None else f'{bang - t0:.3f} s'}")
        return bang is not None

    def _after_stop(self, name, r):
        """1 s sau '!': board ESTOP, khong co lenh nao cua bai."""
        bang = r.p.t_sent("!")
        time.sleep(1.0)
        extra = [w for t, w in r.p.up_log if t > bang and w not in ("PING", "STATUS", "!")]
        check(not extra, f"{name}: sau '!' van gui {extra[:4]}")
        late = [s for t, s in r.p.states() if t > bang + 0.2]
        check("ACK STOP" in r.p.lines() and all(s["state"] == "EMERGENCY_STOP" and s["out1"] == 1000 for s in late),
              f"{name}: board khong dung han o ESTOP")

    def _reset_rerun(self, name, r, command, answer=None):
        """Con o dau nhac: RESET roi chay lai bai duoc."""
        check(r.tool.proc.poll() is None, f"{name}: cong cu thoat, khong quay ve dau nhac")
        r.tool.type("RESET", 0.6)
        check("ACK RESET" in r.p.lines(), f"{name}: RESET sau dung khan khong duoc")
        before = len(self._results(r))
        r.tool.type(command, 0.5)
        if answer:
            r.tool.type(answer, 0)
        self._wait(lambda: len(self._results(r)) > before, 10)
        new = self._results(r)[before:]
        check(bool(new) and new[-1][0] == new[-1][1], f"{name}: chay lai {command!r} khong dat: {new}")
        time.sleep(0.8)
        r.tool.type("quit", 0)
        r.finish(name, None, 8)

    def _stop_in_test(self, name, command, ready, text, again):
        with Rig(self, rpm=True) as r:
            self._ready(r)
            r.tool.type(command, 0)
            if not self._wait(lambda: ready(r), 8):
                check(False, f"{name}: bai khong toi buoc can dung")
                return
            if not self._stop_now(name, r, text):
                return
            self._after_stop(name, r)
            res = self._results(r)
            check(bool(res) and res[-1][0] < res[-1][1], f"{name}: phai in RESULT tinh la hong, co {res}")
            self._reset_rerun(name, r, again)

    def dung_giua_cycle(self):
        for name, text in (("'!' giua cycle", "!"), ("STOP giua cycle", "STOP")):
            self._stop_in_test(name, "cycle 100 20", lambda r: r.p.t_sent("THROTTLE 20") is not None,
                               text, "cycle 1 20")

    def dung_giua_hold(self):
        for name, text in (("'!' giua hold", "abc!"), ("stop giua hold", "stop")):
            self._stop_hold(name, text)

    def _stop_hold(self, name, text):
        with Rig(self, rpm=True) as r:
            self._ready(r)
            r.tool.type("hold 20 8", 0)
            if not self._wait(lambda: any(s["out1"] == 1200 for _, s in r.p.states()), 8):
                check(False, f"{name}: hold khong len ga")
                return
            time.sleep(0.3)
            if not self._stop_now(name, r, text):
                return
            self._after_stop(name, r)
            res = self._results(r)
            check(bool(res) and res[-1][0] < res[-1][1], f"{name}: phai in RESULT tinh la hong, co {res}")
            check(r.tool.proc.poll() is None, f"{name}: cong cu thoat, khong quay ve dau nhac")
            r.tool.type("RESET", 0.6)
            check("ACK RESET" in r.p.lines(), f"{name}: RESET sau dung khan khong duoc")
            mark = len(r.tool.text())
            r.tool.type("hold 20 1", 0)
            check(self._wait(lambda: "trung bình" in r.tool.text()[mark:], 8), f"{name}: khong chay lai duoc hold")
            time.sleep(0.5)
            r.tool.type("quit", 0)
            r.finish(name, None, 8)

    def dung_luc_arming(self):
        def arming(r):
            return any(s["state"] == "ARMING_CHECK" for _, s in r.p.states())
        for name, text in (("'!' luc ARMING_CHECK", "!"), ("STOP luc ARMING_CHECK", "STOP")):
            self._stop_in_test(name, "armtest 3", arming, text, "armtest 1")

    def _stop_at_prompt(self, name, command, text, again, answer, forbidden):
        with Rig(self, flag=False) as r:
            self._ready(r)
            r.tool.type(command, 0)
            self._wait(lambda: answer in r.tool.text(), 3)     # cau hoi da hien
            time.sleep(0.2)
            if not self._stop_now(name, r, text):
                return
            self._after_stop(name, r)
            check(not any(w.startswith(forbidden) for w in r.p.words()), f"{name}: da gui {forbidden}")
            check(all(a < b for a, b in self._results(r)), f"{name}: bai bi huy ma RESULT dat")
            check(r.tool.proc.poll() is None, f"{name}: cong cu thoat, khong quay ve dau nhac")
            r.tool.type("RESET", 0.6)
            check("ACK RESET" in r.p.lines(), f"{name}: RESET sau dung khan khong duoc")
            r.tool.type(again, 0.6)
            check(not any(w.startswith(forbidden) for w in r.p.words()), f"{name}: khong hoi lai truoc {forbidden}")
            r.tool.type(answer, 0)
            check(self._wait(lambda: any(w.startswith(forbidden) for w in r.p.words()), 2),
                  f"{name}: xac nhan lai xong khong gui {forbidden}")
            if command.startswith("armtest"):
                check(self._wait(lambda: (1, 1) in self._results(r), 10), f"{name}: chay lai armtest khong dat")
            time.sleep(0.8)
            r.tool.type("quit", 0)
            r.finish(name, None, 8)

    def dung_o_hoi_da_thao(self):
        self._stop_at_prompt("'!' o hoi DA THAO (armtest)", "armtest 1", "!", "armtest 1", "DA THAO", "ARM")
        self._stop_at_prompt("STOP o hoi DA THAO (ARM)", "ARM", "STOP", "ARM", "DA THAO", "ARM")

    def dung_o_hoi_da_rut_pin(self):
        for name, text in (("'!' o hoi DA RUT PIN", "!"), ("STOP o hoi DA RUT PIN", "STOP")):
            self._stop_at_prompt(name, "CAL BEGIN M1", text, "CAL BEGIN M1", "DA RUT PIN", "CAL BEGIN")

    def dung_khi_run(self):
        """--run: khong co dau nhac, van phai dung duoc bang ban phim; ma thoat 1."""
        for name, text in (("--run cycle, '!'", "!"), ("--run cycle, STOP", "STOP")):
            with Rig(self, ["--run", "cycle 100 20"], console=True) as r:
                if not self._wait(lambda: r.p.t_sent("THROTTLE 20") is not None, 8):
                    check(False, f"{name}: bai khong chay")
                    continue
                if not self._stop_now(name, r, text):
                    continue
                r.finish(name, 1, 8)
                bang = r.p.t_sent("!")
                extra = [w for t, w in r.p.up_log if t > bang and w not in ("PING", "STATUS", "!")]
                check(not extra, f"{name}: sau '!' van gui {extra[:4]}")
                res = self._results(r)
                check(bool(res) and res[-1][0] < res[-1][1], f"{name}: phai in RESULT tinh la hong, co {res}")
                r.board(name, ("EMERGENCY_STOP",))

        name = "--run o hoi DA THAO, '!'"
        with Rig(self, ["--run", "armtest 1"], flag=False) as r:
            self._wait(lambda: "DA THAO" in r.tool.text(), 8)
            time.sleep(0.2)
            if self._stop_now(name, r, "!"):
                r.finish(name, 1, 8)
                check("ARM" not in r.p.words(), f"{name}: van ARM")

    def cal_khi_dang_armed(self):
        """Board khong DISARMED: CAL BEGIN bi tu choi ngay, khong hoi; khong giu ga sau mot cau hoi."""
        for name, stop in (("CAL BEGIN luc ARMED, '!'", "!"), ("CAL BEGIN luc ARMED, STOP", "STOP")):
            with Rig(self) as r:
                self._typed_armed(r)
                mark = len(r.tool.text())
                r.tool.type("CAL BEGIN M1", 0.8)
                check(r.tool.text()[mark:].strip() != "", f"{name}: khong bao tu choi")
                r.tool.type("SET M1 5", 0.8)      # neu dang hoi thi dong nay bi nuot lam cau tra loi
                check("SET M1 5" in r.p.words(), f"{name}: cong cu dang hoi thay vi tu choi ngay")
                check(not any(w.startswith("CAL") for w in r.p.words()), f"{name}: da gui CAL")
                if not self._stop_now(name, r, stop):
                    continue
                self._after_stop(name, r)
                r.tool.type("CAL BEGIN M1", 0.8)  # dang ESTOP: cung tu choi, khong hoi
                r.tool.type("RESET", 0.8)
                check("ACK RESET" in r.p.lines(), f"{name}: CAL BEGIN luc ESTOP van hoi (RESET bi nuot)")
                check(not any(w.startswith("CAL") for w in r.p.words()), f"{name}: da gui CAL")
                r.tool.type("quit", 0)
                r.finish(name, None, 8)

    # ---- DISARM go tay bi ERR (muc 10) ----
    def disarm_tay_bi_err(self):
        for name, sent in (("DISARM tay -> ERR UNKNOWN_COMMAND", "DISARX"),
                           ("DISARM tay -> ERR LINE_DISCARDED", "D" * 40)):
            with Rig(self, up=lambda _, w, sent=sent: sent if w == "DISARM" else w) as r:
                self._typed_armed(r)
                r.tool.type("DISARM", 0)
                self._emergency(name, r, 1)
                err = next((t for t, x in r.p.down_log if x.startswith("ERR ")), None)
                bang = r.p.t_sent("!")
                check(err is not None and bang is not None and bang - err <= 0.3,
                      f"{name}: '!' khong gui ngay sau ERR")

    def disarm_tay_need_reset(self):
        """Doi chung: ERR NEED_RESET thi cong cu o lai, RESET duoc."""
        name = "DISARM khi ESTOP"
        with Rig(self) as r:
            self._typed_armed(r)
            r.tool.type("!", 0.6)
            r.tool.type("DISARM", 1.3)
            check("ERR NEED_RESET" in r.p.lines(), f"{name}: khong co ERR NEED_RESET")
            now = time.monotonic()
            check(r.tool.proc.poll() is None and any(w == "PING" and t > now - 0.5 for t, w in r.p.up_log),
                  f"{name}: cong cu thoat/ngung PING")
            r.tool.type("RESET", 0.6)
            check("ACK RESET" in r.p.lines(), f"{name}: RESET khong duoc")
            r.tool.type("quit", 0)
            r.finish(name, None, 8)
            r.board(name)

    # ---- --run voi stdin la pipe / NUL (muc 10) ----
    def run_pipe_dung(self):
        for name, text in (("--run pipe '!'", "!"), ("--run pipe STOP", "STOP")):
            with Rig(self, ["--run", "hold 20 8"], rpm=True) as r:
                if not self._wait(lambda: any(s["out1"] == 1200 for _, s in r.p.states()), 8):
                    check(False, f"{name}: hold khong len ga")
                    continue
                t0 = r.tool.type(text, 0)
                r.tool.eof()                      # pipe dong ngay sau lenh dung
                self._wait(lambda: r.p.t_sent("!") is not None, 1.5)
                bang = r.p.t_sent("!")
                check(bang is not None and bang - t0 <= 0.2,
                      f"{name}: board nhan '!' sau {'>1,5 s' if bang is None else f'{bang - t0:.3f} s'}")
                if bang is None:
                    continue
                r.finish(name, 1, 8)
                extra = [w for t, w in r.p.up_log if t > bang and w not in ("PING", "STATUS", "!")]
                check(not extra, f"{name}: sau '!' van gui {extra[:4]}")
                res = self._results(r)
                check(bool(res) and res[-1][0] < res[-1][1], f"{name}: phai in RESULT tinh la hong, co {res}")
                r.board(name, ("EMERGENCY_STOP",))

    def run_het_stdin(self):
        """--run: het stdin thi bo qua, bai van chay du va DISARM."""
        for name, nul, early in (("--run EOF ngay", False, True), ("--run stdin NUL", True, False),
                                 ("--run EOF giua bai", False, False)):
            with Rig(self, ["--run", "hold 20 3"], rpm=True, nul=nul) as r:
                if early:
                    r.tool.eof()
                elif not nul:
                    self._wait(lambda: any(s["out1"] == 1200 for _, s in r.p.states()), 8)
                    r.tool.eof()
                r.finish(name, 0, 15)
                full = next((t for t, s in r.p.states() if s["out1"] == 1200), None)
                end = r.p.t_sent("THROTTLE 0")
                check(full is not None and end is not None and end - full >= 2.8, f"{name}: khong giu du 3 s")
                check("!" not in r.p.words(), f"{name}: gui '!' du chi het stdin")
                r.board(name)

    def run_het_stdin_o_cau_hoi(self):
        for name, nul in (("EOF o cau hoi DA THAO", False), ("stdin NUL o cau hoi DA THAO", True)):
            with Rig(self, ["--run", "armtest 1"], flag=False, nul=nul) as r:
                if not nul:
                    self._wait(lambda: "DA THAO" in r.tool.text(), 8)
                    r.tool.eof()
                r.finish(name, 1, 10)
                check("ARM" not in r.p.words(), f"{name}: van ARM")
                check(r.p.stopped_cleanly(), f"{name}: khong '!' roi ngung PING/STATUS: {r.p.words()[-6:]}")

    # ---- loi doc stdin (muc 10): dung khan ngay, ma 1 ----
    def _read_error(self, name, r, then_stop=False):
        t0 = r.tool.raw(b"\xff\n")
        if then_stop:
            time.sleep(0.25)
            r.tool.raw(b"STOP\n")
            r.tool.eof()
        self._wait(lambda: r.p.t_sent("!") is not None, 1.5)
        bang = r.p.t_sent("!")
        check(bang is not None and bang - t0 <= 0.2,
              f"{name}: stdin hong -> board nhan '!' sau {'>1,5 s' if bang is None else f'{bang - t0:.3f} s'}")
        if bang is None:
            return
        r.finish(name, 1, 8)
        check(r.p.stopped_cleanly(), f"{name}: con PING/STATUS sau '!': {r.p.words()[-6:]}")
        extra = [w for t, w in r.p.up_log if t > bang and w != "!"]
        check(not extra, f"{name}: sau '!' van gui {extra[:4]}")
        check(all(x["out1"] == 1000 for t, x in r.p.states() if t > bang + 0.2), f"{name}: ga khong ve 1000")
        r.board(name, ("EMERGENCY_STOP",))

    def _read_error_in_run(self, command, ready):
        for then_stop in (False, True):
            name = f"--run {command!r} stdin hong" + (" roi STOP" if then_stop else "")
            with Rig(self, ["--run", command], rpm=True) as r:
                if not self._wait(lambda: any(ready(x) for _, x in r.p.states()), 8):
                    check(False, f"{name}: bai khong toi buoc can thu")
                    continue
                self._read_error(name, r, then_stop)

    def loi_stdin_hold(self):
        self._read_error_in_run("hold 20 8", lambda x: x["out1"] == 1200)

    def loi_stdin_cycle(self):
        self._read_error_in_run("cycle 100 20", lambda x: x["out1"] == 1200)

    def loi_stdin_armtest(self):
        self._read_error_in_run("armtest 3", lambda x: x["state"] == "ARMING_CHECK")

    def _read_error_typed(self, command, ready):
        for then_stop in (False, True):
            name = f"go tay {command or 'ARMED 20%'} stdin hong" + (" roi STOP" if then_stop else "")
            with Rig(self, rpm=True) as r:
                if command is None:
                    self._typed_armed(r)
                else:
                    self._ready(r)
                    r.tool.type(command, 0)
                    if not self._wait(lambda: any(ready(x) for _, x in r.p.states()), 8):
                        check(False, f"{name}: bai khong toi buoc can thu")
                        continue
                self._read_error(name, r, then_stop)

    def loi_stdin_go_tay(self):
        self._read_error_typed(None, None)

    def loi_stdin_go_tay_hold(self):
        self._read_error_typed("hold 20 8", lambda x: x["out1"] == 1200)

    def loi_stdin_go_tay_cycle(self):
        self._read_error_typed("cycle 100 20", lambda x: x["out1"] == 1200)

    def loi_stdin_go_tay_armtest(self):
        self._read_error_typed("armtest 3", lambda x: x["state"] == "ARMING_CHECK")

    def loi_stdin_o_cau_hoi(self):
        for name, args, line in (("--run o hoi DA THAO stdin hong", ["--run", "armtest 1"], None),
                                 ("go tay o hoi DA THAO stdin hong", [], "ARM")):
            for then_stop in (False, True):
                with Rig(self, args, flag=False) as r:
                    if line:
                        self._ready(r)
                        r.tool.type(line, 0)
                    check(self._wait(lambda: "DA THAO" in r.tool.text(), 8), f"{name}: khong hoi DA THAO")
                    time.sleep(0.2)
                    self._read_error(name, r, then_stop)
                    check("ARM" not in r.p.words(), f"{name}: van ARM")

    def dong_khac_giua_bai(self):
        """Dong go trong luc bai chay bi bo, khong chay sau bai."""
        with Rig(self) as r:
            self._ready(r)
            r.tool.type("cycle 2 20", 0)
            self._wait(lambda: r.p.t_sent("THROTTLE 20") is not None, 8)
            r.tool.type("SET M1 5", 0.1)
            r.tool.type("armtest 1", 0)
            check(self._wait(lambda: (2, 2) in self._results(r), 10), f"dong khac: cycle khong dat {self._results(r)}")
            time.sleep(1.2)
            w = r.p.words()
            check("SET M1 5" not in w and w.count("ARM") == 1 and len(self._results(r)) == 1,
                  "dong go giua bai duoc xep hang va chay sau bai")
            r.tool.type("quit", 0)
            r.finish("dong khac giua bai", None, 8)

    def day_du(self):
        with Rig(self, ["--run", "cycle 100 20"]) as r:
            r.finish("cycle 100 20", 0, 300)
            check(r.tool.has_line("RESULT 100/100"), f"cycle 100 20: {r.tool.text()[-200:]!r}")
            r.board("cycle 100 20")


PARTS = ("cycle", "csv_nhip", "armtest", "armtest_co_loi", "hold", "hold_na", "qua_gioi_han", "qua_gio_5s",
         "err_giua_bai", "fs_tang", "board_reset", "roi_armed", "goi_y_reset_estop", "goi_y_reset_failsafe",
         "cal_run_bi_cam", "cal_go_tay", "da_thao_go_tay", "chua_thao_canh_run", "quit", "het_stdin",
         "ctrl_c_go_tay", "ctrl_c_trong_bai", "mat_status_trong_bai", "mat_status_go_tay", "disarm_mat",
         "disarm_ack_gia", "mat_cong", "cong_khong_mo_duoc", "dung_giua_cycle", "dung_giua_hold", "dung_luc_arming",
         "dung_o_hoi_da_thao", "dung_o_hoi_da_rut_pin", "dung_khi_run", "dong_khac_giua_bai", "cal_khi_dang_armed", "disarm_tay_bi_err",
         "disarm_tay_need_reset", "run_pipe_dung", "run_het_stdin", "run_het_stdin_o_cau_hoi", "loi_stdin_hold", "loi_stdin_cycle",
         "loi_stdin_armtest", "loi_stdin_go_tay", "loi_stdin_go_tay_hold",
         "loi_stdin_go_tay_cycle", "loi_stdin_go_tay_armtest", "loi_stdin_o_cau_hoi")


def main():
    exe, tool, tmp = sys.argv[1:4]
    if not pathlib.Path(tool).exists():
        print(f"BO QUA: chua co {tool} -> KHONG tinh la dat")
        return 77
    t = E2E(exe, tool, tmp)
    parts = [*PARTS, *(["day_du"] if "--day-du" in sys.argv else [])]

    def guard(name):
        try:
            getattr(t, name)()
        except Exception as e:  # noqa: BLE001
            check(False, f"{name}: {e!r}")

    with ThreadPoolExecutor(12) as pool:
        list(pool.map(guard, parts))
    return done()


if __name__ == "__main__":
    sys.exit(main())
