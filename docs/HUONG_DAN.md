# Hướng dẫn UAV-4 từ đầu

## 1. Cần chuẩn bị
Phần mềm trên Windows:
1. STM32CubeIDE (st.com, miễn phí, cần tài khoản ST)
2. Driver ST-Link (cài kèm CubeIDE; nếu máy không nhận thì cài STSW-LINK009)
3. Python 3 và lệnh `pip install pyserial`
4. Git for Windows (git-scm.com)

Phần cứng: board WeAct STM32F405RGT6, ST-Link V2, cáp USB-UART 3.3 V (CP2102/CH340/FT232), 4 ESC, 4 động cơ BLDC, nguồn pin phù hợp ESC.

## 2. Nối dây
| Từ | Đến |
|---|---|
| ST-Link SWDIO / SWCLK / GND / 3V3 | cổng SWD của board (đọc nhãn in trên board) |
| USB-UART RX | PA9 (STM32 TX) |
| USB-UART TX | PA10 (STM32 RX) |
| USB-UART GND | GND board |
| ESC1..ESC4 dây tín hiệu | PC6, PC7, PC8, PC9 |
| ESC1..ESC4 dây GND | GND chung với board |
| Tachometer (nếu có) | PA0 (3.3 V), GND |

Không nối dây 5V/VCC của USB-UART. Không nối dây đỏ (5V) của ESC vào board nếu board đã được cấp nguồn khác.

## 3. Mở project và build
1. Mở STM32CubeIDE, chọn thư mục workspace bất kỳ.
2. File > Import > General > Existing Projects into Workspace > Next.
3. Browse tới thư mục UAV4_FIRMWARE > Finish.
4. Bấm chuột phải project > Build Project (hoặc Ctrl+B).
5. Tab Console phải kết thúc bằng "Build Finished. 0 errors".

## 4. Nạp firmware
1. Tháo hết cánh quạt, chưa cấp nguồn ESC.
2. Cắm ST-Link vào board và vào máy tính.
3. Menu Run > Run As > STM32 C/C++ Application (lần đầu bấm OK ở các hộp thoại).
4. Console báo "Download verified successfully" là nạp xong.
Dùng Debug As nếu muốn đặt breakpoint, nhưng khi dừng breakpoint watchdog sẽ reset board (cố ý).

## 5. Kiểm tra giao tiếp (chưa cắm động cơ)
1. Cắm USB-UART, mở Device Manager > Ports xem số COM (ví dụ COM5).
2. Mở CMD tại thư mục UAV4_FIRMWARE: `python tools/uav4_host.py COM5`
3. Gõ `HELP` rồi Enter. Board trả về danh sách lệnh là thành công.
4. Gõ `STATUS`, kết quả mẫu: `STATE=DISARMED LINK=OK ... RPM=NA`.

## 6. Kiểm tra PWM bằng oscilloscope
Đo PC6..PC9: tần số 50 Hz, độ rộng xung 1000 us khi DISARMED. Sau khi ARM và `THROTTLE 20` xung tăng dần lên khoảng 1200 us.

## 7. Thử với ESC và động cơ (đã tháo cánh quạt)
1. Cố định động cơ chắc chắn.
2. Hiệu chuẩn ESC chỉ khi tài liệu ESC yêu cầu. Quy trình: ESC chưa cấp nguồn, gõ `CAL HIGH CONFIRM` (đầu ra 2000 us, tối đa 10 s), cấp nguồn ESC, chờ tiếng bíp theo hướng dẫn của hãng, gõ `CAL LOW`.
3. Gõ `ARM`, chờ 2 giây, trạng thái thành ARMED.
4. `SET M1 10` để thử từng motor, `THROTTLE 15` để thử cả bốn, `STOP` để dừng khẩn.
5. Sau STOP hoặc failsafe phải gõ `RESET` rồi `ARM` lại.

## 8. Bài thử 100 lượt
Khi đã ARMED, trong cửa sổ script gõ: `cycle 100 20`. Cuối cùng hiện `RESULT 100/100` là đạt.

## 9. Lỗi thường gặp
- Gõ ARM báo `ERR NO_LINK`: dùng script (có heartbeat), không dùng terminal gõ tay.
- Không thấy phản hồi: kiểm tra đảo dây TX/RX, baud 115200, chung GND.
- Board khởi động lại liên tục: vòng lặp bị kẹt hoặc đang dừng breakpoint, watchdog reset.
- Motor không quay: ESC chưa hiệu chuẩn hoặc xung 1000 us chưa phải mức dừng của ESC đó.
- PWM sai tần số: kiểm tra thạch anh board (code giả định 8 MHz).

## 10. Đưa lên GitHub
Dùng Git, không dùng nút Upload của web vì trang web giới hạn 100 file mỗi lần.
```
cd Desktop
git clone https://github.com/thanhhuyn3906/BTL-vi-xu-ly-UAV
```
Chép toàn bộ nội dung thư mục UAV4_FIRMWARE vào thư mục BTL-vi-xu-ly-UAV vừa tải (giữ nguyên .gitignore). Sau đó:
```
cd BTL-vi-xu-ly-UAV
git config user.name "Tên của bạn"
git config user.email "email-github-của-bạn"
git add .
git commit -m "Add UAV-4 firmware"
git push origin main
```
Lần đầu push, cửa sổ đăng nhập GitHub sẽ hiện ra; đăng nhập trên trình duyệt là xong.
Các lần sau: sửa code rồi `git add .`, `git commit -m "mô tả"`, `git push`.

## 11. Giải thích code theo module
| File | Nhiệm vụ |
|---|---|
| config.h | Mọi thông số: giới hạn ga, thời gian ramp, timeout 300 ms, baud |
| main.c | Cấu hình clock 168 MHz, khởi tạo, vòng lặp chính không chặn |
| pwm.c | TIM3 prescaler 84-1, ARR 20000-1: 1 MHz, 50 Hz, CCR = số us |
| ramp.c | Hàm tăng/giảm dần giá trị ga, mỗi 10 ms tăng tối đa 4 us, giảm 8 us |
| motor_control.c | Lưu ga mục tiêu và ga đang xuất của 4 motor, đổi % sang us |
| safety.c | State machine, kiểm tra liên kết 300 ms, ARM hai bước, STOP, RESET |
| uart_link.c | UART1 ngắt, bộ đệm vòng nhận 256 byte, gửi 1024 byte không chặn |
| command.c | Ghép dòng lệnh, kiểm tra độ dài và giá trị, trả ACK/ERR |
| rpm.c | TIM5 input capture đo chu kỳ xung, đổi ra vòng/phút |
| watchdog.c | IWDG khoảng 100 ms, đọc cờ reset do watchdog |
| stm32f4xx_it.c | Hàm ngắt SysTick, USART1, TIM5 |
