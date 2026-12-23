"""Chay tat ca test: python tests/chay_test.py [--day-du] [--fw <thu muc firmware khac>]
Ma thoat 0 chi khi moi phan DAT; co phan HONG hoac BO QUA thi 1."""
import argparse
import glob
import os
import pathlib
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor

sys.dont_write_bytecode = True
TESTS = pathlib.Path(__file__).resolve().parent
ROOT = TESTS.parent
sys.path.insert(0, str(ROOT / "sim"))
import build as sim_build  # noqa: E402

LOGIC_SRC = ("command.c", "safety.c", "motor_control.c", "ramp.c")
POOL = ThreadPoolExecutor(os.cpu_count() or 4)  # chay lenh con


def sh(cmd, timeout=60):
    try:
        r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, errors="replace", timeout=timeout)
    except subprocess.TimeoutExpired:
        return 124, f"qua gio {timeout} s"
    except OSError as e:
        return 127, str(e)
    return r.returncode, r.stdout + r.stderr


class Fail(Exception):
    pass


def compile_or_fail(cmd):
    code, out = sh(cmd)
    if code:
        errs = [ln for ln in out.splitlines() if "error" in ln or "undefined" in ln]
        raise Fail("khong bien dich duoc: " + " | ".join(errs[:4] or [out[-400:]]))


def run_cases(exe):
    code, out = sh([exe, "--list"])
    names = out.split()
    if code or not names:
        raise Fail(f"khong lay duoc danh sach ca ({code})")
    results = list(POOL.map(lambda n: (n, *sh([exe, n], 30)), names))
    bad = []
    for name, rc, text in results:
        if rc:
            lines = [ln.strip() for ln in text.splitlines() if ln.startswith("  ")]
            why = lines[0][:200] if lines else f"ma thoat {rc} (crash/treo)"
            bad.append(f"{name}: {why}")
    return ("HONG" if bad else "DAT"), f"{len(names) - len(bad)}/{len(names)} ca", bad


def c_part(fw, out, name, test, core=(), defines=(), with_main=False, rename=()):
    """Bien dich 1 bo test C roi chay tung ca."""
    src = fw / "Core" / "Src"
    flags = ["-std=gnu11", "-O1", "-Wall", f"-I{ROOT / 'sim' / 'stub'}", f"-I{fw / 'Core' / 'Inc'}", f"-I{TESTS}",
             *defines]
    objs = []
    if with_main:
        objs.append(out / f"{name}_main.o")
        compile_or_fail(["gcc", *flags, "-Dmain=fw_main", "-c", src / "main.c", "-o", objs[-1]])
    for file, extra in rename:
        objs.append(out / f"{name}_{file}.o")
        compile_or_fail(["gcc", *flags, *extra, "-c", src / file, "-o", objs[-1]])
    exe = out / f"{name}.exe"
    compile_or_fail(["gcc", *flags, TESTS / test, *objs, *(src / n for n in core), "-o", exe])
    return run_cases(exe)


def script_part(script, *args, timeout=90):
    code, out = sh([sys.executable, "-B", TESTS / script, *args], timeout)
    lines = out.splitlines()
    if code == 77:
        return "BO QUA", lines[-1] if lines else "", []
    bad = [ln[5:][:300] for ln in lines if ln.startswith("FAIL ")]
    if code and not bad:
        bad = [out[-500:]]
    return ("HONG" if code else "DAT"), lines[-1] if lines else "", bad


def arm_part(fw, out, cal):
    """cal=None: ban mac dinh (khong truyen CAL_ENABLED); cal=1: bat hieu chuan."""
    env = os.environ.get("ARM_GCC_BIN")
    found = sorted(glob.glob(env or "D:/STM32/STM32CubeIDE_2.3.0/STM32CubeIDE/plugins/"
                             "com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.*/tools/bin"))
    if not found:
        return "BO QUA", "khong co arm-none-eabi-gcc", []
    gcc = pathlib.Path(found[-1]) / "arm-none-eabi-gcc.exe"
    obj_dir = out / ("arm_cal1" if cal else "arm_macdinh")
    obj_dir.mkdir(parents=True, exist_ok=True)
    cpu = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard"]
    inc = [f"-I{fw / p}" for p in ("Core/Inc", "Drivers/STM32F4xx_HAL_Driver/Inc",
                                   "Drivers/STM32F4xx_HAL_Driver/Inc/Legacy",
                                   "Drivers/CMSIS/Device/ST/STM32F4xx/Include", "Drivers/CMSIS/Include")]
    flags = [*cpu, "-std=gnu11", "-Os", "-Wall", "-ffunction-sections", "-fdata-sections",
             "-DUSE_HAL_DRIVER", "-DSTM32F405xx", *(["-DCAL_ENABLED=1U"] if cal else []), *inc]
    sources = [*(fw / "Core" / "Src").glob("*.c"), *(fw / "Core" / "Startup").glob("*.s"),
               *(fw / "Drivers" / "STM32F4xx_HAL_Driver" / "Src").glob("*.c")]

    def one(src):
        obj = obj_dir / (src.stem + ".o")
        return obj, *sh([gcc, *flags, "-c", src, "-o", obj])

    results = list(POOL.map(one, sources))
    logs = [r[2] for r in results]
    ok = all(r[1] == 0 for r in results)
    if ok:
        code, text = sh([gcc, *cpu, *(r[0] for r in results), f"-T{fw / 'STM32F405RGTX_FLASH.ld'}",
                         "--specs=nano.specs", "-u", "_printf_float", "-u", "_scanf_float", "-Wl,--gc-sections",
                         "-static", "-Wl,--start-group", "-lc", "-lm", "-Wl,--end-group",
                         "-o", obj_dir / "uav4.elf"])
        logs.append(text)
        ok = code == 0
    lines = "\n".join(logs).splitlines()
    warn = [ln for ln in lines if "warning:" in ln]
    err = [ln for ln in lines if "error:" in ln or "undefined reference" in ln]
    bad = (err + warn)[:5]
    if not ok and not bad:
        bad = [logs[-1][-400:]]
    return ("DAT" if ok and not warn else "HONG"), f"{len(sources)} file, {len(err)} loi, {len(warn)} canh bao", bad


def cproject_part(fw):
    """Muc 7: khong con duong dan include tro toi thu muc khong ton tai."""
    total, missing = 0, set()
    for opt in ET.parse(fw / ".cproject").iter("option"):
        if opt.get("valueType") != "includePath":
            continue
        for item in opt.findall("listOptionValue"):
            raw = item.get("value").strip('"')
            rel = raw.replace("${workspace_loc:/${ProjName}/", "").rstrip("}").removeprefix("../")
            total += 1
            if not (fw / rel).is_dir():
                missing.add(rel)
    return ("HONG" if missing or not total else "DAT"), f"{total} duong dan include", sorted(missing)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--fw", type=pathlib.Path, default=ROOT, help="firmware can test (Core, Drivers, .cproject)")
    ap.add_argument("--day-du", action="store_true", help="them cycle 100 20 (lau hon)")
    a = ap.parse_args()
    fw = a.fw.resolve()
    out = TESTS / "build" if fw == ROOT else fw / "tests" / "build"
    out.mkdir(parents=True, exist_ok=True)
    sim_exe = (ROOT / "sim" / "build" if fw == ROOT else out) / "uav4_sim.exe"
    t0 = time.monotonic()
    parts_pool = ThreadPoolExecutor(12)

    sim_cal_exe = out / "uav4_sim_cal.exe"

    def build_sim():
        code, log = sim_build.build(fw, sim_exe)
        if not code:
            code, more = sim_build.build(fw, sim_cal_exe, cal=True)
            log += more
        if code:
            raise Fail("khong build duoc sim: " + log[:400])
        warns = [ln for ln in log.splitlines() if "warning:" in ln]
        return ("HONG" if warns else "DAT"), str(sim_exe), warns[:3]

    sim_job = parts_pool.submit(build_sim)

    def need_sim(func):
        def run():
            sim_job.result()
            return func()
        return run

    core, cal0, cal1 = LOGIC_SRC, ("-DCAL_ENABLED=0U",), ("-DCAL_ENABLED=1U", "-DTEST_CAL=1")
    parts = {
        "logic mac dinh": lambda: c_part(fw, out, "logicmd", "test_logic.c", core, (), True),
        "logic CAL=0": lambda: c_part(fw, out, "logic0", "test_logic.c", core, cal0, True),
        "logic CAL=1": lambda: c_part(fw, out, "logic1", "test_logic.c", core, cal1, True),
        "tich hop uart": lambda: c_part(fw, out, "tich", "test_logic.c", core, ("-DREAL_UART",
                                        "-Wno-unused-function"), True,
                                        [("uart_link.c", ["-Duart_link_read=real_uart_link_read"])]),
        "rpm.c": lambda: c_part(fw, out, "rpm", "test_rpm.c", ("rpm.c",)),
        "uart_link.c": lambda: c_part(fw, out, "uart", "test_uart.c", ("uart_link.c",)),
        "sim": need_sim(lambda: script_part("test_sim.py", sim_exe, sim_cal_exe)),
        "dau-cuoi": need_sim(lambda: script_part("test_e2e.py", sim_exe, fw / "tools" / "uav4_host.py", out,
                                                 *(["--day-du"] if a.day_du else []),
                                                 timeout=400 if a.day_du else 90)),
        "ARM mac dinh": lambda: arm_part(fw, out, None),
        "ARM CAL=1": lambda: arm_part(fw, out, 1),
        ".cproject": lambda: cproject_part(fw),
    }
    jobs = {"build sim": sim_job, **{n: parts_pool.submit(f) for n, f in parts.items()}}
    tally = {"DAT": 0, "HONG": 0, "BO QUA": 0}
    for name, job in jobs.items():
        try:
            state, info, bad = job.result()
        except Exception as e:  # noqa: BLE001
            state, info, bad = "HONG", str(e)[:500], []
        tally[state] += 1
        print(f"[{state:6}] {name}: {info}")
        for line in bad:
            print(f"           - {line}")
    print(f"TONG: {tally['DAT']} dat, {tally['HONG']} hong, {tally['BO QUA']} bo qua; "
          f"{time.monotonic() - t0:.1f} s; fw={fw}")
    return 1 if tally["HONG"] or tally["BO QUA"] else 0


if __name__ == "__main__":
    sys.exit(main())
