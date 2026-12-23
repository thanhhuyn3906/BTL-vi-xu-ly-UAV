# Hướng dẫn UAV-4: điều khiển 4 ESC/BLDC

Làm **đúng thứ tự**. Bước trước chưa "Đúng khi" thì không làm bước sau.

Nhãn ở mỗi mục:
- **[ĐÃ THỬ GIẢ LẬP]**: lệnh đã chạy thật trên board giả lập (phần mềm đóng vai board).
- **[CHỜ THỬ TRÊN BOARD]**: chưa ai thử trên phần cứng thật. Thấy khác tài liệu thì dừng lại, hỏi người hướng dẫn.

Từ hay gặp:

| Từ | Nghĩa |
|---|---|
| BLDC | động cơ không chổi than |
| ESC | mạch công suất lái động cơ BLDC |
| PWM, xung | tín hiệu bật/tắt lặp lại; ở đây mỗi 20 ms một xung (50 Hz). Xung rộng 1000 µs = dừng, 2000 µs = tối đa |
| ga (throttle) | mức tốc độ, tính bằng %. Phần mềm giới hạn **0–30 %** (xung tối đa 1300 µs) |
| ARM / DISARM | cho phép / khóa động cơ |
| FAILSAFE | tự dừng vì mất lệnh quá 300 ms |
| UART, FT232 | đường truyền chữ giữa máy tính và board; FT232 là mạch chuyển USB sang UART |
| ST-Link, SWD | mạch nạp chương trình và cổng nạp trên board |

## Luật an toàn (đọc trước, thuộc lòng)

1. **Tháo cả 4 cánh quạt.** Kẹp chặt động cơ xuống bàn. Không thử bay.
2. Khi có pin ESC: **một người luôn cầm chỗ ngắt pin**. Có cầu chì ở dây dương của pin.
3. Cách dừng, chắc nhất xếp trước:
   - **Rút pin ESC.**
   - Gõ `!` (hoặc `STOP`) rồi Enter. Công cụ vẫn mở, quay về dấu nhắc (chạy kiểu `--run` thì dừng rồi thoát).
   - Bấm **Ctrl+C**: dừng và thoát công cụ.
4. `!`/`STOP` + Enter có tác dụng **mọi lúc**: cả khi `cycle`, `hold`, `armtest` đang chạy và ở câu hỏi `DA THAO` / `DA RUT PIN`. Chữ đang in chạy trên màn hình thì cứ gõ rồi Enter. Lệnh cần có đường truyền; thấy `Chưa nhận được xác nhận dừng khẩn` hoặc động cơ vẫn quay thì **rút pin ngay**.
5. Cấp điện: cắm USB cho board trước, kiểm `STATUS`, rồi mới cắm pin ESC. Tắt: rút pin ESC trước, USB sau. (Hiệu chuẩn ở bước 10.3 có thứ tự riêng.)
6. Đang cắm pin ESC thì **không** nạp code, không bấm nút trên board, không cắm/rút dây.

---

## 1. Đồ cần

**Phần cứng**
- Board WeAct STM32F405RGT6, cáp USB-C có truyền dữ liệu.
- ST-Link V2 (hoặc nạp qua USB-C, xem bước 4).
- Mạch FT232 có jumper chọn 3,3 V / 5 V, cáp USB của nó.
- 4 ESC (bảng nối dây ghi loại 30A, đối chiếu nhãn thật), 4 động cơ BLDC.
- Pin cho ESC: **điện áp chưa xác định**. Xem nhãn ESC hoặc trang bán để biết pin mấy cell. Không đoán.
- Cầu chì và đế (trị số chọn theo nhãn ESC/động cơ; không chắc thì hỏi người hướng dẫn), giắc hoặc công tắc ngắt pin.
- Tụ 100 µF / 16 V, hàng chân (header), dây nối, mỏ hàn.
- Đồng hồ vạn năng, logic analyzer (dụng cụ ghi xung số).
- Để đo số liệu: cảm biến tốc độ (ra 3,3 V, 1 xung mỗi vòng), wattmeter DC, đầu dò nhiệt loại K.

**Phần mềm (Windows)**
- STM32CubeIDE (tải ở st.com).
- Python **3.10 trở lên** (công cụ không chạy trên bản cũ hơn), rồi chạy: `python -m pip install pyserial`
- PulseView hoặc phần mềm đi kèm logic analyzer.
- Chỉ khi chạy giả lập: trình biên dịch `gcc` của MSYS2 (msys2.org), có trong PATH.

**Đúng khi:** `python --version` in ra `3.10` hoặc cao hơn; `python -c "import serial"` không báo lỗi.

## 1b. Tập trước trên board giả lập (chưa cần phần cứng) [ĐÃ THỬ GIẢ LẬP]

Giả lập chạy đúng code firmware trên máy tính. Nó **không** chứng minh được dây, xung thật hay độ trễ.

**Làm**
1. Mở cửa sổ lệnh thứ nhất tại thư mục `firmware`:
   ```
   python sim/build.py
   .\sim\build\uav4_sim.exe --rpm
   ```
   `--rpm` tạo số vòng/phút giả theo M1. Để cửa sổ này mở.
2. Cửa sổ thứ hai, cũng tại `firmware`:
   ```
   python tools/uav4_host.py socket://127.0.0.1:5555
   ```
3. Làm thử toàn bộ bảng lệnh ở bước 6.

**Đúng khi:** cửa sổ 1 in `SIM READY 5555`; `STATUS` trả về dòng bắt đầu bằng `STATE=DISARMED`.

`Permission denied` khi build = giả lập cũ còn đang chạy; đóng nó rồi build lại.

**Tập hiệu chuẩn (nên làm trước bước 10):**
```
python sim/build.py --cal --out sim/build/uav4_sim_cal.exe
.\sim\build\uav4_sim_cal.exe --port 5556
```
Rồi `python tools/uav4_host.py socket://127.0.0.1:5556` và gõ các lệnh ở bước 10.

## 2. Kiểm mối hàn khi CHƯA có điện [CHỜ THỬ TRÊN BOARD]

**Làm**
1. Rút hết: USB board, ST-Link, FT232, pin.
2. Đồng hồ ở thang đo thông mạch (kêu bíp).
3. Đo **5V với GND**, rồi **3V3 với GND**.
4. Đo từng chân **C6, C7, C8, C9, A8, A9, A10** với GND, với 3V3, với 5V.
5. Đo các cặp chân nằm sát nhau. Theo footprint trong thư viện của project, 7 chân này nằm thành 2 hàng (đối chiếu chữ in trên board, khác thì theo board):

   ```
   A10   A11
   A8    A9
   C8    C9
   C6    C7
   ```
   Đo ngang và dọc: A10–A11, A10–A8, A11–A9, A8–A9, A8–C8, A9–C9, C8–C9, C8–C6, C9–C7, C6–C7. Đo thêm với chân sát ngoài khối: A10–A12, C6–B14, C7–B15.

**Đúng khi:** không cặp nào **kêu liên tục**. Nếu đã gắn tụ, 5V–GND có thể bíp rất ngắn rồi im (tụ đang nạp).

> Kêu liên tục = chập. Hút thiếc, hàn lại, đo lại. **Không cấp điện.**

## 3. Chuyển jumper FT232 từ 5 V sang 3,3 V [CHỜ THỬ TRÊN BOARD]

Jumper của mạch hiện đang ở **5V**. Board dùng tín hiệu **3,3 V**.

> ⚠️ Làm khi FT232 **đã rút USB** và chưa nối vào board.

**Làm**
1. Chuyển jumper sang vị trí ghi `3V3` (hoặc `3.3V`).
2. Cắm **riêng** FT232 vào máy tính (chưa nối dây nào).
3. Đo điện áp chân `VCC` với `GND`, rồi `TXD` với `GND`.
4. Rút FT232.

**Đúng khi:** cả hai khoảng 3,3 V. Còn khoảng 5 V thì không được nối vào board.

## 4. Chuẩn bị mạch nạp [CHỜ THỬ TRÊN BOARD]

Chọn **một** trong hai cách. Cách nạp nằm ở **Khối NẠP** (bước 5).

### Cách A: ST-Link (khuyến nghị)

**Làm**
1. Trước lần dùng đầu: cắm **riêng** ST-Link vào máy (chưa nối dây nào), đo chân `3V3` với `GND`, rồi rút. Phải thấy khoảng 3,3 V. Không thấy thì ST-Link đó chỉ dùng chân này để **đo** điện áp, không cấp nguồn: dùng Cách B.
2. Hàn hàng chân vào 4 lỗ `3V3`, `DIO`, `CLK`, `GND` của board.
3. Đo lại khi không điện: không cặp nào trong 4 chân này kêu liên tục.
4. Nhớ cách nối, theo **tên in trên ST-Link và board**:

   | ST-Link | Board |
   |---|---|
   | SWDIO | DIO |
   | SWCLK | CLK |
   | GND | GND |
   | 3V3 (3.3V) | 3V3 |

> ⚠️ **Không bao giờ để hai nguồn cùng lúc:** dây `3V3` của ST-Link đang nối thì board **không** được cắm USB-C. Không nối chân 5V của ST-Link.

**Đúng khi:** đo ở việc 1 được khoảng 3,3 V, 4 chân không chập.

### Cách B: qua cáp USB-C (chưa thử trên board này)

Cài thêm phần mềm STM32CubeProgrammer (st.com). Không cần hàn hay nối ST-Link.

## 5. Import, build, nạp [CHỜ THỬ TRÊN BOARD]

Đã thử: CubeIDE 2.3.0 import và build project ở chế độ dòng lệnh trên bản sao, 0 lỗi 0 cảnh báo. Thao tác bấm trên giao diện và nạp board: chưa thử.

**Làm**
1. Mở CubeIDE, chọn một thư mục workspace (nơi CubeIDE lưu cài đặt), **không** chọn chính thư mục `firmware`.
2. `File > Import > General > Existing Projects into Workspace > Next`.
3. `Browse` tới thư mục `firmware`, chọn project `UAV4_FIRMWARE`, **bỏ trống** ô "Copy projects into workspace" → `Finish`.
4. `Project > Build Project` (Ctrl+B). Console ghi `Build Finished. 0 errors`.
5. Nạp theo Khối NẠP dưới đây.

### Khối NẠP (dùng cho MỌI lần nạp, kể cả nạp lại)

Luôn làm đủ, đúng thứ tự:

1. **Rút pin ESC.**
2. Gõ `quit` để đóng công cụ (nếu đang mở).
3. Rút USB-C của board **và** USB của FT232.

**Cách A (ST-Link):**

4. Tháo dây tín hiệu ESC, FT232 và cảm biến khỏi board (để ST-Link chỉ nuôi mình board). Nối ST-Link, **đủ 4 dây** theo bảng ở bước 4.
5. Cắm USB của ST-Link vào máy. **Đo `3V3` với `GND` ngay trên board** (lúc này ST-Link đang phải nuôi cả board): phải còn khoảng 3,3 V. Dưới 3,0 V (ngưỡng nhóm tự đặt) là ST-Link không đủ dòng: rút USB ST-Link, tháo cả 4 dây, dùng Cách B.
6. CubeIDE: `Run > Run As > STM32 C/C++ Application` → `OK` ở hộp thoại. Console ghi `Download verified successfully`.
7. Rút USB của ST-Link.
8. Tháo dây `3V3` của ST-Link (tháo cả 4 dây càng tốt).
9. Nối lại các dây ESC, FT232, cảm biến đã tháo ở việc 4, rồi cắm lại USB-C của board (và USB của FT232).

**Cách B (USB-C), làm thay việc 4–9:**

4. Tháo dây tín hiệu ESC, dây FT232 và ST-Link (nếu có) khỏi board.
5. Cắm USB-C. **Giữ nút `B0`, bấm rồi nhả `NR`**, sau đó nhả `B0`.
6. CubeProgrammer: chọn kết nối **USB** → `Connect` → mở file `firmware\Debug\UAV4_FIRMWARE.elf` → `Download`. Phải báo nạp thành công.
7. Bấm `NR` một lần, rút USB-C.
8. Nối lại dây ESC, FT232 và cảm biến (nếu có) đã tháo, rồi cắm lại USB-C (và USB của FT232). **Không nối lại ST-Link**: để nó tháo rời.

Nạp xong muốn gõ lệnh tiếp thì **mở lại công cụ** (bước 6, việc 4).

Nếu dùng `Debug As` và dừng ở breakpoint, watchdog (bộ canh treo máy) có thể reset board.

## 6. Thử lệnh khi CHƯA có ESC

Lệnh và câu trả lời: **[ĐÃ THỬ GIẢ LẬP]**. Nối dây và cổng COM: **[CHỜ THỬ TRÊN BOARD]**.

> ⚠️ Kiểm lại jumper FT232 đang ở **3,3 V** (bước 3).

**Làm**
1. Rút USB-C của board và mọi USB khác (bước 5 vừa cắm lại), rồi mới nối:

   | FT232 (tên in trên module, không đếm vị trí) | Board |
   |---|---|
   | RXD | A9 (PA9, board gửi) |
   | TXD | A10 (PA10, board nhận) |
   | GND | GND |

   **Không nối chân VCC của FT232.** Board lấy điện từ USB-C.
2. Cắm USB-C của board, cắm USB của FT232.
3. Mở `Device Manager > Ports (COM & LPT)`, xem số COM của FT232 (ví dụ `COM5`).
4. Tại thư mục `firmware`: `python tools/uav4_host.py COM5`
5. Gõ lần lượt từng lệnh, mỗi lệnh một Enter:

| Gõ | Đúng khi thấy |
|---|---|
| `HELP` | danh sách lệnh, `ACK HELP` |
| `STATUS` | `STATE=DISARMED LINK=OK SET=0,0,0,0 OUT=1000,1000,1000,1000 RPM=NA FS=0 ...` |
| `THROTTLE 20` | bị từ chối `ERR NOT_ARMED` |
| `ARM` | công cụ hỏi tháo cánh → gõ `DA THAO` → `ACK ARM` |
| `STATUS` (sau hơn 2 giây) | `STATE=ARMED` |
| `THROTTLE 20`, đợi 1 giây, `STATUS` | `OUT=1200,1200,1200,1200` |
| `SET M1 10`, `STATUS` | `OUT=1100,1200,1200,1200` |
| `UP 5`, `DOWN 5` | `ACK UP`, `ACK DOWN` (cả 4 kênh tăng/giảm 5 %) |
| `THROTTLE 31` | `ERR BAD_VALUE`, ga cũ giữ nguyên |
| `THROTTLE 0`, `DISARM` | `ACK THROTTLE`, `ACK DISARM` |
| `quit` | công cụ thoát |

Chạy giả lập với `--rpm` thì `RPM=` là một số, không phải `NA`.

Ý nghĩa dòng `STATUS`: `STATE` trạng thái · `LINK` còn liên lạc · `SET` ga đặt (%) · `OUT` độ rộng xung **phần mềm đã ghi** (µs, chưa phải số đo) · `RPM` vòng/phút · `FS` số lần failsafe · `RXERR` số byte lỗi · `T` mili giây từ lúc board khởi động.

Sau khi dừng khẩn phải `RESET` rồi mới `ARM` lại. Khi một bài thử đang chạy, các dòng gõ khác `!`/`STOP` bị bỏ (công cụ báo `Đã bỏ qua dòng nhập...`), không chạy sau đó.

Kiểu chạy một lệnh: `python tools/uav4_host.py COM5 --run "STATUS"`. Trước đó phải `quit` công cụ đang mở (một cổng COM chỉ một chương trình dùng). Gõ `!` giữa bài chạy bằng `--run` thì công cụ dừng rồi **thoát**, không về dấu nhắc. Công cụ tự `DISARM` rồi thoát, nên không dùng nó để giữ ga. Nếu board từ chối lệnh trong kiểu này, công cụ gửi `!`, board sang `EMERGENCY_STOP`, cần `--run "RESET"`.

## 7. Đo xung bằng logic analyzer [CHỜ THỬ TRÊN BOARD]

Chưa nối ESC. Bước 6 đã `quit`: **mở lại công cụ** (bước 6, việc 4).

**Làm**
1. Nối GND analyzer với GND board. CH0–CH3 vào `C6, C7, C8, C9`. CH4 vào `A10` (đường máy tính gửi xuống).
2. Đặt tốc độ lấy mẫu từ 1 MHz trở lên. Trong PulseView thêm bộ giải mã UART cho CH4: 115200, 8N1.
3. Đo khi `DISARMED`.
4. `ARM`, đợi 2 giây, `THROTTLE 20`, rồi `THROTTLE 30`, rồi `SET M1 10`.
5. **Độ trễ lệnh:** đặt `THROTTLE 0`, đợi 1 giây. Bấm ghi khoảng 10 giây, gõ `THROTTLE 20`. Trên CH4 tìm chữ `THROTTLE 20` (xen giữa các `PING`, `STATUS`). Đo từ **hết ký tự xuống dòng `\n` của lệnh** đến **cạnh xuống của xung đầu tiên rộng hơn 1000 µs**. Lặp 10 lần, ghi nhỏ nhất, lớn nhất, trung bình.
6. Kết thúc: `THROTTLE 0`, `DISARM`.

**Đúng khi**
- Chu kỳ 20 ms (50 Hz) trên cả 4 kênh.
- `DISARMED`: 1000 µs. Ga 20: 1200 µs. Ga 30: 1300 µs. `SET M1 10`: chỉ C6 về 1100 µs.
- Ga tăng dần, không nhảy bậc (0 → 20 % mất khoảng 0,5 giây).
- **Cập nhật ga ≤ 20 ms:** trong lúc ga đang tăng hoặc giảm, **mỗi khung** (20 ms) xung có độ rộng mới (tăng khoảng 8 µs, giảm khoảng 16 µs mỗi khung) cho tới khi đạt đích. Đây là phép kiểm riêng, khác độ trễ lệnh.
- Độ trễ: đặc tả **dự kiến** tối đa khoảng 5 + 20 + 1,3 ≈ 26 ms. Đây là số phải đo, giả lập không chứng minh được.

## 8. Thử dừng khẩn và mất kết nối (chưa nối ESC)

Trạng thái và câu trả lời: **[ĐÃ THỬ GIẢ LẬP]** (trừ rút dây TXD và bấm nút X). Xung đo được: **[CHỜ THỬ TRÊN BOARD]**.

**Không nối ESC trong cả bước này.** Công cụ chưa mở thì mở (bước 6, việc 4).

"Xung về 1000 µs ngay" nghĩa là board ghi giá trị mới ngay; chân đổi ở khung PWM kế tiếp (≤ 20 ms). Khi có động cơ, rotor còn quay theo quán tính một lúc.

Trước mỗi ca: `ARM`, đợi 2 giây, `THROTTLE 20`.

| Làm | Đúng khi |
|---|---|
| Gõ `STOP` | `ACK STOP`; xung về 1000 µs; `ARM` bị từ chối; `RESET` rồi mới `ARM` lại được |
| Gõ `!` rồi Enter | như trên (`ACK STOP`, công cụ vẫn mở) |
| Bấm Ctrl+C | công cụ báo `Đã nhận Ctrl+C.` và thoát; mở lại, `STATUS` thấy `EMERGENCY_STOP` |
| Đóng cửa sổ công cụ bằng nút X | mở lại, `STATUS` thấy `FAILSAFE`. Thao tác bấm nút X **chưa thử riêng** (giả lập mới thử bằng cách giết tiến trình công cụ) |
| **Rút dây TXD** ở phía A10 (chưa thử cả giả lập) | xung về 1000 µs sau khoảng 300 ms (cộng tối đa một khung 20 ms); công cụ báo không nhận được STATUS và thoát; cắm lại dây, mở lại: `FAILSAFE`, không tự chạy lại (xem ghi chú dưới) |

Sau mỗi ca: `RESET`. Nếu vừa mở lại công cụ mà nó thoát ngay vì `Board báo lỗi ngoài lượt trả lời` (board còn giữ một dòng lệnh dở lúc đứt dây) thì mở lại lần nữa. Lần này `STATUS` thấy `EMERGENCY_STOP` thay vì `FAILSAFE`, vì công cụ đã gửi `!` khi thoát.

**Thử dừng giữa bài (bắt buộc)** [ĐÃ THỬ GIẢ LẬP]: gõ `RESET`, rồi `hold 20 10` (hỏi tháo cánh thì gõ `DA THAO`). Đợi ga lên, khoảng 5 giây, gõ `!` rồi Enter.

**Đúng khi:** xung về 1000 µs ở khung kế tiếp (≤ 20 ms), không đợi hết 10 giây; màn hình hiện `Bài thử bị hủy do dừng khẩn.`, `RESULT 0/1`, `ACK STOP`, rồi `uav4>`. Chưa đạt thì không nối ESC.

## 9. Nối 1 ESC + 1 động cơ [CHỜ THỬ TRÊN BOARD]

> ⚠️ **NGUY HIỂM.** Đã tháo cánh. Động cơ đã kẹp chặt. Có cầu chì. Một người chỉ làm một việc: cầm chỗ ngắt pin.
> Pin ngược cực hoặc sai số cell có thể cháy ESC. Đọc nhãn ESC trước.

**Làm**
1. Rút pin, rút USB.
2. Nối ESC 1:

   | Dây ESC | Nối vào |
   |---|---|
   | tín hiệu | C6 |
   | GND (mass tín hiệu) | GND board |
   | **5 V** (thường màu đỏ, xác nhận theo tài liệu ESC) | **ĐỂ HỞ, bọc kín. Không nối vào đâu** |

3. Nối 3 dây động cơ vào ESC. Nối dây nguồn ESC qua cầu chì tới giắc pin, **chưa cắm pin**.
4. Cắm USB board và FT232, mở công cụ. `STATUS` phải là `DISARMED` và `OUT=1000,1000,1000,1000`.
5. Báo "cắm pin" rồi mới cắm. ESC kêu bíp (ý nghĩa theo tài liệu ESC). Động cơ **đứng yên**.
6. `ARM` → `DA THAO` → đợi 2 giây → `SET M1 10` → `SET M1 0` → `SET M1 20` → `STOP` → `RESET`.
7. Tắt: **rút pin trước**, `quit`, rồi rút USB.

**Đúng khi:** động cơ chỉ quay khi có ga; gõ `STOP` thì xung về 1000 µs trong ≤ 20 ms, rotor còn quay theo quán tính rồi dừng; ESC và dây không nóng bất thường.

Động cơ quay khi chưa ra lệnh, có khói hoặc mùi khét: **rút pin ngay**.
Ga 10 % không quay: thử 20 %; vẫn không quay thì xem bước 10.

## 10. Hiệu chuẩn ESC (chỉ khi cần)

Lệnh và trạng thái: **[ĐÃ THỬ GIẢ LẬP]**. Xung 2000 µs thật và ESC: **[CHỜ THỬ TRÊN BOARD]**.

Hiệu chuẩn = dạy ESC mức ga cao nhất và thấp nhất. Chỉ làm khi tài liệu ESC yêu cầu hoặc ESC không nhận mức 1000 µs là dừng.

> ⚠️ **Bước nguy hiểm nhất.** Board xuất **ga 100 %** (2000 µs). Board **không biết** ESC có điện hay chưa. Nếu ESC đang có điện và đã sẵn sàng, động cơ sẽ chạy hết ga.

### 10.1 Build bản cho phép hiệu chuẩn
1. Rút pin ESC.
2. CubeIDE: chuột phải project → `Properties` → `C/C++ Build > Settings` → tab `Tool Settings` → `MCU GCC Compiler` (hoặc `MCU/MPU GCC Compiler`) `> Preprocessor` → `Define symbols (-D)` → thêm `CAL_ENABLED=1` (cấu hình `Debug`) → `Apply and Close`.
3. `Project > Clean`, build, rồi nạp theo **Khối NẠP** (bước 5).
4. Mở lại công cụ, gõ `HELP`.

**Đúng khi:** `HELP` có thêm dòng `CAL BEGIN M1..M4 | CAL HIGH M1..M4 | CAL LOW`.

### 10.2 Làm thử KHÔNG nối ESC (bắt buộc lần đầu)
1. Tháo mọi ESC khỏi board. Nối GND analyzer với GND board, CH0–CH3 vào **cả 4** chân `C6, C7, C8, C9`. Bấm `NR`, mở công cụ nếu chưa mở.
2. Bấm ghi (đặt dài ít nhất 30 giây), gõ:
   `CAL BEGIN M1` → `DA RUT PIN` → `CAL HIGH M1` → `STATUS` → `CAL LOW`

`CAL BEGIN` chỉ được khi `DISARMED`. Nếu không, công cụ từ chối ngay, không hỏi: `Chỉ gửi CAL BEGIN khi board đang DISARMED.`

**Đúng khi:** analyzer thấy đúng **2000 µs** trên C6, C7–C9 vẫn 1000 µs, sau `CAL LOW` C6 về 1000 µs.

**Chưa đo được như vậy thì không được hiệu chuẩn.**

### 10.3 Hiệu chuẩn thật, từng động cơ
Cần **2 người**: một người gõ lệnh, một người chỉ cầm giắc pin. Mỗi lần khởi động board chỉ làm được **1 động cơ**. Với động cơ `n` (M1=C6, M2=C7, M3=C8, M4=C9):

1. Đọc trước phần tiếng bíp trong tài liệu ESC. Tháo cánh. **Rút pin ESC** (cầm giắc pin trên tay, chưa cắm).
2. Chỉ nối ESC `n` (tín hiệu + GND, dây 5 V để hở) và động cơ `n`.
3. Bấm `NR` (reset board). Mở công cụ nếu chưa mở.
4. Gõ `CAL BEGIN Mn` → `DA RUT PIN`. Thấy `WARN ESC_POWER_MUST_BE_OFF`, `ACK CAL`.
5. Trong vòng 10 giây gõ `CAL HIGH Mn`. **Từ đây có 10 giây cho bước 6–8.**
6. Gõ `STATUS`: kênh `n` phải báo `2000`.
7. **Chờ thêm ít nhất 1 giây**, rồi cắm pin ESC.
8. Nghe tiếng bíp theo tài liệu ESC, gõ `CAL LOW`.
9. Nghe bíp xác nhận, rồi **rút pin ESC**.
10. Động cơ kế tiếp: làm lại từ bước 1.

**Đúng khi:** `CAL LOW` trả `ACK CAL`, ESC bíp xác nhận theo tài liệu của nó.

Quá 10 giây: board tự về 1000 µs, `DISARMED`; `CAL LOW` sẽ báo `ERR NOT_CALIBRATING`. Rút pin, bấm `NR`, làm lại.
Gõ sai động cơ ở `CAL HIGH`: `ERR CAL_NOT_BEGUN`, làm lại từ `CAL BEGIN`.
Có gì lạ: rút pin, hoặc gõ `!` rồi Enter.

### 10.4 Trả về bản thường (bắt buộc)
1. Rút pin ESC.
2. Xóa dòng `CAL_ENABLED=1` đã thêm → `Project > Clean` → build → nạp theo **Khối NẠP** (bước 5).
3. Mở lại công cụ, gõ `CAL BEGIN M1` → `DA RUT PIN`.

**Đúng khi:** board trả `ERR CAL_DISABLED`.

## 11. Chạy 4 động cơ [CHỜ THỬ TRÊN BOARD]

(Lệnh đã thử giả lập; phần cứng chưa.)

**Làm**
1. Rút pin, rút USB.
2. Nối đủ theo bảng nối dây (chép từ `hardware/noi-day.csv`):

| Thiết bị | Chân thiết bị | Board |
|---|---|---|
| ESC 1 (M1) | tín hiệu / GND | C6 / GND |
| ESC 2 (M2) | tín hiệu / GND | C7 / GND |
| ESC 3 (M3) | tín hiệu / GND | C8 / GND |
| ESC 4 (M4) | tín hiệu / GND | C9 / GND |
| ESC 1–4 | dây 5 V | **để hở, bọc từng sợi riêng** |
| FT232 | RXD / TXD / GND | A9 / A10 / GND |
| Cảm biến tốc độ (nếu có) | 3V3 / GND / D0 | 3.3V / GND / A0 |
| Tụ 100 µF / 16 V | cực dương / cực âm (vạch) | 5V / GND |

   > ⚠️ Tụ cắm ngược cực có thể phồng, nổ.

3. Pin chung cho 4 ESC đi qua cầu chì. Kiểm cầu chì, dây, pin chịu được tổng dòng 4 động cơ.
4. Cấp điện đúng thứ tự (bước 9.4–9.5).
5. `ARM`, đợi 2 giây. Thử riêng `SET M1 15`, `SET M1 0`, rồi M2, M3, M4.
6. `THROTTLE 15`, `THROTTLE 0`.
7. Bài nghiệm thu: `cycle 100 20` (giả lập chạy khoảng 1,5 phút). Muốn dừng: **rút pin**, hoặc gõ `!` rồi Enter (Ctrl+C cũng được).
8. Tắt, đúng thứ tự: **rút pin ESC** → `quit` → rút USB-C và USB FT232. Xong mới được đổi dây.

**Đúng khi:** `SET Mn` chỉ quay đúng động cơ `n`; `cycle` in `RESULT 100/100`.

## 12. Đo số liệu

Lệnh công cụ: **[ĐÃ THỬ GIẢ LẬP]**. Số đo: **[CHỜ THỬ TRÊN BOARD]**. Số từ giả lập **không** ghi vào bảng.

**Thứ tự bắt buộc:** đang tắt hết theo bước 11, việc 8 (pin ESC đã rút) → mắc wattmeter, dán đầu dò nhiệt → kiểm lại chiều dây → rồi mới cấp điện theo bước 9, việc 4–5 (gồm mở lại công cụ).

**Lệnh**
- `cycle 100 20`: tăng/giảm ga 100 lượt. Lưu số liệu: `quit` công cụ đang mở trước, rồi `python tools/uav4_host.py COM5 --run "cycle 100 20" --log cycle.csv`
- `hold 20 30`: giữ ga 20 % trong 30 giây, in RPM trung bình, độ lệch chuẩn, độ ổn định (= độ lệch chuẩn / trung bình × 100 %, càng nhỏ càng ổn). Cảm biến chỉ đo động cơ mà nó đang chĩa vào. `RPM = NA` chỉ khi **chưa từng** có xung từ lúc board khởi động. Đã có xung rồi mà mất quá 500 ms thì báo `0`: thấy `0` lúc động cơ đang quay thì kiểm cảm biến.
- `armtest 20`: ARM rồi DISARM 20 lần, in tỷ lệ lỗi.

Các bài này tự ARM. `hold` và `cycle` xong thì đưa ga về 0 và DISARM. Gõ `!` giữa bài thì bài bị hủy, tính là hỏng: **không** ghi kết quả đó vào bảng, `RESET` rồi chạy lại (bài chạy bằng `--run` thì công cụ đã thoát: mở lại rồi mới `RESET`).

**Dụng cụ**
- Dòng: wattmeter mắc **nối tiếp** trên dây nguồn, đúng chiều, đọc trong lúc chạy `hold 20 30`. Đo **hai kiểu**:
  - **Từng ESC:** wattmeter ở nhánh nguồn riêng của ESC đó; so với nhãn ESC. Làm lần lượt cả 4.
  - **Tổng:** wattmeter giữa pin và chỗ chia ra 4 ESC; so với khả năng của nguồn (pin), cầu chì và dây.
  - Mắc lần đầu cũng như mỗi lần dời: phải tắt theo bước 11, việc 8 trước. **Không bao giờ mắc hay tháo wattmeter khi còn cắm pin.**
- Nhiệt: dán đầu dò K lên ESC khi chưa cắm pin. Vượt mức trên nhãn ESC thì dừng.

**Bảng điền**

| Mục | Cách đo | Đạt khi | Lần 1 | Lần 2 | Lần 3 | Ghi chú |
|---|---|---|---|---|---|---|
| Lượt tăng/giảm ga | `cycle 100 20` | 100 lượt liên tiếp, 0 lỗi | | | | |
| Mất lệnh > 300 ms | làm ở bước 8, **không nối ESC** | về 1000 µs, FAILSAFE, không tự chạy lại | | | | |
| Khung PWM | logic analyzer | 50 Hz, 1000–1300 µs | | | | |
| Cập nhật ga (ms) | bước 7, lúc đang ramp | mỗi khung có giá trị mới, ≤ 20 ms | | | | |
| Thời gian đáp ứng (ms) | bước 7, độ trễ lệnh | ghi số đo | | | | |
| Ổn định RPM (%) | `hold 20 30` | ghi số đo | | | | |
| Dòng từng ESC (A) | wattmeter ở nhánh ESC | không vượt nhãn ESC | | | | ghi ESC 1–4 |
| Dòng tổng (A) | wattmeter sau pin | không vượt khả năng pin, cầu chì, dây | | | | |
| Nhiệt ESC (°C) | đầu dò K | không vượt nhãn ESC | | | | |
| Lỗi arming (%) | `armtest 20` | ghi số đo | | | | |

## 13. Lỗi thường gặp

| Thấy | Nghĩa / cách xử lý |
|---|---|
| `Không mở được cổng` | sai số COM, chưa cắm FT232, hoặc chương trình khác đang giữ cổng |
| `No module named 'serial'` | chạy `python -m pip install pyserial` |
| `Không nhận được STATUS mới` hoặc `Không nhận được ACK` | TXD/RXD chưa nối chéo, thiếu GND, sai COM, board chưa có điện hoặc chưa nạp |
| `ERR NO_LINK` | công cụ không còn gửi giữ liên kết; dùng đúng `uav4_host.py`, không dùng terminal gõ tay |
| `ERR NOT_ARMED` | chưa `ARM`, hoặc chưa đợi đủ 2 giây |
| `ERR NOT_DISARMED` | đang ARM rồi, hoặc đang dừng/failsafe (cần `RESET`) |
| `Board không nhận lệnh DISARM, chuyển sang dừng khẩn` | board trả lỗi cho lệnh DISARM (có thể do nhiễu trên dây); công cụ đã gửi `!` và thoát. Mở lại, kiểm dây và GND, rồi `RESET` |
| `ERR NEED_RESET` | đang `FAILSAFE`/`EMERGENCY_STOP`: tìm nguyên nhân, `RESET`, rồi `ARM` |
| `ERR NOTHING_TO_RESET` | không có gì cần reset |
| `ERR BAD_VALUE` | ga phải là số nguyên 0–30 |
| `ERR BAD_MOTOR` | chỉ có M1–M4 |
| `ERR CAL_DISABLED` | bản thường, đúng như thiết kế (bước 10) |
| `Chỉ gửi CAL BEGIN khi board đang DISARMED.` (hoặc `ERR NOT_READY`) | `DISARM`, hoặc `RESET` nếu đang dừng/failsafe, rồi thử lại |
| `Chưa nhận được xác nhận dừng khẩn từ board` | **rút pin ngay**, rồi kiểm dây và cổng |
| `Đã bỏ qua dòng nhập...` | dòng gõ lúc bài đang chạy bị bỏ; đợi xong rồi gõ lại |
| `ERR REBOOT_FIRST` | đã ARM hoặc đã hiệu chuẩn từ lúc bật: rút pin ESC, bấm `NR` |
| `ERR CAL_NOT_BEGUN` | chưa `CAL BEGIN`, quá 10 giây, hoặc sai động cơ |
| `ERR UNKNOWN_COMMAND`, `ERR TOO_MANY_ARGUMENTS`, `ERR LINE_DISCARDED` | gõ sai, dòng quá 31 ký tự hoặc nhiễu đường truyền |
| `BOOT UAV4 WATCHDOG_RESET` | board bị treo và tự reset, đang `FAILSAFE`. Rút pin, ghi lại việc vừa làm, rồi `RESET` |
| Bài thử báo `Board đang ở ...` | kiểm nguyên nhân dừng, gõ `RESET`, chạy lại |
| Động cơ không quay | kiểm dây tín hiệu, GND chung, pin; có thể ESC cần hiệu chuẩn |
| Xung sai tần số | firmware giả định thạch anh 8 MHz; kiểm board |
