/*
 * Test logic bang thoi gian ao: main.c + command/safety/motor_control/ramp THAT,
 * pwm/uart/rpm/watchdog GIA. Ket qua mong doi viet tu docs/DAC-TA.md (so muc ghi o moi nhom).
 * -DCAL_ENABLED=1U -DTEST_CAL=1 : ban co hieu chuan.  -DREAL_UART : dung uart_link.c that + thanh ghi gia.
 * Moi vong lap cua firmware = 1 ms (mac dinh); test chay trong 1 fiber, firmware fiber khac.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ctype.h>
#include <stdlib.h>
#include "stm32f4xx_hal.h"
#include "harness.h"
#include "pwm.h"
#include "rpm.h"
#include "safety.h"
#include "uart_link.h"
#include "watchdog.h"

/* Ky vong cua TEST, doc lap voi config.h cua Core: mac dinh PHAI la CAL tat (muc 6). */
#ifndef TEST_CAL
#define TEST_CAL 0
#endif

int fw_main(void);

/* ---------- phan cung gia ---------- */
static uint32_t T, target, step_ms = 1, jump_ms;
static uint16_t out[4] = {1000, 1000, 1000, 1000};
static void *fib_test, *fib_fw;
static char tx[1 << 17];
static int txl;
static char tx_last = '\n';
static int bad_crlf;
static int32_t fake_rpm = -1;
static uint32_t fake_rxerr;
static bool fake_wd;

/* vi pham bat bien: ghi lan dau, dem tat ca */
static int n_viol;
static char viol[200];
static void violate(const char *what)
{
    if (n_viol++ == 0) {
        snprintf(viol, sizeof viol, "T=%u state=%s out=%u,%u,%u,%u: %s", (unsigned)T,
                 safety_state_name(), out[0], out[1], out[2], out[3], what);
    }
}
static int is(const char *name) { return strcmp(safety_state_name(), name) == 0; }

/* dong lenh firmware da doc: toi da 1 dong (hoac 1 '!') moi vong (muc 3) */
static uint32_t last_line_t;
static int lines_this_loop, stops_this_loop, max_lines_per_loop;
static bool line_nonempty, after_stop;
static void saw_byte(char c)
{
    if (c == '!') {
        lines_this_loop++;
        stops_this_loop++;
        after_stop = true;
        last_line_t = T;
    } else if (c == '\r' || c == '\n') {
        if (line_nonempty && !after_stop) {
            lines_this_loop++;
            last_line_t = T;
        }
        line_nonempty = after_stop = false;
    } else {
        line_nonempty = true;
    }
}

static void tx_add(char c)
{
    if (c == '\n' && tx_last != '\r') {
        bad_crlf++;
    }
    tx_last = c;
    if (txl < (int)sizeof tx - 1) {
        tx[txl++] = c;
        tx[txl] = 0;
    }
}

void pwm_init(void) { for (int i = 0; i < 4; i++) out[i] = 1000; }
void pwm_write_us(uint8_t m, uint16_t us)
{
    if (m >= 4) {
        violate("pwm_write_us sai kenh");
        return;
    }
    out[m] = us;
    if (us < 1000 || us > 2000) {
        violate("xung ngoai 1000..2000");
    }
    if (us != 1000 && !is("ARMED") && !is("CALIBRATING")) {
        violate("ghi xung khac 1000 khi khong ARMED/CALIBRATING");
    }
    if (us > 1300 && is("ARMED")) {
        violate("ARMED ghi qua 1300");
    }
}
void rpm_init(void) {}
void rpm_irq(void) {}
int32_t rpm_read(uint32_t now) { (void)now; return fake_rpm; }
bool watchdog_caused_reset(void) { return fake_wd; }
void watchdog_start(void) {}

uint32_t __get_PRIMASK(void) { return 0; }
void __disable_irq(void) {}
void __set_PRIMASK(uint32_t v) { (void)v; }

#ifndef REAL_UART
static struct { char c; bool e; } rxq[1 << 16];
static unsigned rxh, rxt;
static void push(char c, bool error)
{
    rxq[rxh].c = c;
    rxq[rxh].e = error;
    rxh = (rxh + 1) & 0xFFFF;
}
void uart_link_init(void) {}
bool uart_link_read(char *c, bool *error)
{
    if (rxh == rxt) {
        return false;
    }
    *c = rxq[rxt].c;
    *error = rxq[rxt].e;
    rxt = (rxt + 1) & 0xFFFF;
    saw_byte(*c);
    return true;
}
void uart_link_write(const char *s) { while (*s) tx_add(*s++); }
uint32_t uart_link_error_count(void) { return fake_rxerr; }
static int rx_pending(void) { return rxh != rxt; }
static void tx_drain(void) {}
#else
TIM_TypeDef fake_tim5;
USART_TypeDef fake_usart1;
GPIO_TypeDef fake_gpioa;
void HAL_GPIO_Init(GPIO_TypeDef *p, GPIO_InitTypeDef *i) { (void)p; (void)i; }
int HAL_UART_Init(UART_HandleTypeDef *h) { (void)h; return HAL_OK; }
void HAL_NVIC_SetPriority(IRQn_Type q, uint32_t a, uint32_t b) { (void)q; (void)a; (void)b; }
void HAL_NVIC_EnableIRQ(IRQn_Type q) { (void)q; }
static void push(char c, bool error)
{
    fake_usart1.SR = USART_SR_RXNE | (error ? USART_SR_FE : 0);
    fake_usart1.DR = (uint8_t)c;
    uart_link_irq();
    fake_usart1.SR = 0;
}
/* uart_link.c duoc bien dich voi -Duart_link_read=real_uart_link_read */
bool real_uart_link_read(char *c, bool *error);
bool uart_link_read(char *c, bool *error)
{
    if (!real_uart_link_read(c, error)) {
        return false;
    }
    saw_byte(*c);
    return true;
}
static void tx_drain(void)
{
    while (fake_usart1.CR1 & USART_CR1_TXEIE) {
        fake_usart1.SR = USART_SR_TXE;
        uart_link_irq();
        if (fake_usart1.CR1 & USART_CR1_TXEIE) {
            tx_add((char)fake_usart1.DR);
        }
    }
    fake_usart1.SR = 0;
}
#endif

/* ---------- bat bien kiem sau MOI vong lap (muc 2, 3, 6) ---------- */
static char prev_state[24] = "DISARMED";
static uint16_t prev_out[4] = {1000, 1000, 1000, 1000};
static uint32_t arming_since;
static bool ever_armed;
static int cal_entries;
static bool check_ramp;   /* chi bat o ca ramp + ngau nhien, de ca khac do dung ly do */
static long ms_armed, ms_cal;

static void end_of_loop(void)
{
    const char *s = safety_state_name();
    int at1000 = 0, at2000 = 0;
    for (int i = 0; i < 4; i++) {
        at1000 += out[i] == 1000;
        at2000 += out[i] == 2000;
    }
    if (is("ARMED")) {
        ms_armed += step_ms;
        for (int i = 0; i < 4; i++) {
            if (out[i] < 1000 || out[i] > 1300) violate("ARMED ngoai 1000..1300");
        }
        if (strcmp(prev_state, "ARMED") != 0) {
            if (strcmp(prev_state, "ARMING_CHECK") != 0) violate("vao ARMED khong qua ARMING_CHECK");
            else if (T - arming_since < 2000) violate("ARMING_CHECK ngan hon 2000 ms");
        } else if (check_ramp) {
            for (int i = 0; i < 4; i++) {
                int d = (int)out[i] - (int)prev_out[i];
                if (d > 2 || d < -4) violate("ramp nhanh hon +2/-4 moi vong");
            }
        }
        ever_armed = true;
    } else if (is("CALIBRATING")) {
        ms_cal += step_ms;
        if (at2000 != 1 || at1000 != 3) violate("CALIBRATING phai dung 1 kenh 2000");
        if (strcmp(prev_state, "CALIBRATING") != 0) {
            if (++cal_entries > 1) violate("xuat muc cao hieu chuan lan 2");
            if (ever_armed) violate("hieu chuan sau khi da ARMED");
            if (!TEST_CAL) violate("CAL tat ma vao CALIBRATING");
        }
    } else if (at1000 != 4) {
        violate("trang thai khong chay phai 1000 ca 4 kenh");
    }
    if (is("ARMING_CHECK") && strcmp(prev_state, "ARMING_CHECK") != 0) {
        arming_since = T;
    }
    if ((is("ARMED") || is("ARMING_CHECK") || is("CALIBRATING") || is("CAL_WAIT")) &&
        T - last_line_t > 300 + step_ms - 1) {
        violate("qua 300 ms khong co lenh ma chua FAILSAFE");
    }
    if (stops_this_loop && !is("EMERGENCY_STOP")) {
        violate("doc '!' ma khong EMERGENCY_STOP ngay");
    }
    if (lines_this_loop > max_lines_per_loop) {
        max_lines_per_loop = lines_this_loop;
    }
    lines_this_loop = stops_this_loop = 0;
    snprintf(prev_state, sizeof prev_state, "%s", s);
    memcpy(prev_out, out, sizeof out);
}

static int ticks_since_refresh, max_ticks_per_loop, n_refresh;
void watchdog_refresh(void)
{
    if (n_refresh++ > 0 && ticks_since_refresh > max_ticks_per_loop) {
        max_ticks_per_loop = ticks_since_refresh;
    }
    ticks_since_refresh = 0;
}

uint32_t HAL_GetTick(void)
{
    static bool started;
    ticks_since_refresh++;
    if (started) {
        end_of_loop();
    }
    started = true;
    tx_drain();
    while (T >= target) {
        SwitchToFiber(fib_test);
    }
    T += step_ms + jump_ms;
    jump_ms = 0;
    return T;
}

/* ---------- ham dieu khien tu phia test ---------- */
static void run(uint32_t ms) { target = T + ms; SwitchToFiber(fib_fw); tx_drain(); }
static void run_to(uint32_t t) { if (t > T) run(t - T); }
static void send_raw(const char *s) { while (*s) push(*s++, false); }
static void send(const char *s) { send_raw(s); push('\n', false); }
static void tx_clear(void) { txl = 0; tx[0] = 0; }
/* chay toi khi firmware doc het hang doi (moi vong 1 dong) */
static void flush_rx(void)
{
    int guard = 0;
    run(1);
#ifndef REAL_UART
    while (rx_pending() && ++guard < 2000) run(1);
#else
    (void)guard;
#endif
}
/* gui 1 lenh; tra ve khi da xu ly, T = 'now' cua vong xu ly cuoi */
static const char *cmd(const char *s) { tx_clear(); send(s); flush_rx(); return tx; }
/* so NGUYEN DONG; mau ket thuc bang ' ' hoac '=' thi so dau dong */
static int line_index(const char *want)
{
    size_t n = strlen(want);
    int prefix = n > 0 && (want[n - 1] == ' ' || want[n - 1] == '=');
    const char *p = tx;
    for (int i = 0; *p != 0; i++) {
        const char *end = strstr(p, "\r\n");
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if ((prefix ? len >= n : len == n) && memcmp(p, want, n) == 0) return i;
        if (end == NULL) break;
        p = end + 2;
    }
    return -1;
}
static int has(const char *want) { return line_index(want) >= 0; }
/* co 'word' dung nguyen tu (DISARM khong tinh la ARM) */
static int has_word(const char *word)
{
    size_t n = strlen(word);
    for (const char *p = tx; (p = strstr(p, word)) != NULL; p += n) {
        if ((p == tx || !isalnum((unsigned char)p[-1])) && !isalnum((unsigned char)p[n])) return 1;
    }
    return 0;
}
#define EXPECT(line, reply) do { cmd(line); CHECK(has(reply), "gui '%s' cho '%s', nhan '%s'", line, reply, tx); } while (0)
#define EXPECT_STATE(name) CHECK(is(name), "T=%u can %s, dang %s", (unsigned)T, name, safety_state_name())
static int all_out(uint16_t v) { return out[0] == v && out[1] == v && out[2] == v && out[3] == v; }
#define EXPECT_OUT(a, b, c, d) CHECK(out[0] == (a) && out[1] == (b) && out[2] == (c) && out[3] == (d), \
    "T=%u can OUT %d,%d,%d,%d, co %u,%u,%u,%u", (unsigned)T, a, b, c, d, out[0], out[1], out[2], out[3])
#define EXPECT_ALL(v) EXPECT_OUT(v, v, v, v)

/* chay ms mili giay, PING moi 100 ms */
static void keep(uint32_t ms)
{
    static uint32_t last_ping;
    uint32_t end = T + ms;
    while (T < end) {
        if (T - last_ping >= 100 || T < last_ping) {
            send("PING");
            last_ping = T;
        }
        uint32_t next = last_ping + 100;
        run_to(next < end ? next : end);
    }
}
static void arm(void)
{
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    keep(2100);
    EXPECT_STATE("ARMED");
}
static void throttle(const char *line)
{
    EXPECT(line, "ACK ");
    keep(1000);
}
static void to_failsafe(void) { run(400); EXPECT_STATE("FAILSAFE"); }

typedef struct {
    char state[20], link[8], rpm[16];
    unsigned set[4], out[4], fs, rxerr, t;
    int fields, exact;
} Status;
static Status status(void)
{
    Status s = {0};
    int n = -1;
    cmd("STATUS");
    const char *p = strstr(tx, "STATE=");
    if (p != NULL && (p == tx || p[-1] == '\n')) {
        s.fields = sscanf(p, "STATE=%19s LINK=%7s SET=%u,%u,%u,%u OUT=%u,%u,%u,%u RPM=%15s FS=%u RXERR=%u T=%u%n",
                          s.state, s.link, &s.set[0], &s.set[1], &s.set[2], &s.set[3],
                          &s.out[0], &s.out[1], &s.out[2], &s.out[3], s.rpm, &s.fs, &s.rxerr, &s.t, &n);
        s.exact = s.fields == 14 && n > 0 && p == tx && strcmp(p + n, "\r\n") == 0;
    }
    CHECK(s.fields >= 13, "khong doc duoc dong STATUS: '%s'", tx);
    return s;
}
#define EXPECT_SET(a, b, c, d) do { Status s_ = status(); \
    CHECK(s_.set[0] == (a) && s_.set[1] == (b) && s_.set[2] == (c) && s_.set[3] == (d), \
          "can SET %d,%d,%d,%d, co %u,%u,%u,%u", a, b, c, d, s_.set[0], s_.set[1], s_.set[2], s_.set[3]); } while (0)

/* ================= muc 2: xung va ga ================= */
static void c_xung_ga(void)
{
    arm();
    throttle("THROTTLE 20"); EXPECT_ALL(1200);
    throttle("THROTTLE 30"); EXPECT_ALL(1300);
    throttle("THROTTLE 7");  EXPECT_ALL(1070);
    throttle("THROTTLE 0");  EXPECT_ALL(1000);
    throttle("SET M1 5");    EXPECT_OUT(1050, 1000, 1000, 1000);
    throttle("SET M2 10");   EXPECT_OUT(1050, 1100, 1000, 1000);
    throttle("SET M3 15");   EXPECT_OUT(1050, 1100, 1150, 1000);
    throttle("SET M4 30");   EXPECT_OUT(1050, 1100, 1150, 1300);
}
static void c_gioi_han_ga(void)
{
    static const char *const bad[] = {
        "THROTTLE 31", "THROTTLE 100", "THROTTLE -1", "THROTTLE 1.5", "THROTTLE abc",
        "THROTTLE 99999", "THROTTLE 4294967297", "SET M1 31", "SET M2 -5", "UP 31", "DOWN 31", "UP -1"
    };
    arm();
    throttle("THROTTLE 20");
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        EXPECT(bad[i], "ERR BAD_VALUE");
        CHECK(!has("ACK "), "'%s' van ACK", bad[i]);
    }
    keep(500);
    EXPECT_ALL(1200);
    EXPECT_SET(20, 20, 20, 20);
}
static void c_up_down_kep(void)
{
    arm();
    throttle("SET M1 29");
    throttle("SET M2 10");
    EXPECT("UP 5", "ACK UP");     EXPECT_SET(30, 15, 5, 5);
    keep(1000);                   EXPECT_OUT(1300, 1150, 1050, 1050);
    EXPECT("UP 30", "ACK UP");    EXPECT_SET(30, 30, 30, 30);
    EXPECT("DOWN 7", "ACK DOWN"); EXPECT_SET(23, 23, 23, 23);
    EXPECT("DOWN 30", "ACK DOWN"); EXPECT_SET(0, 0, 0, 0);
    keep(1000);                   EXPECT_ALL(1000);
}
/* chay toi khi kenh 0 dat 'goal'; tra ve so ms */
static uint32_t ms_to_reach(uint16_t goal, uint32_t limit)
{
    uint32_t t0 = T;
    while (out[0] != goal && T - t0 < limit) keep(1);
    return T - t0;
}
static void c_ramp_toc_do(void)
{
    arm();
    EXPECT("THROTTLE 30", "ACK THROTTLE");
    uint16_t last = out[0];
    uint32_t t_last = 0, t0 = T;
    int bad_step = 0, bad_gap = 0, changes = 0;
    while (out[0] != 1300 && T - t0 < 3000) {
        keep(1);
        if (out[0] != last) {
            bad_step += out[0] - last != 2;
            if (t_last != 0) bad_gap += T - t_last != 5;
            t_last = T;
            last = out[0];
            changes++;
        }
    }
    CHECK(changes >= 149 && !bad_step, "tang: %d lan doi, %d lan khac +2 us", changes, bad_step);
    CHECK(!bad_gap, "tang: %d khoang khac 5 ms", bad_gap);
    CHECK(T - t0 >= 740 && T - t0 <= 760, "0->30%% mat %u ms, can ~750", (unsigned)(T - t0));
    EXPECT("THROTTLE 0", "ACK THROTTLE");
    uint32_t down = ms_to_reach(1000, 3000);
    CHECK(down >= 365 && down <= 385, "30->0%% mat %u ms, can ~375", (unsigned)down);
}
static void c_ramp_khong_troi(void)
{
    /* vong lap 3 ms: nhip co dinh van phai xong ~750 ms */
    arm();
    EXPECT("THROTTLE 30", "ACK THROTTLE");
    step_ms = 3;
    uint32_t ms = ms_to_reach(1300, 3000);
    CHECK(ms >= 730 && ms <= 775, "vong 3 ms: 0->30%% mat %u ms, can ~750 (nhip troi)", (unsigned)ms);
}
static void c_ramp_khong_chay_bu(void)
{
    arm();
    EXPECT("THROTTLE 30", "ACK THROTTLE");
    keep(100);
    uint16_t before = out[0];
    CHECK(before > 1000 && before < 1200, "chua ramp: %u", before);
    jump_ms = 100;
    keep(1);
    keep(10);
    CHECK(out[0] - before <= 10, "sau khi tre 100 ms tang %d us trong 10 ms (chay bu don)", out[0] - before);
}
static void c_100_luot(void)
{
    int ok = 0;
    arm();
    for (int i = 0; i < 100; i++) {
        cmd("THROTTLE 20"); keep(600);
        int up = all_out(1200);
        cmd("THROTTLE 0"); keep(350);
        ok += up && all_out(1000) && is("ARMED");
    }
    CHECK(ok == 100, "100 luot tang/giam: dat %d", ok);
}

/* ================= muc 3: trang thai ================= */
static void c_khoi_dong(void)
{
    run(5);
    CHECK(strcmp(tx, "BOOT UAV4\r\n") == 0, "boot: '%s'", tx);
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
    run(3000);
    EXPECT_STATE("DISARMED");
    keep(3000);
    EXPECT_STATE("DISARMED");
    CHECK(max_ticks_per_loop == 1, "HAL_GetTick goi %d lan trong 1 vong (muc 3: lay now 1 lan)", max_ticks_per_loop);
}
static void c_watchdog_reset(void)
{
    run(5);
    CHECK(strcmp(tx, "BOOT UAV4 WATCHDOG_RESET\r\n") == 0, "boot: '%s'", tx);
    EXPECT_STATE("FAILSAFE");
    keep(500);
    EXPECT("ARM", "ERR NOT_DISARMED");
    EXPECT_STATE("FAILSAFE");
    EXPECT("RESET", "ACK RESET");
    EXPECT_STATE("DISARMED");
    arm();
}
static void c_arm_2s(void)
{
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    uint32_t t0 = T;
    EXPECT_STATE("ARMING_CHECK");
    EXPECT("THROTTLE 20", "ERR NOT_ARMED");
    EXPECT("ARM", "ERR NOT_DISARMED");
    keep(t0 + 1999 - T);
    EXPECT_STATE("ARMING_CHECK");
    EXPECT_ALL(1000);
    keep(t0 + 2001 - T);
    EXPECT_STATE("ARMED");
    keep(500);
    EXPECT_ALL(1000);
    EXPECT("ARM", "ERR NOT_DISARMED");
    EXPECT_STATE("ARMED");
}
static void c_arm_can_lien_ket(void)
{
    EXPECT("ARM", "ERR NO_LINK");
    EXPECT_STATE("DISARMED");
    run(400);
    cmd("PING");
    run(300);
    EXPECT("ARM", "ERR NO_LINK");
    EXPECT_STATE("DISARMED");
    run(400);
    cmd("PING");
    run(299);
    EXPECT("ARM", "ACK ARM");
    EXPECT_STATE("ARMING_CHECK");
}
static void c_arm_lai_ga_0(void)
{
    arm();
    throttle("THROTTLE 30");
    EXPECT("DISARM", "ACK DISARM");
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
    arm();
    keep(1000);
    EXPECT_ALL(1000);
    EXPECT_SET(0, 0, 0, 0);
}
/* tra ve t0 = luc xu ly lenh hop le cuoi */
static uint32_t armed_then_silent(void)
{
    arm();
    throttle("THROTTLE 30");
    cmd("PING");
    return T;
}
static void c_mat_lenh_300_301(void)
{
    uint32_t t0 = armed_then_silent();
    run_to(t0 + 300);
    EXPECT_STATE("ARMED");
    EXPECT_ALL(1300);
    run(1);
    EXPECT_STATE("FAILSAFE");
    EXPECT_ALL(1000);
    Status s = status();
    CHECK(s.fs == 1, "FS=%u", s.fs);
    keep(3000);
    EXPECT_STATE("FAILSAFE");
    EXPECT("ARM", "ERR NOT_DISARMED");
    EXPECT_STATE("FAILSAFE");
    EXPECT("RESET", "ACK RESET");
    keep(3000);
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
}
static void c_ping_o_300ms(void)
{
    uint32_t t0 = armed_then_silent();
    run_to(t0 + 299);
    cmd("PING");
    CHECK(T == t0 + 300, "PING xu ly o %u ms", (unsigned)(T - t0));
    EXPECT_STATE("ARMED");
    run_to(t0 + 600);
    EXPECT_STATE("ARMED");
    EXPECT_ALL(1300);
    run(1);
    EXPECT_STATE("FAILSAFE");
}
static void c_ping_o_301ms(void)
{
    uint32_t t0 = armed_then_silent();
    run_to(t0 + 300);
    cmd("PING");
    EXPECT_STATE("FAILSAFE");
    EXPECT_ALL(1000);
}
static void c_lenh_muon_301(void)
{
    uint32_t t0 = armed_then_silent();
    run_to(t0 + 300);
    EXPECT("THROTTLE 30", "ERR NOT_ARMED");
    EXPECT_STATE("FAILSAFE");
    EXPECT_ALL(1000);
}
static void c_mat_lenh_arming(void)
{
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    uint32_t t0 = T;
    run_to(t0 + 300);
    EXPECT_STATE("ARMING_CHECK");
    run(1);
    EXPECT_STATE("FAILSAFE");
    keep(2500);
    EXPECT_STATE("FAILSAFE");
}
static void c_err_khong_giu_lien_ket(void)
{
    static const char *const bad[] = { "XYZ", "THROTTLE 99", "SET M9 1", "ARM", "RESET", "A B C D E" };
    uint32_t t0 = armed_then_silent();
    for (int i = 0; i < 6; i++) {
        run_to(t0 + 40 * (i + 1));
        EXPECT(bad[i], "ERR ");
    }
    run_to(t0 + 300);
    EXPECT_STATE("ARMED");
    run(1);
    EXPECT_STATE("FAILSAFE");
}
static void c_mot_dong_moi_vong(void)
{
    arm();
    tx_clear();
    send("THROTTLE 10");
    send("THROTTLE 20");
    send("THROTTLE 25");
    run(1);
    CHECK(strcmp(tx, "ACK THROTTLE\r\n") == 0, "1 vong chi duoc xu ly 1 dong, nhan: '%s'", tx);
    run(5);
    EXPECT_SET(25, 25, 25, 25);
    tx_clear();
    send("!");
    send("RESET");
    run(1);
    CHECK(has("ACK STOP") && !has("ACK RESET"), "vong co '!' van chay dong sau: '%s'", tx);
    flush_rx();
    CHECK(max_lines_per_loop == 1, "doc toi %d dong/'!' trong 1 vong", max_lines_per_loop);
}
static void c_stop_moi_trang_thai(void)
{
    EXPECT("STOP", "ACK STOP");          /* tu DISARMED */
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT("RESET", "ACK RESET");
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    EXPECT("STOP", "ACK STOP");          /* tu ARMING_CHECK */
    keep(2500);
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT("RESET", "ACK RESET");
    arm();
    throttle("THROTTLE 30");
    tx_clear();
    send_raw("!");                        /* tu ARMED, khong can xuong dong */
    run(1);
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT_ALL(1000);
    CHECK(has("ACK STOP"), "'!' khong ACK STOP: '%s'", tx);
    send_raw("\n");
    run(2);
    EXPECT("!", "ACK STOP");             /* tu ESTOP */
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT("RESET", "ACK RESET");
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    to_failsafe();
    EXPECT("!", "ACK STOP");             /* tu FAILSAFE */
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT("RESET", "ACK RESET");
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    to_failsafe();
    EXPECT("STOP", "ACK STOP");
    EXPECT_STATE("EMERGENCY_STOP");
}
static void stop_from_armed(const char *line)
{
    arm();
    throttle("THROTTLE 30");
    cmd(line);
    CHECK(has("ACK STOP"), "'%s' khong ACK STOP: '%s'", line, tx);
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT_ALL(1000);
}
static void c_cham_than_giua_dong(void)
{
    stop_from_armed("THRO!");
    CHECK(!has_word("UNKNOWN_COMMAND"), "phan truoc '!' van chay: '%s'", tx);
}
static void c_x_cham_than_reset(void)
{
    stop_from_armed("x!RESET");
    CHECK(!has("ACK RESET"), "x!RESET mo khoa: '%s'", tx);
    CHECK(has("ERR LINE_DISCARDED"), "thieu ERR LINE_DISCARDED: '%s'", tx);
    EXPECT("!ab!RESET", "ACK STOP");
    CHECK(!has("ACK RESET"), "!ab!RESET mo khoa: '%s'", tx);
    EXPECT_STATE("EMERGENCY_STOP");
    static const char *const clean[] = { "!", "!\r" };
    for (int i = 0; i < 2; i++) {
        cmd(clean[i]);
        CHECK(strcmp(tx, "ACK STOP\r\n") == 0, "'!' tron phai chi ACK STOP, nhan '%s'", tx);
    }
    EXPECT("RESET", "ACK RESET");        /* dong sau CR/LF chay binh thuong */
    EXPECT_STATE("DISARMED");
}
static void c_cham_than_dong_hong(void)
{
    arm();
    throttle("THROTTLE 30");
    push('A', false);
    push('B', true);
    EXPECT("!", "ACK STOP");
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT_ALL(1000);
    EXPECT("RESET", "ACK RESET");
    arm();
    tx_clear();
    push('!', true);                      /* chinh byte '!' bi danh dau loi */
    flush_rx();
    EXPECT_STATE("EMERGENCY_STOP");
    send_raw("\n");
    run(3);
    EXPECT("RESET", "ACK RESET");
    arm();
    EXPECT("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA!", "ACK STOP");  /* dong qua dai */
    EXPECT_STATE("EMERGENCY_STOP");
}
static void c_disarm_can_reset(void)
{
    EXPECT("STOP", "ACK STOP");
    EXPECT("DISARM", "ERR NEED_RESET");
    CHECK(!has("ACK DISARM"), "DISARM khi ESTOP van ACK");
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT("RESET", "ACK RESET");
    cmd("PING");
    EXPECT("ARM", "ACK ARM");
    to_failsafe();
    EXPECT("DISARM", "ERR NEED_RESET");
    EXPECT_STATE("FAILSAFE");
}
static void c_reset(void)
{
    EXPECT("RESET", "ERR NOTHING_TO_RESET");
    arm();
    EXPECT("RESET", "ERR NOTHING_TO_RESET");
    EXPECT_STATE("ARMED");
    EXPECT("STOP", "ACK STOP");
    EXPECT("ARM", "ERR NOT_DISARMED");
    EXPECT("RESET", "ACK RESET");
    EXPECT_STATE("DISARMED");
}

/* ================= muc 4: lenh ================= */
static void c_hoa_thuong_ket_thuc(void)
{
    arm();
    EXPECT("throttle 12", "ACK THROTTLE");
    tx_clear(); send_raw("ThRoTtLe 13\r"); flush_rx();
    CHECK(strcmp(tx, "ACK THROTTLE\r\n") == 0, "ket thuc bang CR: '%s'", tx);
    tx_clear(); send_raw("set m2 4\r\n"); flush_rx(); run(2);
    CHECK(strcmp(tx, "ACK SET\r\n") == 0, "CRLF chi 1 tra loi: '%s'", tx);
    EXPECT_SET(13, 4, 13, 13);
    cmd("");
    CHECK(tx[0] == 0, "dong rong tra loi '%s'", tx);
}
static void c_do_dai_dong(void)
{
    char line[100];
    snprintf(line, sizeof line, "%-31s", "STATUS");
    EXPECT(line, "STATE=");
    snprintf(line, sizeof line, "%-32s", "STATUS");
    cmd(line);
    CHECK(strcmp(tx, "ERR LINE_DISCARDED\r\n") == 0, "32 ky tu: '%s'", tx);
    memset(line, 'A', 80);
    line[80] = 0;
    cmd(line);
    CHECK(strcmp(tx, "ERR LINE_DISCARDED\r\n") == 0, "80 ky tu: '%s'", tx);
    EXPECT("STATUS", "STATE=");
}
static void c_byte_loi(void)
{
    arm();
    throttle("THROTTLE 10");
    tx_clear();
    send_raw("THROTTLE ");
    push('2', true);
    send("5");
    flush_rx();
    CHECK(strcmp(tx, "ERR LINE_DISCARDED\r\n") == 0, "byte loi giua dong: '%s'", tx);
    tx_clear();
    send_raw("THROTTLE 25");
    push('\n', true);
    flush_rx();
    CHECK(strcmp(tx, "ERR LINE_DISCARDED\r\n") == 0, "byte loi o LF: '%s'", tx);
    EXPECT_SET(10, 10, 10, 10);
    EXPECT("THROTTLE 25", "ACK THROTTLE");
}
static void c_loi_lenh(void)
{
    EXPECT("XYZ", "ERR UNKNOWN_COMMAND");
    EXPECT("SET M1", "ERR UNKNOWN_COMMAND");
    EXPECT("A B C D E", "ERR TOO_MANY_ARGUMENTS");
    EXPECT("THROTTLE 1 2 3 4", "ERR TOO_MANY_ARGUMENTS");
    EXPECT("THROTTLE 10", "ERR NOT_ARMED");
    EXPECT("SET M1 10", "ERR NOT_ARMED");
    EXPECT("UP 5", "ERR NOT_ARMED");
    EXPECT("DOWN 5", "ERR NOT_ARMED");
    arm();
    EXPECT("SET M5 3", "ERR BAD_MOTOR");
    EXPECT("SET M0 3", "ERR BAD_MOTOR");
    EXPECT("SET X1 3", "ERR BAD_MOTOR");
    EXPECT("SET M11 3", "ERR BAD_MOTOR");
    keep(200);
    EXPECT_ALL(1000);
    to_failsafe();
    EXPECT("THROTTLE 10", "ERR NOT_ARMED");
    EXPECT("STOP", "ACK STOP");
    EXPECT("UP 5", "ERR NOT_ARMED");
    EXPECT_ALL(1000);
}
static void c_ping_help(void)
{
    cmd("PING");
    CHECK(tx[0] == 0, "PING tra loi '%s'", tx);
    cmd("HELP");
    static const char *const words[] = { "ARM", "DISARM", "STOP", "RESET", "PING", "STATUS", "THROTTLE" };
    for (int i = 0; i < 7; i++) CHECK(has_word(words[i]), "HELP thieu '%s': '%s'", words[i], tx);
    CHECK(has("ACK HELP"), "HELP thieu dong ACK HELP: '%s'", tx);
}

/* ================= muc 5: STATUS ================= */
static void c_status_dinh_dang(void)
{
    run(1234);
    Status s = status();
    CHECK(s.exact, "dong STATUS sai dinh dang (can ... RXERR=n T=ms\\r\\n): '%s'", tx);
    CHECK(s.t == T, "T=%u, now=%u", s.t, (unsigned)T);
    CHECK(!strcmp(s.state, "DISARMED") && !strcmp(s.rpm, "NA") && s.fs == 0 && s.rxerr == 0, "gia tri dau: '%s'", tx);
    fake_rpm = 1234;
    fake_rxerr = 7;
    s = status();
    CHECK(!strcmp(s.rpm, "1234") && s.rxerr == 7, "RPM/RXERR: '%s'", tx);
    fake_rpm = 0;
    s = status();
    CHECK(!strcmp(s.rpm, "0"), "RPM=0: '%s'", tx);
}
static void c_status_theo_trang_thai(void)
{
    Status s = status();
    CHECK(!strcmp(s.link, "LOST"), "STATUS dau tien: LINK=%s (ban-goc: LOST)", s.link);
    s = status();
    CHECK(!strcmp(s.link, "OK"), "LINK=%s", s.link);
    EXPECT("ARM", "ACK ARM");
    s = status();
    CHECK(!strcmp(s.state, "ARMING_CHECK"), "STATE=%s", s.state);
    keep(2100);
    cmd("SET M3 30");
    keep(1000);
    s = status();
    CHECK(!strcmp(s.state, "ARMED") && s.set[2] == 30 && s.out[2] == 1300 && s.out[0] == 1000, "ARMED: '%s'", tx);
    run(500);
    s = status();
    CHECK(!strcmp(s.state, "FAILSAFE") && !strcmp(s.link, "LOST") && s.fs == 1 && s.out[2] == 1000, "FAILSAFE: '%s'", tx);
    cmd("!");
    s = status();
    CHECK(!strcmp(s.state, "EMERGENCY_STOP"), "STATE=%s", s.state);
}

/* ================= muc 6: hieu chuan ================= */
#if !TEST_CAL
static void c_cal_tat(void)
{
    static const char *const cal[] = {
        "CAL BEGIN M1", "CAL HIGH M1", "CAL LOW", "CAL HIGH CONFIRM", "CAL BEGIN M5", "cal high m2"
    };
    cmd("PING");
    for (int i = 0; i < 6; i++) {
        EXPECT(cal[i], "ERR CAL_DISABLED");
        EXPECT_STATE("DISARMED");
        EXPECT_ALL(1000);
    }
    keep(11000);
    EXPECT_ALL(1000);
    arm();
    throttle("THROTTLE 10");
    for (int i = 0; i < 6; i++) EXPECT(cal[i], "ERR CAL_DISABLED");
    EXPECT_STATE("ARMED");
    EXPECT_ALL(1100);
}
#else
static const char *mcmd(const char *verb, int m)
{
    static char line[32];
    snprintf(line, sizeof line, "CAL %s M%d", verb, m);
    return line;
}
static void cal_begin(int m)
{
    cmd("PING");
    cmd(mcmd("BEGIN", m));
    int warn = line_index("WARN ESC_POWER_MUST_BE_OFF"), ack = line_index("ACK CAL");
    CHECK(warn >= 0 && ack > warn, "CAL BEGIN M%d tra loi '%s'", m, tx);
    EXPECT_STATE("CAL_WAIT");
    EXPECT_ALL(1000);
}
static void cal_high(int m)
{
    cmd(mcmd("HIGH", m));
    CHECK(has("ACK CAL"), "CAL HIGH M%d: '%s'", m, tx);
    EXPECT_STATE("CALIBRATING");
    for (int i = 0; i < 4; i++) {
        CHECK(out[i] == (i == m - 1 ? 2000 : 1000), "kenh M%d = %u khi HIGH M%d", i + 1, out[i], m);
    }
}
static void reboot_locked(void)
{
    keep(10);
    EXPECT(mcmd("BEGIN", 2), "ERR REBOOT_FIRST");
    EXPECT_ALL(1000);
    EXPECT("STOP", "ACK STOP");
    EXPECT("RESET", "ACK RESET");
    cmd("PING");
    EXPECT(mcmd("BEGIN", 3), "ERR REBOOT_FIRST");
    EXPECT(mcmd("HIGH", 3), "ERR CAL_NOT_BEGUN");
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
}
static void c_cal_thanh_cong(void)
{
    int m = case_arg;
    cal_begin(m);
    Status s = status();
    CHECK(!strcmp(s.state, "CAL_WAIT"), "STATE=%s", s.state);
    cal_high(m);
    s = status();
    CHECK(!strcmp(s.state, "CALIBRATING") && s.out[m - 1] == 2000, "STATUS: '%s'", tx);
    keep(3000);
    EXPECT_STATE("CALIBRATING");
    EXPECT("CAL LOW", "ACK CAL");
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
    reboot_locked();
}
static void c_cal_begin_dieu_kien(void)
{
    EXPECT("CAL BEGIN M1", "ERR NOT_READY");
    run(400);
    cmd("PING");
    EXPECT("CAL BEGIN M5", "ERR BAD_MOTOR");
    EXPECT("CAL BEGIN M0", "ERR BAD_MOTOR");
    EXPECT("CAL BEGIN X1", "ERR BAD_MOTOR");
    EXPECT_STATE("DISARMED");
    EXPECT("ARM", "ACK ARM");
    EXPECT("CAL BEGIN M1", "ERR NOT_READY");
    to_failsafe();
    EXPECT("CAL BEGIN M1", "ERR NOT_READY");
    EXPECT("STOP", "ACK STOP");
    EXPECT("CAL BEGIN M1", "ERR NOT_READY");
    EXPECT("RESET", "ACK RESET");
    cal_begin(1);                          /* moi ARMING_CHECK, chua ARMED: van duoc */
    EXPECT("CAL BEGIN M1", "ERR NOT_READY");
    EXPECT_ALL(1000);
}
static void c_cal_sau_armed(void)
{
    arm();
    EXPECT("DISARM", "ACK DISARM");
    reboot_locked();
}
static void c_cal_sai_motor(void)
{
    cal_begin(1);
    EXPECT("CAL HIGH M2", "ERR CAL_NOT_BEGUN");
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
    EXPECT("CAL HIGH M1", "ERR CAL_NOT_BEGUN");
    EXPECT_ALL(1000);
    cal_begin(1);                          /* chua xuat muc cao nen lam lai duoc */
    cal_high(1);
}
static void c_cal_lenh_sai_buoc(void)
{
    cmd("PING");
    EXPECT("CAL HIGH M1", "ERR CAL_NOT_BEGUN");
    EXPECT("CAL LOW", "ERR NOT_CALIBRATING");
    cmd("CAL HIGH CONFIRM");
    CHECK(has("ERR BAD_MOTOR") || has("ERR CAL_NOT_BEGUN"), "lenh cu: '%s'", tx);
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
    cal_begin(2);
    EXPECT("CAL LOW", "ERR NOT_CALIBRATING");
    EXPECT_ALL(1000);
    cmd("CAL HIGH CONFIRM");
    CHECK(has("ERR BAD_MOTOR") || has("ERR CAL_NOT_BEGUN"), "lenh cu o CAL_WAIT: '%s'", tx);
    keep(100);
    EXPECT_ALL(1000);
    CHECK(cal_entries == 0, "CAL HIGH CONFIRM xuat xung");
    EXPECT("DISARM", "ACK DISARM");
    arm();
    EXPECT("CAL HIGH M1", "ERR CAL_NOT_BEGUN");
    EXPECT_STATE("ARMED");
    EXPECT_ALL(1000);
}
static void c_cal_throttle_arm(void)
{
    cal_begin(3);
    EXPECT("THROTTLE 10", "ERR NOT_ARMED");
    EXPECT("ARM", "ERR NOT_DISARMED");
    EXPECT_STATE("CAL_WAIT");
    cal_high(3);
    EXPECT("THROTTLE 10", "ERR NOT_ARMED");
    EXPECT("SET M1 10", "ERR NOT_ARMED");
    EXPECT("ARM", "ERR NOT_DISARMED");
    EXPECT_OUT(1000, 1000, 2000, 1000);
    EXPECT("DISARM", "ACK DISARM");
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
}
static void c_cal_wait_het_han(void)
{
    cal_begin(1);
    uint32_t t0 = T;
    keep(t0 + 9999 - T);
    EXPECT_STATE("CAL_WAIT");
    keep(t0 + 10002 - T);
    EXPECT_STATE("DISARMED");
    EXPECT("CAL HIGH M1", "ERR CAL_NOT_BEGUN");
    EXPECT_ALL(1000);
}
static void c_cal_high_sat_han(void)
{
    cal_begin(1);
    uint32_t t0 = T;
    keep(t0 + 9990 - T);
    cal_high(1);
}
static void c_cal_high_het_han(void)
{
    cal_begin(4);
    keep(5000);
    cal_high(4);
    uint32_t t0 = T;                       /* han 10 s tinh tu HIGH */
    keep(t0 + 9999 - T);
    EXPECT_STATE("CALIBRATING");
    keep(t0 + 10002 - T);
    EXPECT_STATE("DISARMED");
    EXPECT_ALL(1000);
    reboot_locked();
}
/* case_arg: 0 = dang CAL_WAIT, 1 = dang CALIBRATING */
static uint32_t into_cal(void)
{
    cal_begin(2);
    uint32_t t = T;
    if (case_arg) {
        cal_high(2);
        t = T;
    }
    return t;
}
static void c_cal_mat_lenh(void)
{
    into_cal();
    cmd("PING");
    uint32_t t0 = T;
    run_to(t0 + 300);
    EXPECT_STATE(case_arg ? "CALIBRATING" : "CAL_WAIT");
    run(1);
    EXPECT_STATE("FAILSAFE");
    EXPECT_ALL(1000);
    keep(500);
    EXPECT(mcmd("HIGH", 2), "ERR CAL_NOT_BEGUN");
    EXPECT_STATE("FAILSAFE");
    EXPECT_ALL(1000);
}
static void c_cal_mat_lenh_cung_luc_han(void)
{
    uint32_t t0 = into_cal();
    keep(t0 + 9600 - T);
    run_to(t0 + 9698);
    cmd("PING");                           /* lenh cuoi o t0+9699: 301 ms sau = dung t0+10000 */
    run_to(t0 + 10003);
    EXPECT_STATE("FAILSAFE");              /* mat lien ket xet truoc han 10 s */
    EXPECT_ALL(1000);
}
static void c_cal_stop(void)
{
    into_cal();
    tx_clear();
    send_raw("!");
    run(1);
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT_ALL(1000);
    send_raw("\n");
    run(2);
    EXPECT("CAL LOW", "ERR NOT_CALIBRATING");
    EXPECT("DISARM", "ERR NEED_RESET");
    EXPECT("RESET", "ACK RESET");
    cmd("PING");
    EXPECT(mcmd("HIGH", 2), "ERR CAL_NOT_BEGUN");
    if (case_arg) EXPECT(mcmd("BEGIN", 1), "ERR REBOOT_FIRST");
    else cal_begin(1);
    EXPECT("STOP", "ACK STOP");
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT_ALL(1000);
}
#endif

/* ================= lenh ngau nhien, hat giong co dinh ================= */
static uint32_t rng;
static unsigned rnd(unsigned n)
{
    rng = rng * 1664525u + 1013904223u;
    return (rng >> 8) % n;
}
static void c_ngau_nhien(void)
{
    static const char *const words[] = {
        "ARM", "THROTTLE 30", "THROTTLE 5", "SET M1 30", "SET M4 12", "SET M5 3", "UP 30", "DOWN 7", "PING",
        "PING", "PING", "STOP", "!", "x!RESET", "RESET", "DISARM", "STATUS", "CAL HIGH CONFIRM", "CAL LOW",
        "THROTTLE -5", "THROTTLE 99999", "SET M1", "", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
        "THROTTLE 1 2 3 4", "throttle 12\r", "\x80\xff\x01", "RESET\nPING\nARM"
    };
    rng = 12345u + (unsigned)case_arg * 7919u;
    int cal_first = case_arg % 2;
    if (cal_first) {
        /* chua ARMED: thu hieu chuan xen lenh nhieu */
        for (int i = 0; i < 60; i++) {
            char line[32];
            unsigned m = 1 + rnd(4);
            cmd("RESET");
            cmd("PING");
            snprintf(line, sizeof line, "CAL BEGIN M%u", m);
            cmd(line);
            if (rnd(4) == 0) cmd(words[rnd(28)]);
            snprintf(line, sizeof line, "CAL HIGH M%u", rnd(5) == 0 ? 1 + rnd(4) : m);
            cmd(line);
            for (int k = 0, n = (int)rnd(8); k < n; k++) {
                run(rnd(80));
                send(rnd(3) ? "PING" : words[rnd(28)]);
            }
        }
    }
    for (int i = 0; i < 1500; i++) {
        unsigned r = rnd(100);
        if (r < 3) {
            send("RESET"); send("PING"); send("ARM");
            keep(2100 + rnd(300));
        } else if (r < 6) {
            send(rnd(2) ? "CAL BEGIN M1" : "CAL HIGH M1");
        } else if (r < 35) {
            send("PING");
        } else {
            const char *w = words[rnd(28)];
            if (rnd(30) == 0) push('Z', true);
            if (rnd(10) == 0) send_raw(w);   /* dong cut */
            else send(w);
        }
        if (rnd(200) == 0) jump_ms = rnd(400);
        run(rnd(10) == 0 ? rnd(1500) : rnd(10) < 3 ? 120 + rnd(250) : rnd(60));
    }
    CHECK(ms_armed > 1000, "khong du phu ARMED: %ld ms", ms_armed);
#if TEST_CAL
    if (cal_first) CHECK(ms_cal > 0, "khong phu CALIBRATING");
#endif
}

#ifdef REAL_UART
/* ================= muc 3: hang doi UART day + '!' (uart_link.c that) ================= */
static void c_day_hang_doi_cham_than(void)
{
    arm();
    throttle("THROTTLE 30");
    tx_clear();
    uint32_t err0 = uart_link_error_count();
    static const char old[] = "\nRESET\nARM\nTHROTTLE 30\n";
    for (int i = 0; i < 100000 && uart_link_error_count() == err0; i++) {
        push(old[i % (sizeof old - 1)], false);
    }
    CHECK(uart_link_error_count() > err0, "khong lam day duoc hang doi RX");
    push('!', false);
    push('\n', false);
    run(1);
    EXPECT_STATE("EMERGENCY_STOP");
    EXPECT_ALL(1000);
    send_raw("\n");                        /* CR/LF den sau khi hang doi da xa */
    for (int i = 0; i < 40; i++) {
        run(50);
        send("PING");
    }
    run(50);
    EXPECT_STATE("EMERGENCY_STOP");
    CHECK(!has("ACK RESET") && !has("ACK ARM") && !has("ACK THROTTLE"), "lenh cu chay sau '!': '%.120s'", tx);
    EXPECT("RESET", "ACK RESET");
}
static void c_uart_that_x_reset(void)
{
    arm();
    tx_clear();
    send_raw("x!RESET\n");
    for (int i = 0; i < 20; i++) run(1);
    EXPECT_STATE("EMERGENCY_STOP");
    CHECK(has("ACK STOP") && !has("ACK RESET"), "tra loi: '%s'", tx);
}
#endif

static const Case cases[] = {
#ifdef REAL_UART
    {"day_hang_doi_roi_cham_than", c_day_hang_doi_cham_than, 0},
    {"x_cham_than_reset_uart_that", c_uart_that_x_reset, 0},
#else
    {"xung_ga", c_xung_ga, 0},
    {"gioi_han_ga_30", c_gioi_han_ga, 0},
    {"up_down_kep", c_up_down_kep, 0},
    {"ramp_toc_do_5ms", c_ramp_toc_do, 0},
    {"ramp_khong_troi", c_ramp_khong_troi, 0},
    {"ramp_khong_chay_bu", c_ramp_khong_chay_bu, 0},
    {"100_luot_tang_giam", c_100_luot, 0},
    {"khoi_dong", c_khoi_dong, 0},
    {"watchdog_reset", c_watchdog_reset, 1},
    {"arm_cho_2s", c_arm_2s, 0},
    {"arm_can_lien_ket", c_arm_can_lien_ket, 0},
    {"arm_lai_ga_0", c_arm_lai_ga_0, 0},
    {"mat_lenh_300_301", c_mat_lenh_300_301, 0},
    {"ping_o_300ms", c_ping_o_300ms, 0},
    {"ping_o_301ms", c_ping_o_301ms, 0},
    {"lenh_muon_301ms", c_lenh_muon_301, 0},
    {"mat_lenh_luc_arming", c_mat_lenh_arming, 0},
    {"err_khong_giu_lien_ket", c_err_khong_giu_lien_ket, 0},
    {"mot_dong_moi_vong", c_mot_dong_moi_vong, 0},
    {"stop_moi_trang_thai", c_stop_moi_trang_thai, 0},
    {"cham_than_giua_dong", c_cham_than_giua_dong, 0},
    {"x_cham_than_reset", c_x_cham_than_reset, 0},
    {"cham_than_dong_hong", c_cham_than_dong_hong, 0},
    {"disarm_can_reset_khi_estop_failsafe", c_disarm_can_reset, 0},
    {"reset", c_reset, 0},
    {"hoa_thuong_va_ket_thuc_dong", c_hoa_thuong_ket_thuc, 0},
    {"do_dai_dong_31", c_do_dai_dong, 0},
    {"byte_loi_huy_dong", c_byte_loi, 0},
    {"ma_loi_lenh", c_loi_lenh, 0},
    {"ping_help", c_ping_help, 0},
    {"status_dinh_dang", c_status_dinh_dang, 0},
    {"status_theo_trang_thai", c_status_theo_trang_thai, 0},
#if !TEST_CAL
    {"cal_tat", c_cal_tat, 0},
#else
    {"cal_thanh_cong_m1", c_cal_thanh_cong, 1},
    {"cal_thanh_cong_m2", c_cal_thanh_cong, 2},
    {"cal_thanh_cong_m3", c_cal_thanh_cong, 3},
    {"cal_thanh_cong_m4", c_cal_thanh_cong, 4},
    {"cal_begin_dieu_kien", c_cal_begin_dieu_kien, 0},
    {"cal_khoa_sau_armed", c_cal_sau_armed, 0},
    {"cal_sai_motor", c_cal_sai_motor, 0},
    {"cal_lenh_sai_buoc", c_cal_lenh_sai_buoc, 0},
    {"cal_tu_choi_ga_va_arm", c_cal_throttle_arm, 0},
    {"cal_wait_het_han_10s", c_cal_wait_het_han, 0},
    {"cal_high_sat_han", c_cal_high_sat_han, 0},
    {"cal_high_het_han_10s", c_cal_high_het_han, 0},
    {"cal_mat_lenh_wait", c_cal_mat_lenh, 0},
    {"cal_mat_lenh_high", c_cal_mat_lenh, 1},
    {"cal_mat_lenh_cung_luc_han_wait", c_cal_mat_lenh_cung_luc_han, 0},
    {"cal_mat_lenh_cung_luc_han_high", c_cal_mat_lenh_cung_luc_han, 1},
    {"cal_stop_wait", c_cal_stop, 0},
    {"cal_stop_high", c_cal_stop, 1},
#endif
    {"ngau_nhien_seed1", c_ngau_nhien, 1},
    {"ngau_nhien_seed2", c_ngau_nhien, 2},
    {"ngau_nhien_seed3", c_ngau_nhien, 3},
    {"ngau_nhien_seed4", c_ngau_nhien, 4},
    {"ngau_nhien_seed5", c_ngau_nhien, 5},
    {"ngau_nhien_seed6", c_ngau_nhien, 6},
#endif
};

static void CALLBACK fw_fiber(void *p)
{
    (void)p;
    fw_main();
}

int main(int argc, char **argv)
{
    const Case *c = find_case(argc, argv, cases, (int)(sizeof cases / sizeof cases[0]));
    if (c == NULL) {
        return n_fail != 0;
    }
    fake_wd = strcmp(c->name, "watchdog_reset") == 0;
    fib_test = ConvertThreadToFiber(NULL);
    fib_fw = CreateFiber(1 << 20, fw_fiber, NULL);
    check_ramp = strstr(c->name, "ramp") || strstr(c->name, "xung_ga") || strstr(c->name, "ngau_nhien");
    run(2);
    c->fn();
    CHECK(n_viol == 0, "BAT BIEN bi pham %d lan, dau tien: %s", n_viol, viol);
    CHECK(bad_crlf == 0 && tx_last == '\n', "dong tra loi khong ket thuc \\r\\n (%d)", bad_crlf);
    return harness_end();
}
