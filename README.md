# UAV-4: Điều khiển 4 ESC/BLDC bằng STM32F405RGT6

Firmware C/HAL cho board WeAct STM32F405RGT6 (thạch anh 8 MHz), build bằng STM32CubeIDE.
Đồ án vi xử lý, nhận lệnh từ máy tính qua UART (không dùng iBUS/receiver). Bàn thử cố định.

**Người mới: đọc và làm theo [docs/HUONG_DAN.md](docs/HUONG_DAN.md).** Đặc tả: [docs/DAC-TA.md](docs/DAC-TA.md).

## An toàn
- **Tháo cánh quạt.** Kẹp chặt động cơ. Không thử bay.
- Pin ESC đi qua cầu chì; một người giữ chỗ ngắt pin.
- Dừng khẩn, chắc nhất là **rút pin**. Trong công cụ: `!` hoặc `STOP` + Enter (mọi lúc, cả giữa bài thử và ở câu hỏi xác nhận; chạy kiểu `--run` thì dừng rồi thoát), hoặc Ctrl+C (dừng và thoát).
- Rút dây TXD để thử mất lệnh chỉ khi **không nối ESC**.

## Tính năng
- 4 kênh PWM 50 Hz (xung 1000–2000 µs) trên TIM3: PC6, PC7, PC8, PC9
- UART1 115200 8N1 (PA9 TX, PA10 RX), mức 3,3 V
- Ramp ga, giới hạn ga 30 % (`config.h`)
- Trạng thái: DISARMED, ARMING_CHECK, ARMED, CALIBRATING, FAILSAFE, EMERGENCY_STOP, CAL_WAIT
- Mất lệnh quá 300 ms thì dừng (failsafe), không tự ARM lại
- Watchdog IWDG khoảng 100 ms
- Đo RPM bằng input capture TIM5 CH1 (PA0), 1 xung mỗi vòng

## Lệnh UART
`ARM`, `DISARM`, `STOP`, `RESET`, `PING`, `STATUS`, `HELP`
`SET M1..M4 <pct>`, `THROTTLE <pct>`, `UP <pct>`, `DOWN <pct>` (số nguyên 0–30)
Ký tự `!` = dừng khẩn cấp, ở bất cứ đâu trong dòng.

Hiệu chuẩn ESC **mặc định tắt** (`ERR CAL_DISABLED`). Bản biên dịch với `CAL_ENABLED=1` có
`CAL BEGIN M<n>`, `CAL HIGH M<n>`, `CAL LOW`. Nguy hiểm: làm đúng bước 10 của hướng dẫn.

## Công cụ máy tính
Cần Python 3.10 trở lên và pyserial (`python -m pip install pyserial`). Chạy tại thư mục này:

```
python tools/uav4_host.py COM5
python tools/uav4_host.py COM5 --run "STATUS"
python tools/uav4_host.py COM5 --run "cycle 100 20" --log cycle.csv
```

Trước khi chạy `--run`, `quit` công cụ đang mở (một cổng COM chỉ một chương trình dùng). Dừng giữa bài `--run` bằng `!` thì công cụ thoát, không về dấu nhắc.

Công cụ tự gửi `PING` mỗi 100 ms. Bài thử: `cycle <n> <pct>`, `hold <pct> <giây>`, `armtest <n>`; thoát: `quit`.

## Board giả lập (không cần phần cứng)
Cần `gcc` của MSYS2 trong PATH.

```
python sim/build.py
.\sim\build\uav4_sim.exe --rpm
python tools/uav4_host.py socket://127.0.0.1:5555
```

Lệnh thứ hai chạy trong một cửa sổ riêng. Giả lập không chứng minh được xung thật và độ trễ.

## Test
```
python tests/chay_test.py
```
Cần `gcc` và `arm-none-eabi-gcc` (đi kèm CubeIDE).

## Giấy phép
Mã do nhóm tự viết. Thư mục Drivers và các file startup/system/syscalls thuộc STMicroelectronics (giữ nguyên giấy phép gốc).
