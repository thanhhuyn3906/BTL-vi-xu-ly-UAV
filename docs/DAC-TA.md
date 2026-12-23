# Đặc tả UAV-4 (nguồn chung cho code, test, công cụ, hướng dẫn)

Đề: điều khiển 4 ESC/BLDC bằng PWM, bàn thử cố định, THÁO CÁNH QUẠT. Board WeAct STM32F405RGT6, thạch anh 8 MHz. Bản gốc: tag `ban-goc` (63d7d86). Chỗ nào không nêu dưới đây → giữ hành vi của `ban-goc`.

## 1. Chân
PWM TIM3: M1 PC6, M2 PC7, M3 PC8, M4 PC9 · UART1 115200 8N1: PA9 TX, PA10 RX · đo tốc độ TIM5_CH1: PA0 (kéo lên 3,3 V, sườn lên, 1 xung/vòng).

## 2. Xung và ga
- 50 Hz, 1000 µs = dừng, 2000 µs = tối đa. Ga 0–100 % ↔ 1000–2000 µs. Giới hạn ga 30 % (`THROTTLE_LIMIT_PCT`); lớn hơn → `ERR BAD_VALUE`, ga cũ giữ nguyên.
- Vòng điều khiển 5 ms (`CONTROL_PERIOD_MS 5U`), ramp +2 µs / −4 µs mỗi vòng (tốc độ ramp như bản gốc: +400/−800 µs/s). Nhịp không trôi: `last_tick += CONTROL_PERIOD_MS`; trễ quá 1 chu kỳ thì bỏ các nhịp đã lỡ, không chạy bù dồn.
- "Cập nhật ga ≤ 20 ms" (đề) = mỗi khung PWM 20 ms nhận một giá trị mới. Độ trễ từ cuối lệnh tới cạnh xuống của xung đầu tiên mang giá trị mới (dự kiến tối đa ≈ 5 + 20 + 1,3 ms) là số đo riêng, đo bằng logic analyzer; giả lập KHÔNG chứng minh được số này.
- TIM3 bật preload: "ngay" trong tài liệu này = ghi thanh ghi ngay; chân đổi ở khung PWM kế tiếp (≤ 20 ms). `OUT` trong STATUS là giá trị đã ghi, không phải xung đo được.

## 3. Trạng thái
`DISARMED, ARMING_CHECK, ARMED, CALIBRATING, FAILSAFE, EMERGENCY_STOP, CAL_WAIT` (CAL_WAIT mới, thêm cuối enum: `STATE_CAL_WAIT`).
- Xung khác 1000 µs chỉ được xuất ở `ARMED` (≤ 1300 µs) và `CALIBRATING` (đúng 1 motor, 2000 µs). Mọi trạng thái khác: cả 4 kênh 1000 µs.
- `ARM`: chỉ từ DISARMED và còn liên kết → ARMING_CHECK 2000 ms → ARMED, ga bắt đầu từ 0.
- Mất lệnh hợp lệ > 300 ms khi ở ARMING_CHECK/ARMED/CALIBRATING/CAL_WAIT → FAILSAFE, ga về 1000 µs ngay (không ramp). Tuổi liên kết 300 ms còn hạn, 301 ms là mất. Mỗi vòng lặp lấy `now` một lần, **kiểm liên kết và chốt FAILSAFE (hạ ga) trước**, rồi mới xử lý lệnh nhận được: lệnh đến muộn không cứu được liên kết đã quá hạn. Mỗi vòng lặp xử lý **tối đa một dòng lệnh** (hoặc một `!`), để mọi lệnh đều được kiểm hạn ngay trước đó bằng `now` mới. Mất liên kết xét trước hạn 10 s của hiệu chuẩn. Lệnh trả `ERR` không tính là giữ liên kết. Không bao giờ tự ARM lại.
- `STOP` hoặc ký tự `!` (kể cả giữa dòng) → EMERGENCY_STOP ngay ở mọi trạng thái, kể cả khi dòng đang bị đánh dấu hỏng. Sau `!` bỏ hết ký tự tới CR/LF kế tiếp (`!` khác vẫn có hiệu lực): `x!RESET\n` không được mở khóa. Nếu phần bị bỏ sau `!` có chữ thì khi hết dòng trả `ERR LINE_DISCARDED`. Công cụ máy tính luôn gửi `!\n`.
- Hàng đợi UART đầy mà byte đến là `!` → chốt cờ dừng riêng. Lần `uart_link_read` kế tiếp **xả sạch toàn bộ dữ liệu tồn trong hàng đợi** rồi trả `!` (không để `RESET`/`ARM` cũ chạy sau khi dừng); sau đó bỏ tới CR/LF đến sau `!` như thường.
- Từ FAILSAFE/EMERGENCY_STOP phải `RESET` → DISARMED rồi mới `ARM`.
- Reset do watchdog → khởi động vào FAILSAFE.

## 4. Lệnh (ASCII, không phân biệt hoa thường, kết thúc `\n` hoặc `\r`, tối đa 31 ký tự)
| Lệnh | Trả lời |
|---|---|
| `PING` | không trả lời; giữ liên kết |
| `STATUS` | 1 dòng trạng thái (mục 5); giữ liên kết |
| `HELP` | danh sách lệnh + `ACK HELP` |
| `ARM` | `ACK ARM` · `ERR NO_LINK` · `ERR NOT_DISARMED` |
| `DISARM` | `ACK DISARM`; **đang FAILSAFE/EMERGENCY_STOP → `ERR NEED_RESET`**, trạng thái giữ nguyên |
| `STOP` / `!` | `ACK STOP` |
| `RESET` | `ACK RESET` · `ERR NOTHING_TO_RESET` |
| `SET M1..M4 <pct>`, `THROTTLE <pct>`, `UP <pct>`, `DOWN <pct>` | `ACK <lệnh>` · `ERR NOT_ARMED` · `ERR BAD_VALUE` · `ERR BAD_MOTOR` |
| `CAL ...` | mục 6 |
| khác | `ERR UNKNOWN_COMMAND` · `ERR TOO_MANY_ARGUMENTS` · `ERR LINE_DISCARDED` (dòng quá dài hoặc có byte lỗi) |
`SET/THROTTLE/UP/DOWN`: đối số là số nguyên 0–30, ngoài khoảng → `ERR BAD_VALUE`. Kết quả của `UP`/`DOWN` được kẹp từng kênh trong 0–30 và trả `ACK` (UP 5 từ 29 → 30).
Mỗi dòng trả lời kết thúc `\r\n`. Khởi động gửi `BOOT UAV4` hoặc `BOOT UAV4 WATCHDOG_RESET`.

## 5. Dòng STATUS
`STATE=<tên> LINK=<OK|LOST> SET=<4 pct> OUT=<4 µs> RPM=<số|NA> FS=<n> RXERR=<n> T=<ms từ lúc khởi động>`; 4 giá trị cách nhau dấu phẩy. `T` là trường mới, đứng cuối. `RPM=NA` khi chưa từng có xung.

## 6. Hiệu chuẩn ESC
Firmware **không biết** ESC đã có điện hay chưa → quy trình bắt buộc rút pin ESC trước; phần mềm chỉ giảm rủi ro.
- Mặc định tắt: `#ifndef CAL_ENABLED` / `#define CAL_ENABLED 0U`. Khi tắt, mọi lệnh `CAL ...` → `ERR CAL_DISABLED`.
- Khi bật (biên dịch với `CAL_ENABLED=1`):
  1. `CAL BEGIN M<n>`: chỉ từ DISARMED, còn liên kết (không thì `ERR NOT_READY`), và kể từ khi khởi động chưa từng vào ARMED **và chưa từng xuất mức cao hiệu chuẩn** (không thì `ERR REBOOT_FIRST`; `RESET` không xóa khóa này). Motor sai → `ERR BAD_MOTOR`. Đạt → CAL_WAIT, cả 4 kênh 1000 µs, trả `WARN ESC_POWER_MUST_BE_OFF` rồi `ACK CAL`.
  2. `CAL HIGH M<n>` trong 10 s, đúng motor đó → CALIBRATING, **chỉ** kênh n lên 2000 µs, trả `ACK CAL`. Sai motor → `ERR CAL_NOT_BEGUN` và về DISARMED. Không ở CAL_WAIT → `ERR CAL_NOT_BEGUN`. Quá 10 s ở CAL_WAIT → tự về DISARMED.
  3. `CAL LOW` → 1000 µs, DISARMED, `ACK CAL`; không ở CALIBRATING → `ERR NOT_CALIBRATING`. Quá 10 s ở mức cao → tự về DISARMED, 1000 µs.
- Mỗi lần khởi động board chỉ hiệu chuẩn được 1 motor. Lý do: sau mức thấp hoặc hết hạn, ESC đã có điện và sẵn sàng quay, mức cao lần hai sẽ làm motor chạy hết ga. Motor kế tiếp: rút pin ESC → bấm reset board → làm lại từ bước 1.
- Thứ tự với phần cứng: tháo cánh, rút pin ESC → `CAL BEGIN` → `CAL HIGH` → STATUS báo OUT 2000, **chờ thêm ít nhất 1 s** (OUT chỉ là giá trị đã ghi; chân đổi ở khung sau) → cấp pin ESC, tổng cộng trong 10 s. Lần đầu dùng bản CAL_ENABLED=1 phải làm thử toàn bộ khi KHÔNG nối ESC và đo chân bằng logic analyzer thấy đúng 2000 µs; chưa đo thì không được hiệu chuẩn → nghe bíp theo tài liệu ESC → `CAL LOW`.
- Lệnh cũ `CAL HIGH CONFIRM` bị bỏ: khi bật → `ERR BAD_MOTOR` hoặc `ERR CAL_NOT_BEGUN`, không bao giờ xuất xung. STOP/`!`/mất liên kết cắt ngay ở mọi bước.

## 7. Sửa lỗi khác
- `rpm_read()`: ngắt đến sau khi vòng lặp lấy `now` không được làm RPM về 0. Đọc nhất quán các biến dùng chung với ngắt; lần xung đầu tiên sau khi dừng > 500 ms không tính ra tốc độ sai.
- UART: byte bị lỗi khung/nhiễu/tràn phải gắn cờ lỗi đúng byte đó (hoặc byte kế được lưu, nếu byte lỗi bị mất), để hỏng đúng dòng chứa nó.
- `.cproject`: bỏ các đường dẫn include trỏ tới thư mục không tồn tại.

## 8. Ranh giới để test (KHÔNG đổi)
Chữ ký trong `pwm.h, uart_link.h, rpm.h, watchdog.h` giữ nguyên; test thay các file `.c` tương ứng bằng bản giả, biên dịch thật `main.c command.c safety.c motor_control.c ramp.c` trên máy tính với `-Dmain=fw_main`. Vòng lặp `main` gọi `HAL_GetTick()` mỗi vòng. `rpm.c`, `uart_link.c` được test với thanh ghi giả; ngoài HAL đang dùng chỉ được thêm `__get_PRIMASK/__disable_irq/__set_PRIMASK`.

## 9. Board giả lập
`sim/` build ra `sim/build/uav4_sim.exe [--port 5555] [--rpm]`: chạy firmware thật theo thời gian thực, UART qua TCP `127.0.0.1:<port>`, một kết nối mỗi lúc; in `SIM READY <port>` khi sẵn sàng. Ngắt kết nối = mất lệnh: giả lập **vứt mọi byte còn tồn trong socket và hàng đợi của phần giả lập UART**, đưa 1 byte lỗi + LF vào RX (hủy dòng dở), chờ ≥ 400 ms và chỉ nhận khách mới khi 4 kênh đã 1000 µs và không còn ARMED/CALIBRATING/CAL_WAIT/ARMING_CHECK, ga phải về 1000 µs trong ≤ 400 ms kể từ lúc mất kết nối dù trước đó còn dữ liệu tồn; nên khi khách mới vào cả 4 kênh đã 1000 µs và trạng thái không còn ARMED (thường là FAILSAFE; có thể là DISARMED nếu trước đó đã DISARMED hoặc hiệu chuẩn vừa hết hạn); firmware vẫn chạy, nối lại được. `--rpm`: RPM giả tỉ lệ với xung M1; không có thì `NA`. Build bằng `python sim/build.py`.

## 10. Công cụ máy tính `tools/uav4_host.py`
Python 3 + pyserial. `python tools/uav4_host.py <cổng> [--run "<lệnh>"] [--log f.csv] [--da-thao-canh]`; `<cổng>` là `COM5` hoặc `socket://127.0.0.1:5555` (dùng `serial.serial_for_url`).
- Luồng riêng gửi `PING` mỗi 100 ms, mọi lần ghi cổng có khóa. Không có `--run` → gõ lệnh; dòng không phải lệnh riêng thì chuyển thẳng cho board và in trả lời.
- Trước lần `ARM` đầu tiên (kể cả gõ tay hay trong bài thử) hỏi đã tháo cánh quạt chưa, phải gõ `DA THAO`; `--da-thao-canh` bỏ qua câu hỏi. Trước **mỗi** `CAL BEGIN` luôn hỏi thêm, không cờ nào bỏ qua được: đã tháo cánh và đã rút pin ESC chưa, phải gõ `DA RUT PIN`; trả lời khác → không gửi lệnh (trả lời có `!` hoặc là `STOP` → dừng khẩn). Trước khi hỏi, công cụ kiểm STATUS: board không ở DISARMED → từ chối ngay, không hỏi. `CAL` chỉ dùng ở chế độ gõ tay; `--run "CAL ..."` → báo lỗi, không gửi gì cho board.
- Khi board đang FAILSAFE/EMERGENCY_STOP mà gọi bài thử, thông báo phải chỉ cách làm tiếp: kiểm tra nguyên nhân rồi gửi `RESET`.
- Lệnh riêng: `cycle <n> <pct>` · `hold <pct> <giây>` · `armtest <n>` · `quit`.
  - `cycle`: tự ARM nếu đang DISARMED; mỗi lượt: lên `pct` tới khi cả 4 OUT = 1000+10·pct, xuống 0 tới khi cả 4 OUT = 1000, mỗi chặng tối đa 5 s. Lượt hỏng nếu quá giờ, có `ERR`, FS tăng, hoặc board khởi động lại; rời ARMED → dừng bài. Cuối cùng in `RESULT <đạt>/<n>`, ga 0, DISARM.
  - `hold`: giữ ga, bỏ phần ramp, in RPM trung bình, độ lệch chuẩn và độ ổn định % (= độ lệch chuẩn / trung bình × 100); `NA` thì báo không có cảm biến.
  - `armtest`: ARM → chờ ARMED → DISARM, n lần; in số lỗi và tỷ lệ lỗi arming %.
- Mã thoát với `--run`: 0 = đạt hết, 1 = có lỗi, 2 = không mở được cổng/mất cổng.
- Áp dụng cho **mọi chế độ, kể cả gõ tay**: không nhận STATUS mới trong 1 s → mất xác nhận: ngừng PING và STATUS ngay, gửi `!\n`, thoát với mã lỗi (không chỉ hạ ga, vì lệnh hạ ga có thể cũng bị mất). Bài kết thúc khi vẫn có xác nhận → ga 0 rồi DISARM; không thấy STATUS báo DISARMED trong 1 s → xử lý như mất xác nhận; không được để PING giữ ga khi không còn ai điều khiển.
- **Dừng khẩn bằng bàn phím phải có tác dụng ở mọi lúc**, kể cả khi `cycle`/`hold`/`armtest` đang chạy, đang chờ trả lời hay đang ở câu hỏi xác nhận: dòng có `!` hoặc dòng `STOP` → gửi `!\n` trong ≤ 200 ms từ lúc nhấn Enter, hủy bài đang chạy (in RESULT, tính là hỏng), không gửi thêm lệnh nào của bài. Ở chế độ gõ tay, sau đó quay về dấu nhắc. Người dùng gõ `DISARM` mà board trả `ERR` bất kỳ, trừ `ERR NEED_RESET` (board đã dừng và khóa sẵn) → coi như mất xác nhận: ngừng PING/STATUS, gửi `!\n`, thoát mã 1. Với `--run`: vẫn nghe `!`/`STOP` từ stdin, dù là bàn phím hay pipe; lỗi khi đọc stdin (vd ký tự hỏng) → dừng khẩn ngay, mã 1, vì từ đó không còn nghe được lệnh dừng; hết stdin bình thường thì bỏ qua (chạy tự động thường không có stdin), vì `--run` luôn có điểm kết thúc và tự DISARM. Dòng khác gõ trong lúc bài đang chạy: bỏ và báo, không xếp hàng để chạy sau bài.
- Ctrl+C, lỗi bất ngờ, mất cổng, hết stdin ở chế độ gõ tay hoặc khi đang chờ trả lời câu hỏi xác nhận: ngừng PING và STATUS, gửi `!\n` (lặp tối đa 3 lần tới khi STATUS/ACK xác nhận), rồi đóng.
- CSV: `pc_time_s,board_ms,state,link,set1..4,out1..4,rpm,fs,rxerr`, mỗi dòng 1 STATUS, hỏi 10 lần/giây (bài thử có thể nhanh hơn).

## 11. Bảng nối dây
Nguồn duy nhất: `../hardware/noi-day.csv` (ngoài repo firmware, thư mục project). Dây 5 V của ESC **để hở**. Board lấy điện từ USB. FT232 để mức 3,3 V: RXD→PA9, TXD→PA10.

## 12. Nghiệm thu theo đề
| Mục | Cách đo | Đạt khi |
|---|---|---|
| ≥ 100 lượt tăng/giảm | `cycle 100 20` trên ESC thật | 100 lượt liên tiếp, 0 lỗi |
| Mất lệnh > 300 ms | rút dây TXD khi đang có ga | về 1000 µs, FAILSAFE, không tự chạy lại |
| Khung PWM | logic analyzer | 50 Hz, 1000–1300 µs khi chạy |
| Thời gian đáp ứng (ms) | logic analyzer: cuối lệnh → xung mới | ghi số đo |
| Ổn định RPM (%) | `hold` | ghi số đo |
| Dòng (A), nhiệt ESC (°C) | wattmeter, đầu dò K | ghi số đo, không vượt nhãn ESC |
| Tỷ lệ lỗi arming (%) | `armtest` | ghi số đo |
Trước khi đấu nối: `hardware/noi-day.csv` đã có và đã kiểm; công suất nguồn và số cell khớp nhãn ESC.
