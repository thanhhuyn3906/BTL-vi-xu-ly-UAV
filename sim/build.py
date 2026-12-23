"""Build board gia lap: python sim/build.py [--fw <thu muc firmware>] [--out <file exe>] [--cal]"""
import argparse
import pathlib
import subprocess
import sys

SIM = pathlib.Path(__file__).resolve().parent


def build(fw, out, cal=False):
    """Tra ve (ma thoat, thong bao cua gcc)."""
    fw, out = pathlib.Path(fw), pathlib.Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    src = fw / "Core" / "Src"
    flags = ["-std=gnu11", "-O1", "-Wall", f"-I{SIM / 'stub'}", f"-I{fw / 'Core' / 'Inc'}"]
    if cal:
        flags.append("-DCAL_ENABLED=1U")
    obj = out.with_suffix(".main.o")
    cmds = [
        ["gcc", *flags, "-Dmain=fw_main", "-c", str(src / "main.c"), "-o", str(obj)],
        ["gcc", *flags, "-static", str(SIM / "sim_main.c"), str(obj),
         *(str(src / n) for n in ("command.c", "safety.c", "motor_control.c", "ramp.c")),
         "-o", str(out), "-lws2_32", "-lwinmm"],
    ]
    log = ""
    for cmd in cmds:
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=60)
        log += r.stderr
        if r.returncode:
            return r.returncode, log
    return 0, log


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--fw", default=SIM.parent)
    ap.add_argument("--out", default=SIM / "build" / "uav4_sim.exe")
    ap.add_argument("--cal", action="store_true", help="bien dich voi CAL_ENABLED=1")
    a = ap.parse_args()
    code, text = build(a.fw, a.out, a.cal)
    sys.stderr.write(text)
    if code == 0:
        print(f"OK {a.out}")
    sys.exit(code)
