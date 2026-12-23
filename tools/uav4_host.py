"""Điều khiển và kiểm tra UAV-4 qua cổng nối tiếp hoặc board giả lập TCP."""

import argparse
import csv
from dataclasses import dataclass
import math
from queue import Empty, Queue
import re
from statistics import fmean, pstdev
import sys
from threading import Event, Lock, Thread, current_thread
from time import monotonic, time

import serial


INTERVAL = 0.1
STATUS_TIMEOUT = 1.0
LEG_TIMEOUT = 5.0
STATUS_LOST = "Không nhận được STATUS mới trong 1 giây."
STOPPED_OUTPUTS = (1000,) * 4
LATCHED_STATES = {"FAILSAFE", "EMERGENCY_STOP"}
STATUS_LINE = re.compile(
    r"STATE=(DISARMED|ARMING_CHECK|ARMED|CALIBRATING|FAILSAFE|EMERGENCY_STOP|CAL_WAIT) "
    r"LINK=(OK|LOST) SET=([0-9]+(?:,[0-9]+){3}) OUT=([0-9]+(?:,[0-9]+){3}) "
    r"RPM=(NA|[0-9]+) FS=([0-9]+) RXERR=([0-9]+) T=([0-9]+)"
)
CSV_COLUMNS = (
    "pc_time_s", "board_ms", "state", "link", "set1", "set2", "set3", "set4",
    "out1", "out2", "out3", "out4", "rpm", "fs", "rxerr",
)


class InputError(ValueError):
    pass


class TrialError(RuntimeError):
    pass


class SafetyError(RuntimeError):
    pass


class KeyboardStop(Exception):
    pass


def is_stop_line(line):
    return "!" in line or line.strip().upper() == "STOP"


class ArgumentParser(argparse.ArgumentParser):
    def error(self, message):
        self.print_usage(sys.stderr)
        self.exit(1, f"Lỗi tham số: {message}\n")


@dataclass(frozen=True)
class Status:
    state: str
    link: str
    targets: tuple[int, ...]
    outputs: tuple[int, ...]
    rpm: int | None
    fs: int
    rxerr: int
    board_ms: int

    @classmethod
    def parse(cls, line):
        match = STATUS_LINE.fullmatch(line)
        if match is None:
            raise SafetyError(f"Dòng STATUS sai định dạng: {line!r}")
        state, link, targets, outputs, rpm, fs, rxerr, board_ms = match.groups()
        return cls(state, link, tuple(map(int, targets.split(","))),
                   tuple(map(int, outputs.split(","))), None if rpm == "NA" else int(rpm),
                   int(fs), int(rxerr), int(board_ms))

    def csv_row(self):
        rpm = "NA" if self.rpm is None else self.rpm
        return (f"{time():.6f}", self.board_ms, self.state, self.link,
                *self.targets, *self.outputs, rpm, self.fs, self.rxerr)


class Console:
    """Đọc stdin mà luồng chính vẫn kiểm tra cổng và nhận ra EOF."""

    def __init__(self, host, one_line=False, optional=False):
        self.host = host
        self.optional = optional  # --run: hết stdin không phải là lỗi, trừ khi đang chờ xác nhận.
        self.lines = Queue()
        self.ended = Event()
        self.discarded = Event()
        self.error = None
        Thread(target=self.read, args=(one_line,), daemon=True).start()

    def read(self, one_line):
        try:
            while True:
                line = sys.stdin.readline()
                if not line:
                    break
                line = line.rstrip("\r\n")
                if is_stop_line(line):
                    self.host.request_keyboard_stop()
                elif self.optional and not self.host.confirmed and not self.host.keyboard_stop.is_set():
                    self.lines.put(line)  # Câu trả lời DA THAO có thể được đưa sẵn qua pipe.
                    self.host.confirming = False
                elif self.host.keyboard_stop.is_set() or (self.host.test_running and not self.host.confirming):
                    self.discarded.set()
                else:
                    if self.host.test_running:
                        self.host.confirming = False  # Mỗi câu hỏi nhận một câu trả lời.
                    self.lines.put(line)
                if one_line:
                    return
        except Exception as exc:
            self.error = exc
        self.ended.set()

    def report_discarded(self):
        if self.discarded.is_set():
            self.discarded.clear()
            print("Đã bỏ qua dòng nhập khi bài thử hoặc dừng khẩn đang xử lý.", flush=True)


class Host:
    def __init__(self, port, confirmed):
        self.port = port
        self.confirmed = confirmed
        self.console = None
        self.log_file = self.log = None
        self.write_lock = Lock()
        self.keyboard_stop = Event()
        self.keyboard_stop_sent = Event()
        self.keyboard_stop_error = None
        self.stop_ping = Event()
        self.ping_error = None
        self.ping_thread = None
        self.owner = current_thread()
        self.buffer = bytearray()
        self.status = None
        self.status_text = None
        self.status_requested = 0
        self.status_received = 0
        self.next_query = monotonic()
        self.status_deadline = self.next_query + STATUS_TIMEOUT
        self.test_fs = None
        self.expected_states = None
        self.score = None
        self.test_running = False
        self.confirming = False

    def start(self, log_path):
        if log_path is not None:
            self.log_file = open(log_path, "w", newline="", encoding="utf-8")
            self.log = csv.writer(self.log_file)
            self.log.writerow(CSV_COLUMNS)
        self.write(b"PING\n")
        self.next_query = monotonic()
        self.status_deadline = self.next_query + STATUS_TIMEOUT
        self.ping_thread = Thread(target=self.ping, daemon=True, name="uav4-ping")
        self.ping_thread.start()

    def write(self, data):
        with self.write_lock:
            if data != b"!\n":
                if self.keyboard_stop.is_set():
                    if current_thread() is self.owner:
                        raise KeyboardStop()
                    return
                if self.stop_ping.is_set():
                    return
            self.write_port(data)

    def write_port(self, data):
        try:
            written = self.port.write(data)
        except OSError as exc:
            raise serial.SerialException(str(exc)) from exc
        if written != len(data):
            raise serial.SerialException("Ghi cổng không đủ số byte.")

    def request_keyboard_stop(self):
        if self.keyboard_stop.is_set():
            return
        # Chặn các lần ghi mới ngay cả khi đang chờ khóa của lần ghi trước.
        self.keyboard_stop.set()
        try:
            self.write(b"!\n")
        except serial.SerialException as exc:
            self.keyboard_stop_error = exc
        finally:
            self.keyboard_stop_sent.set()

    def finish_keyboard_stop(self):
        self.keyboard_stop_sent.wait()
        if self.test_running:
            print("Bài thử bị hủy do dừng khẩn.", flush=True)
            if self.score is None:
                print("RESULT 0/1", flush=True)
            else:
                self.score.passed = min(self.score.passed, self.score.total - 1)
                self.score.report()
        self.score = None
        self.test_running = False
        self.test_fs = self.expected_states = None
        if self.keyboard_stop_error is not None:
            raise self.keyboard_stop_error
        reply = self.emergency_stop(first_sent=True)
        if reply is None:
            self.stop_ping.set()
            return False
        print(reply, flush=True)
        # Một STATUS đang chờ có thể đã được đọc trong lúc đợi ACK STOP.
        self.status_received = self.status_requested
        self.next_query = monotonic()
        while True:
            try:
                self.console.lines.get_nowait()
                self.console.discarded.set()
            except Empty:
                break
        self.console.report_discarded()
        self.keyboard_stop_sent.clear()
        self.keyboard_stop.clear()
        return True

    def ping(self):
        try:
            while not self.stop_ping.wait(INTERVAL) and self.owner.is_alive():
                if self.keyboard_stop.is_set():
                    continue
                self.check_background()
                if monotonic() >= self.status_deadline:
                    raise SafetyError(STATUS_LOST)
                self.write(b"PING\n")
        except Exception as exc:
            self.ping_error = exc
            self.stop_ping.set()

    def check_background(self):
        if current_thread() is self.owner and self.keyboard_stop.is_set():
            raise KeyboardStop()
        if self.ping_error is not None:
            raise self.ping_error
        console = self.console
        if console is not None and console.ended.is_set():
            # Lỗi đọc nghĩa là không còn nghe được lệnh dừng: luôn dừng khẩn, kể cả --run.
            if console.error is not None:
                raise SafetyError(f"Lỗi đọc bàn phím: {console.error}")
            if console.optional and (not self.confirming or not console.lines.empty()):
                return
            raise EOFError("Đã hết dữ liệu nhập (EOF).")

    def read_line(self, awaiting_stop=False):
        if b"\n" not in self.buffer:
            try:
                self.buffer.extend(self.port.read(512))
            except OSError as exc:
                raise serial.SerialException(str(exc)) from exc
        if not awaiting_stop and self.keyboard_stop.is_set():
            # Giữ ACK STOP trong bộ đệm để phần xử lý dừng khẩn đọc.
            raise KeyboardStop()
        end = self.buffer.find(b"\n")
        if end > 512 or (end < 0 and len(self.buffer) > 512):
            self.buffer.clear()
            raise SafetyError("Board gửi dòng trả lời quá dài.")
        if end < 0:
            return None
        line = bytes(self.buffer[:end]).rstrip(b"\r").decode("ascii", errors="replace")
        del self.buffer[:end + 1]
        return line

    def record_status(self, line):
        status = Status.parse(line)
        previous = self.status
        self.status, self.status_text = status, line
        self.status_received = self.status_requested
        self.status_deadline = monotonic() + STATUS_TIMEOUT
        if self.log is not None:
            self.log.writerow(status.csv_row())
            self.log_file.flush()
        if self.test_fs is None:
            return
        # T có thể quay vòng từ 2^32 - 1 về 0 khi board chạy lâu.
        if previous is not None and (status.board_ms - previous.board_ms) % (2**32) >= 2**31:
            raise SafetyError("Đồng hồ board lùi, có thể board vừa khởi động lại.")
        if status.state in LATCHED_STATES or status.link == "LOST" or status.fs != self.test_fs:
            raise SafetyError(f"Bài thử bị ngắt: {status.state}, LINK={status.link}, FS={status.fs}.")
        if self.expected_states is not None and status.state not in self.expected_states:
            raise SafetyError(f"Bài thử bị ngắt do board chuyển sang {status.state}.")

    def poll(self, awaiting_reply=False):
        self.check_background()
        if self.console is not None:
            self.console.report_discarded()
        now = monotonic()
        if now >= self.status_deadline:
            raise SafetyError(STATUS_LOST)
        if now >= self.next_query and self.status_requested == self.status_received:
            self.write(b"STATUS\n")
            self.status_requested += 1
            self.next_query += INTERVAL
            if self.next_query <= now:
                self.next_query = now + INTERVAL
        line = self.read_line()
        if not line:
            return None
        if line.startswith("STATE="):
            self.record_status(line)
        elif line.startswith("BOOT UAV4"):
            if self.test_fs is not None:
                raise SafetyError(f"Board khởi động lại giữa bài thử ({line}).")
            print(line, flush=True)
        elif line.startswith("ERR "):
            if not awaiting_reply:
                raise SafetyError(f"Board báo lỗi ngoài lượt trả lời: {line}")
        elif not line.startswith("ACK "):
            print(line, flush=True)
        return line

    def fresh_status(self, deadline=None, after_request=None):
        before = self.status_requested if after_request is None else after_request
        while self.status_received <= before:
            if deadline is not None and monotonic() >= deadline:
                raise TrialError("Hết thời gian chờ trạng thái yêu cầu.")
            self.poll()
        return self.status

    def command(self, line, show=False, deadline=None):
        words = line.upper().split()
        if not words or len(line) > 31 or not all(" " <= char <= "~" for char in line):
            raise InputError("Lệnh board phải có 1–31 ký tự ASCII in được.")
        if words == ["STATUS"]:
            self.fresh_status()
            if show:
                print(self.status_text, flush=True)
            return
        self.check_background()
        before = self.status_requested
        self.write(line.encode("ascii") + b"\n")
        if words == ["PING"]:
            return
        verb = "STOP" if words[0] == "!" else words[0]
        if deadline is None:
            deadline = monotonic() + STATUS_TIMEOUT
        while monotonic() < deadline:
            reply = self.poll(awaiting_reply=True)
            if reply == f"ACK {verb}":
                if show:
                    print(reply, flush=True)
                return before
            if reply is not None and reply.startswith("ERR "):
                raise TrialError(f"Board từ chối lệnh {line.strip()!r} ({reply}).")
        raise SafetyError(f"Không nhận được ACK {verb} trong 1 giây.")

    def prompt(self, text, confirmation=False):
        self.confirming = confirmation
        try:
            print(text, end="", flush=True)
            while True:
                self.check_background()
                try:
                    return self.console.lines.get_nowait()
                except Empty:
                    self.poll()
        finally:
            self.confirming = False

    def confirm(self):
        if self.confirmed:
            return
        if self.fresh_status().state not in (LATCHED_STATES | {"DISARMED"}):
            raise SafetyError("Board đang hoạt động trước khi xác nhận đã tháo cánh quạt.")
        run_once = self.console is None
        if run_once:
            self.confirming = True
            self.console = Console(self, one_line=True)
        answer = self.prompt("Đã tháo cả 4 cánh quạt chưa? Gõ DA THAO để xác nhận: ", confirmation=True)
        if run_once:
            self.console = None
        if answer.strip() != "DA THAO":
            raise InputError("Chưa xác nhận đã tháo cánh quạt. Không gửi lệnh ARM.")
        self.confirmed = True

    def wait_status(self, predicate, deadline, after_request=None):
        while monotonic() < deadline:
            status = self.fresh_status(deadline, after_request)
            if monotonic() <= deadline and predicate(status):
                return status
            after_request = None
        raise TrialError("Hết thời gian chờ trạng thái yêu cầu.")

    def arm(self):
        self.command("ARM")
        self.expected_states = {"ARMING_CHECK", "ARMED"}
        self.wait_status(lambda status: status.state == "ARMED", monotonic() + LEG_TIMEOUT)
        self.expected_states = {"ARMED"}

    def throttle(self, percent):
        deadline = monotonic() + LEG_TIMEOUT
        before = self.command(f"THROTTLE {percent}")
        target = (1000 + 10 * percent,) * 4
        return self.wait_status(lambda status: status.outputs == target, deadline, before)

    def disarm(self, force=False):
        status = self.fresh_status()
        if status.state in LATCHED_STATES and not force and status.outputs == STOPPED_OUTPUTS:
            return
        if not force and status.state == "DISARMED" and status.outputs == STOPPED_OUTPUTS:
            return
        try:
            if status.state == "ARMED":
                self.command("THROTTLE 0")
            self.expected_states = None
            self.send_disarm("DISARM")
        except TrialError as exc:
            raise SafetyError(f"Không xác nhận được board đã DISARM: {exc}") from exc

    def send_disarm(self, line, show=False):
        deadline = monotonic() + STATUS_TIMEOUT
        try:
            before = self.command(line, show=show, deadline=deadline)
        except TrialError as exc:
            if "ERR NEED_RESET" in str(exc):
                raise  # Board đã dừng và khóa sẵn.
            raise SafetyError(f"Board không nhận lệnh DISARM, chuyển sang dừng khẩn. {exc}") from exc
        try:
            self.wait_status(lambda s: s.state == "DISARMED" and s.outputs == STOPPED_OUTPUTS,
                             deadline, before)
        except TrialError as exc:
            raise SafetyError(f"Không xác nhận được board đã DISARM: {exc}") from exc

    def shutdown(self, emergency):
        self.stop_ping.set()
        try:
            if self.ping_thread is not None and self.ping_thread.ident is not None:
                self.ping_thread.join(timeout=0.2)
        except KeyboardInterrupt:
            emergency = True
            raise
        finally:
            try:
                if emergency:
                    self.emergency_stop()
            finally:
                try:
                    self.port.close()
                finally:
                    if self.log_file is not None:
                        self.log_file.close()

    def emergency_stop(self, first_sent=False):
        for attempt in range(3):
            try:
                if attempt != 0 or not first_sent:
                    self.write(b"!\n")
                deadline = monotonic() + 0.2
                while monotonic() < deadline:
                    line = self.read_line(awaiting_stop=True)
                    if line == "ACK STOP":
                        return line
                    if line and line.startswith("STATE="):
                        status = Status.parse(line)
                        if self.log is not None:
                            self.log.writerow(status.csv_row())
                        if status.state == "EMERGENCY_STOP" and status.outputs == STOPPED_OUTPUTS:
                            return line
            except (serial.SerialException, KeyboardInterrupt):
                if first_sent:
                    raise
                # Đang đóng công cụ: vẫn thử lại khi cổng lỗi hoặc nhận thêm Ctrl+C.
                continue
            except Exception:
                continue
        print("Chưa nhận được xác nhận dừng khẩn từ board.", file=sys.stderr, flush=True)


@dataclass
class Score:
    name: str
    total: int
    tried: int = 0
    passed: int = 0

    def report(self):
        print(f"RESULT {self.passed}/{self.total}", flush=True)
        if self.name == "armtest":
            errors = self.tried - self.passed
            rate = f"{100 * errors / self.tried:.2f}%" if self.tried else "chưa có lượt thử"
            print(f"Lỗi arming: {errors}/{self.tried} lượt đã thử ({rate}).", flush=True)


def cycle(host, score, percent):
    for index in range(1, score.total + 1):
        score.tried += 1
        try:
            host.throttle(percent)
            host.throttle(0)
        except TrialError as exc:
            print(f"Lượt {index} lỗi: {exc}", file=sys.stderr, flush=True)
            if index < score.total:
                try:
                    host.throttle(0)
                except TrialError as recovery:
                    raise SafetyError(f"Không xác nhận được ga đã về 0: {recovery}") from recovery
        else:
            score.passed += 1
            print(f"Lượt {index}/{score.total}: đạt.", flush=True)


def armtest(host, score):
    for index in range(1, score.total + 1):
        score.tried += 1
        try:
            host.arm()
        except TrialError as exc:
            print(f"Lượt ARM {index} lỗi: {exc}", file=sys.stderr, flush=True)
            host.disarm(force=True)
        else:
            host.disarm(force=True)
            score.passed += 1


def hold(host, percent, seconds):
    status = host.throttle(percent)
    deadline = monotonic() + seconds
    samples = []
    while True:
        if status.rpm is not None:
            samples.append(status.rpm)
        try:
            status = host.fresh_status(deadline)
        except TrialError:
            break
        if monotonic() > deadline:
            break
    if not samples:
        print("RPM = NA. Board chưa nhận được xung từ cảm biến tốc độ.", flush=True)
        return
    average, deviation = fmean(samples), pstdev(samples)
    stability = f"{100 * deviation / average:.2f}%" if average else "không tính được khi RPM = 0"
    print(f"RPM trung bình {average:.2f}, độ lệch chuẩn {deviation:.2f}, "
          f"độ ổn định {stability} ({len(samples)} mẫu).", flush=True)


def test_args(name, args):
    usage = {"cycle": "cycle <số lượt> <ga %>", "hold": "hold <ga %> <giây>",
             "armtest": "armtest <số lượt>"}
    try:
        if name == "cycle":
            count, percent = map(int, args)
            if count > 0 and 0 <= percent <= 30:
                return count, percent
        elif name == "hold":
            percent_text, seconds_text = args
            percent, seconds = int(percent_text), float(seconds_text)
            if 0 <= percent <= 30 and math.isfinite(seconds) and seconds > 0:
                return percent, seconds
        else:
            (count,) = map(int, args)
            if count > 0:
                return (count,)
    except ValueError:
        pass
    raise InputError(f"Cú pháp: {usage[name]}. Ga 0–30%, số lượt và thời gian phải lớn hơn 0.")


def validate_run(line):
    words = line.upper().split()
    if not words or "\n" in line or "\r" in line:
        raise InputError("--run cần đúng một lệnh trên một dòng.")
    verb, *args = words
    if verb == "CAL":
        raise InputError("CAL chỉ dùng ở chế độ gõ tay. Hãy mở công cụ mà không có --run.")
    if verb in {"CYCLE", "HOLD", "ARMTEST"}:
        test_args(verb.lower(), args)
        return
    if verb == "QUIT" and not args:
        return
    if len(line) <= 31 and all(" " <= char <= "~" for char in line):
        simple = {"ARM", "DISARM", "STOP", "!", "RESET", "PING", "STATUS", "HELP"}
        if verb in simple and not args:
            return
        if verb == "SET" and len(args) == 2 and args[0] in {"M1", "M2", "M3", "M4"}:
            args = args[1:]
        elif verb not in {"THROTTLE", "UP", "DOWN"}:
            raise InputError(f"Sai cú pháp lệnh {verb!r}. Xem các lệnh board bằng --run HELP.")
        if len(args) == 1 and re.fullmatch(r"[0-9]{1,4}", args[0]) and int(args[0]) <= 30:
            return
    raise InputError("Sai cú pháp lệnh board. Dùng lệnh ASCII tối đa 31 ký tự, ga nguyên 0–30%.")


def test_start(host):
    status = host.fresh_status()
    if status.state in LATCHED_STATES:
        raise InputError(f"Board đang ở {status.state}. Kiểm tra nguyên nhân dừng trước, "
                         "rồi gửi RESET để về DISARMED và chạy lại bài thử.")
    if status.state not in {"DISARMED", "ARMED"} or status.link != "OK":
        raise SafetyError(f"Không bắt đầu bài thử được ở {status.state} (LINK={status.link}).")
    return status


def run_test(host, name, args):
    host.test_running = True
    if name != "hold":
        host.score = Score(name, args[0])
    start = test_start(host)
    if not host.confirmed:
        host.confirm()
        start = test_start(host)
    host.test_fs = start.fs
    passed = True
    try:
        if name == "armtest":
            if start.state != "DISARMED":
                host.disarm(force=True)
            armtest(host, host.score)
        else:
            if start.state == "DISARMED":
                host.arm()
            host.expected_states = {"ARMED"}
            if name == "cycle":
                cycle(host, host.score, args[1])
            else:
                hold(host, *args)
    except TrialError as exc:
        print(f"Bài thử lỗi: {exc}", file=sys.stderr, flush=True)
        passed = False
    if name != "armtest" or not passed:
        host.disarm(force=True)
    host.check_background()
    host.test_running = False
    host.test_fs = None
    if host.score is not None:
        passed = passed and host.score.passed == host.score.total
        host.score.report()
        host.score = None
    return passed


def execute(host, line):
    if is_stop_line(line):
        host.command("!", show=True)
        return True
    words = line.split()
    if not words:
        return True
    name = words[0].lower()
    if name in {"cycle", "hold", "armtest"}:
        return run_test(host, name, test_args(name, words[1:]))
    if name == "quit":
        if len(words) != 1:
            raise InputError("Cú pháp: quit")
        return None
    if name == "arm" and len(words) == 1:
        host.confirm()
    if name == "cal" and len(words) >= 2 and words[1].lower() == "begin":
        if host.fresh_status().state != "DISARMED":
            raise InputError("Chỉ gửi CAL BEGIN khi board đang DISARMED.")
        confirmation = host.prompt("Đã tháo cánh quạt và rút pin ESC chưa? Gõ DA RUT PIN: ", confirmation=True)
        if confirmation.strip() != "DA RUT PIN":
            raise InputError("Chưa xác nhận đã tháo cánh quạt và rút pin ESC. Đã hủy CAL BEGIN.")
        if host.fresh_status().state != "DISARMED":
            raise InputError("Chỉ gửi CAL BEGIN khi board đang DISARMED.")
    if name == "disarm" and len(words) == 1:
        host.send_disarm(line, show=True)
    else:
        host.command(line, show=True)
    return True


def main():
    parser = ArgumentParser(description="Điều khiển bàn thử UAV-4 qua UART.")
    parser.add_argument("port", metavar="cổng", help="Ví dụ COM5 hoặc socket://127.0.0.1:5555")
    parser.add_argument("--run", metavar="lệnh", help="Chạy một lệnh rồi thoát")
    parser.add_argument("--log", metavar="f.csv", help="Ghi các dòng STATUS vào CSV")
    parser.add_argument("--da-thao-canh", action="store_true", help="Xác nhận đã tháo cánh quạt")
    args = parser.parse_args()
    if args.run is not None:
        try:
            validate_run(args.run)
        except InputError as exc:
            print(f"Lỗi: {exc}", file=sys.stderr, flush=True)
            return 1
    try:
        port = serial.serial_for_url(args.port, baudrate=115200, timeout=0.01,
                                     write_timeout=0.1, do_not_open=True)
    except (OSError, ValueError) as exc:
        print(f"Không mở được cổng {args.port!r}: {exc}", file=sys.stderr, flush=True)
        return 2

    host = Host(port, args.da_thao_canh)
    code, emergency = 0, True
    opened = False
    message = None
    try:
        try:
            port.open()
        except (OSError, ValueError) as exc:
            code = 2
            print(f"Không mở được cổng {args.port!r}: {exc}", file=sys.stderr, flush=True)
            return code
        opened = True
        host.start(args.log)
        if args.run is not None:
            if sys.stdin is not None:
                host.console = Console(host, optional=True)
            try:
                try:
                    code = int(execute(host, args.run) is False)
                except InputError as exc:
                    code, message = 1, str(exc)
                host.disarm()
                host.check_background()
            except KeyboardStop:
                host.finish_keyboard_stop()
                emergency = False
                return 1
        else:
            host.console = Console(host)
            print("Gõ HELP để xem lệnh board, quit để thoát, !, STOP hoặc Ctrl+C để dừng khẩn.", flush=True)
            while True:
                try:
                    if execute(host, host.prompt("uav4> ")) is None:
                        host.disarm()
                        host.check_background()
                        break
                except KeyboardStop:
                    if not host.finish_keyboard_stop():
                        emergency = False
                        return 1
                except (InputError, TrialError) as exc:
                    host.test_running = False
                    print(f"Lỗi: {exc}", file=sys.stderr, flush=True)
                    if host.score is not None:
                        host.score.report()
                        host.score = None
        emergency = False
    except serial.SerialException as exc:
        code, message = 2, f"Mất kết nối với cổng {args.port!r}: {exc}"
    except KeyboardInterrupt:
        code, message = 1, "Đã nhận Ctrl+C."
    except (InputError, TrialError, SafetyError, EOFError) as exc:
        code, message = 1, str(exc)
    except Exception as exc:
        code, message = 1, f"Lỗi bất ngờ: {exc}"
    finally:
        try:
            host.shutdown(emergency and (opened or port.is_open))
        except (OSError, KeyboardInterrupt) as exc:
            if code == 0:
                code = 1
            if message is None:
                message = f"Lỗi khi đóng công cụ: {exc}"
    if message is not None:
        print(message, file=sys.stderr, flush=True)
    if host.score is not None:
        host.score.report()
    return code


if __name__ == "__main__":
    sys.exit(main())
