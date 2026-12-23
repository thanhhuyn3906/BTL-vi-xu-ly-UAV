"""Dung chung cho test_sim.py va test_e2e.py: chay sim, noi TCP, doc STATUS."""
import pathlib
import queue
import re
import socket
import subprocess
import threading
import time

STATUS_RE = re.compile(
    r"^STATE=(\w+) LINK=(OK|LOST) SET=(\d+),(\d+),(\d+),(\d+) OUT=(\d+),(\d+),(\d+),(\d+) "
    r"RPM=(-?\d+|NA) FS=(\d+) RXERR=(\d+) T=(\d+)$")

fails = []
count = [0]


def check(ok, what):
    count[0] += 1
    if not ok:
        fails.append(what)
        print(f"FAIL {what}", flush=True)


def done():
    print(f"checks={count[0]} fails={len(fails)}")
    return 1 if fails or not count[0] else 0


class Sim:
    def __init__(self, exe, rpm=False):
        args = [str(pathlib.Path(exe).resolve()), "--port", "0"] + (["--rpm"] if rpm else [])
        self.proc = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        out = queue.Queue()
        self.log = []  # (thoi diem doc duoc, dong sim in ra)

        def read():
            for text in iter(self.proc.stdout.readline, ""):
                self.log.append((time.monotonic(), text.strip()))
                out.put(text)

        threading.Thread(target=read, daemon=True).start()
        try:
            line = out.get(timeout=5).strip()
        except queue.Empty:
            line = ""
        m = re.match(r"SIM READY (\d+)$", line)
        if not m:
            self.close()
            raise RuntimeError(f"sim khong in SIM READY: {line!r}")
        self.port = int(m.group(1))

    def safe_after(self, t0, timeout=3.0):
        """Giay tu t0 toi khi sim bao 4 kenh da 1000 sau khi mat khach; None neu khong thay."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for t, line in list(self.log):
                if t >= t0 and line.startswith("SIM SAFE "):
                    return t - t0
            time.sleep(0.005)
        return None

    def close(self):
        self.proc.kill()
        self.proc.wait(timeout=5)

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


class Client:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=3)
        self.sock.settimeout(0.02)
        self.buf = b""
        self.lines = []
        self.last_ping = 0.0

    def send(self, text):
        self.sock.sendall(text.encode())

    def pump(self):
        try:
            data = self.sock.recv(4096)
        except (socket.timeout, TimeoutError):
            return
        self.buf += data
        while b"\r\n" in self.buf:
            line, self.buf = self.buf.split(b"\r\n", 1)
            self.lines.append(line.decode("ascii", "replace"))

    def keep(self, seconds):
        """Cho, gui PING moi 100 ms."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if time.monotonic() - self.last_ping >= 0.1:
                self.send("PING\n")
                self.last_ping = time.monotonic()
            self.pump()

    def wait(self, prefix, timeout=2.0):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            for i, line in enumerate(self.lines):
                if line.startswith(prefix):
                    del self.lines[:i + 1]
                    return line
            self.pump()
        return None

    def cmd(self, text, reply):
        """Gui 1 lenh, cho dung NGUYEN DONG tra loi."""
        self.lines.clear()
        self.send(text + "\n")
        end = time.monotonic() + 2.0
        while time.monotonic() < end:
            if reply in self.lines:
                return True
            self.pump()
        return False

    def status(self, timeout=2.0):
        self.lines.clear()
        self.send("STATUS\n")
        line = self.wait("STATE=", timeout)
        m = STATUS_RE.match(line or "")
        if not m:
            check(False, f"STATUS sai hoac khong co: {line!r}")
            return {"state": None, "out": [], "rpm": None, "fs": -1, "t": 0}
        g = m.groups()
        return {"state": g[0], "link": g[1], "out": [int(x) for x in g[6:10]],
                "rpm": g[10], "fs": int(g[11]), "t": int(g[13])}

    def until(self, ok, timeout=3.0):
        """Hoi STATUS (kem PING) toi khi ok(status) dung; qua han tra ve status cuoi."""
        end = time.monotonic() + timeout
        while True:
            self.keep(0.05)
            s = self.status()
            if ok(s) or time.monotonic() >= end:
                return s

    def arm_throttle(self, pct):
        self.send("PING\n")
        check(self.cmd("ARM", "ACK ARM"), "ARM khong ACK")
        self.until(lambda s: s["state"] == "ARMED", 3.0)
        check(self.cmd(f"THROTTLE {pct}", "ACK THROTTLE"), "THROTTLE khong ACK")
        self.until(lambda s: s["out"] == [1000 + 10 * pct] * 4, 2.0)

    def close(self):
        self.sock.close()


STOP4 = [1000, 1000, 1000, 1000]
