# UAV-4: Điều khiển 4 ESC/BLDC bằng STM32F405RGT6

Firmware C/HAL cho board WeAct STM32F405RGT6, build bằng STM32CubeIDE.
Đồ án vi xử lý, nhận lệnh từ máy tính qua UART (không dùng iBUS/receiver).

## Tính năng
- 4 kênh PWM 50 Hz (xung 1000-2000 us) trên TIM3: PC6, PC7, PC8, PC9
- UART1 115200 8N1 (PA9 TX, PA10 RX) nhận lệnh văn bản từ PC
- Ramp ga, giới hạn ga 30% (đổi trong config.h)
- State machine: DISARMED, ARMING_CHECK, ARMED, CALIBRATING, FAILSAFE, EMERGENCY_STOP
- Failsafe khi mất lệnh quá 300 ms, không tự arm lại
- Watchdog IWDG khoảng 100 ms
- Đo RPM bằng input capture TIM5 CH1 (PA0) nếu có tachometer

## Lệnh UART
ARM, DISARM, STOP, RESET, PING, STATUS, HELP
SET M1..M4 <pct>, THROTTLE <pct>, UP <pct>, DOWN <pct>
CAL HIGH CONFIRM, CAL LOW
Ký tự `!` gửi riêng lẻ = dừng khẩn cấp ngay lập tức.

## Chạy thử
Cài Python và pyserial (`pip install pyserial`), rồi: `python tools/uav4_host.py COM5`
Script tự gửi PING mỗi 100 ms để giữ liên kết. Lệnh `cycle 100 20` chạy 100 lượt tăng/giảm ga ở 20%.

Xem hướng dẫn đầy đủ: docs/HUONG_DAN.md

## An toàn
Luôn THÁO CÁNH QUẠT khi thử. Cố định động cơ. Không thử bay.

## Giấy phép
Mã do nhóm tự viết. Thư mục Drivers và các file startup/system/syscalls thuộc STMicroelectronics (giữ nguyên giấy phép gốc).
