"""Board gia lap (docs/DAC-TA.md muc 6, 9). Dung: test_sim.py <uav4_sim.exe> <uav4_sim CAL=1.exe>"""
import sys
import time
from concurrent.futures import ThreadPoolExecutor

sys.dont_write_bytecode = True
from simlib import STOP4, Client, Sim, check, done


def reconnect(sim, old, partial, states=("FAILSAFE", "DISARMED")):
    """Gui not 'partial' roi ngat, noi lai ngay; tra ve (client moi, STATUS dau tien)."""
    if partial:
        old.send(partial)
    t0 = time.monotonic()
    old.close()
    safe = sim.safe_after(t0)          # truoc khi noi lai: ga phai ve 1000 ngay ca khi con du lieu ton
    check(safe is not None and safe <= 0.4,
          f"mat TCP ({len(partial)} byte ton): ga ve 1000 us sau {'>3 s' if safe is None else f'{safe * 1000:.0f} ms'}"
          " (can <= 400)")
    new = Client(sim.port)
    s = new.status()
    dt = time.monotonic() - t0
    check(dt >= 0.4, f"sim nhan khach moi sau {dt * 1000:.0f} ms (can >= 400)")
    check(s["out"] == STOP4 and s["state"] in states,
          f"sau mat TCP ({len(partial)} byte ton): {s['state']} {s['out']}")
    return new, s


def plain(exe, _):
    with Sim(exe) as sim:
        c = Client(sim.port)
        s = c.status()
        check(s["state"] == "DISARMED" and s["out"] == STOP4 and s["rpm"] == "NA", f"luc dau: {s}")
        c.arm_throttle(20)
        a = c.status()
        w = time.monotonic()
        check(a["state"] == "ARMED" and a["out"] == [1200] * 4, f"ga 20%: {a['state']} {a['out']}")
        c.keep(1.5)
        b = c.status()
        drift = (b["t"] - a["t"]) - (time.monotonic() - w) * 1000
        check(abs(drift) < 100, f"T lech thoi gian thuc {drift:.0f} ms trong 1,5 s")
        time.sleep(0.45)  # van noi nhung im lang
        s = c.status()
        check(s["state"] == "FAILSAFE" and s["out"] == STOP4, f"im 450 ms: {s['state']} {s['out']}")

        check(c.cmd("RESET", "ACK RESET"), "RESET khong ACK")
        c.arm_throttle(20)
        c, s = reconnect(sim, c, "THROTTLE 3", ("FAILSAFE",))
        c, s = reconnect(sim, c, "RESET", ("FAILSAFE",))  # dong do khong duoc chay

        second = Client(sim.port)
        second.send("STATUS\n")
        check(second.wait("STATE=", 0.5) is None, "khach thu 2 duoc phuc vu cung luc")
        check(c.status()["state"] == "FAILSAFE", "khach 1 hong khi co khach 2")
        second.close()
        c.close()


def flood(exe, _):
    """Byte ton luc ngat khong duoc giu lien ket."""
    with Sim(exe) as sim:
        c = Client(sim.port)
        c.arm_throttle(20)
        c, _s = reconnect(sim, c, "PING\n" * 800, ("FAILSAFE",))
        check(c.cmd("RESET", "ACK RESET"), "RESET khong ACK sau khi noi lai")
        c.arm_throttle(20)
        c, _s = reconnect(sim, c, "PING\n" * 800 + "THROTTLE 30\n", ("FAILSAFE",))
        c.close()


def rpm(exe, _):
    with Sim(exe, rpm=True) as sim:
        c = Client(sim.port)
        c.arm_throttle(0)

        def rpm_at(line, out):
            check(c.cmd(line, "ACK SET"), f"{line} khong ACK")
            s = c.until(lambda s: s["out"] == out, 2.0)
            check(s["out"] == out, f"{line}: OUT {s['out']}")
            return int(s["rpm"]) if s["rpm"] not in (None, "NA") else -1

        rpm_at("SET M2 10", [1000, 1100, 1000, 1000])
        a = rpm_at("SET M1 20", [1200, 1100, 1000, 1000])
        b = rpm_at("SET M2 30", [1200, 1300, 1000, 1000])
        d = rpm_at("SET M1 30", [1300, 1300, 1000, 1000])
        check(a > 0 and b == a, f"--rpm phai theo M1, doi M2 lam RPM doi {a} -> {b}")
        check(a > 0 and abs(d / a - 1.5) < 0.02, f"--rpm khong ti le voi xung M1: {a} @1200, {d} @1300")
        c.close()


def cal_off(exe, _):
    with Sim(exe) as sim:
        c = Client(sim.port)
        c.send("PING\n")
        check(c.cmd("CAL BEGIN M1", "ERR CAL_DISABLED"), "ban mac dinh khong tat CAL")
        check(c.cmd("CAL HIGH M1", "ERR CAL_DISABLED"), "CAL HIGH khi tat")
        check(c.status()["out"] == STOP4, "CAL tat ma co xung")
        c.close()


def cal_start(c):
    c.send("PING\n")
    check(c.cmd("CAL BEGIN M1", "ACK CAL"), "CAL BEGIN")
    check(c.cmd("CAL HIGH M1", "ACK CAL"), "CAL HIGH")
    s = c.status()
    check(s["state"] == "CALIBRATING" and s["out"] == [2000, 1000, 1000, 1000], f"HIGH: {s}")


def cal_expired(_, exe):
    with Sim(exe) as sim:
        c = Client(sim.port)
        cal_start(c)
        t0 = time.monotonic()
        s = c.until(lambda s: s["state"] != "CALIBRATING", 11.0)
        dt = time.monotonic() - t0
        check(9.8 <= dt <= 10.5 and s["state"] == "DISARMED" and s["out"] == STOP4,
              f"het han HIGH sau {dt:.2f} s: {s['state']} {s['out']}")
        c, _s = reconnect(sim, c, "PING\n" * 800, ("DISARMED",))
        c.close()


def cal_drop(_, exe):
    with Sim(exe) as sim:
        c = Client(sim.port)
        cal_start(c)
        c, _s = reconnect(sim, c, "PING\n" * 800, ("FAILSAFE",))
        c.close()


def guard(part):
    try:
        part(sys.argv[1], sys.argv[2])
    except Exception as e:  # noqa: BLE001 - loi nao cung la truot
        check(False, f"{part.__name__}: {e!r}")


if __name__ == "__main__":
    with ThreadPoolExecutor(6) as pool:
        list(pool.map(guard, (plain, flood, rpm, cal_off, cal_expired, cal_drop)))
    sys.exit(done())
