/* uart_link.c that + thanh ghi USART1 gia (docs/DAC-TA.md muc 1, 3, 7). */
#include "stm32f4xx_hal.h"
#include "harness.h"
#include "uart_link.h"

USART_TypeDef fake_usart1;
GPIO_TypeDef fake_gpioa;
static uint32_t primask;
static GPIO_InitTypeDef gpio_cfg;
static UART_InitTypeDef uart_cfg;
void HAL_GPIO_Init(GPIO_TypeDef *p, GPIO_InitTypeDef *i) { (void)p; gpio_cfg = *i; }
int HAL_UART_Init(UART_HandleTypeDef *h) { uart_cfg = h->Init; return HAL_OK; }
void HAL_NVIC_SetPriority(IRQn_Type q, uint32_t a, uint32_t b) { (void)q; (void)a; (void)b; }
void HAL_NVIC_EnableIRQ(IRQn_Type q) { (void)q; }
uint32_t HAL_GetTick(void) { return 0; }
void Error_Handler(void) { CHECK(0, "Error_Handler"); }
uint32_t __get_PRIMASK(void) { return primask; }
void __disable_irq(void) { primask = 1; }
void __set_PRIMASK(uint32_t v) { primask = v; }

static void isr(uint32_t sr, char value)
{
    fake_usart1.SR = sr;
    fake_usart1.DR = (uint8_t)value;
    uart_link_irq();
    fake_usart1.SR = 0;
}
static void rx(char c) { isr(USART_SR_RXNE, c); }
static void rx_bad(char c, uint32_t flag) { isr(USART_SR_RXNE | flag, c); }
/* doc 1 byte, kiem ky tu va co loi */
static void expect(char want, int want_err)
{
    char c = 0;
    bool e = false;
    bool got = uart_link_read(&c, &e);
    CHECK(got && c == want && (want_err < 0 || e == want_err), "can '%c' loi=%d, co %d '%c' loi=%d",
          want >= 32 ? want : '.', want_err, got, c >= 32 ? c : '.', e);
}
static void expect_empty(void)
{
    char c;
    bool e;
    CHECK(!uart_link_read(&c, &e), "hang doi phai rong");
}
/* bom 'fill' toi khi bat dau mat byte; tra ve so byte con trong hang doi */
static int fill_until_full(const char *pattern)
{
    uint32_t err = uart_link_error_count();
    int n = 0, len = (int)strlen(pattern);
    while (uart_link_error_count() == err && n < 100000) {
        rx(pattern[n % len]);
        n++;
    }
    CHECK(n > 1 && n < 100000, "khong lam day duoc hang doi");
    return n - 1;
}

static void c_cau_hinh(void)
{
    CHECK(uart_cfg.BaudRate == 115200 && uart_cfg.WordLength == UART_WORDLENGTH_8B &&
          uart_cfg.StopBits == UART_STOPBITS_1 && uart_cfg.Parity == UART_PARITY_NONE &&
          uart_cfg.Mode == UART_MODE_TX_RX, "can 115200 8N1 TX+RX");
    CHECK(gpio_cfg.Pin == (GPIO_PIN_9 | GPIO_PIN_10) && gpio_cfg.Alternate == GPIO_AF7_USART1, "PA9/PA10 AF7");
    CHECK(fake_usart1.CR1 & USART_CR1_RXNEIE, "chua bat ngat nhan");
}
static void c_byte_tot(void)
{
    expect_empty();
    rx('P'); rx('!'); rx('\n');
    expect('P', 0); expect('!', 0); expect('\n', 0);
    expect_empty();
    CHECK(uart_link_error_count() == 0, "dem loi = %u", (unsigned)uart_link_error_count());
}
static void framing(uint32_t flag)
{
    rx('A'); rx('B'); rx_bad('C', flag); rx('D');
    expect('A', 0); expect('B', 0); expect('C', 1); expect('D', 0);
    CHECK(uart_link_error_count() == 1, "dem loi = %u", (unsigned)uart_link_error_count());
}
static void c_loi_khung(void) { framing(USART_SR_FE); }
static void c_loi_nhieu(void) { framing(USART_SR_NE); }
static void c_tran_ore(void)
{
    /* ORE: DR con byte cu, byte den SAU bi mat -> co o byte nay hoac byte ke */
    rx('A'); rx_bad('B', USART_SR_ORE); rx('C'); rx('D');
    expect('A', 0);
    char c;
    bool e1 = false, e2 = false;
    uart_link_read(&c, &e1);
    CHECK(c == 'B', "mat byte B");
    uart_link_read(&c, &e2);
    CHECK(c == 'C' && (e1 || e2), "ORE khong gan co vao B hoac C (%d,%d)", e1, e2);
    expect('D', 0);
    CHECK(uart_link_error_count() == 1, "dem loi = %u", (unsigned)uart_link_error_count());
}
static void c_tran_ore_o_xuong_dong(void)
{
    /* byte mat nam SAU '\n' nen dong KE phai bi hong */
    rx_bad('\n', USART_SR_ORE); rx('T'); rx('x');
    expect('\n', -1); expect('T', 1); expect('x', 0);
}
static void c_ore_khong_rxne(void)
{
    rx('A');
    isr(USART_SR_ORE, 'z');
    rx('B'); rx('C');
    char c;
    bool e = false, any = false;
    int n = 0;
    while (n < 5 && uart_link_read(&c, &e)) {
        if (c == 'A') CHECK(!e, "co loi gan nham len byte truoc");
        if (c != 'C') any |= e;
        n++;
    }
    CHECK(any && uart_link_error_count() >= 1, "ORE don khong gan co");
}
static void c_hang_doi_day(void)
{
    int n = fill_until_full("a");           /* byte cuoi bi mat */
    expect('a', 0);
    rx('c');                                /* byte ke duoc luu phai mang co loi */
    int bad = 0;
    for (int i = 1; i < n; i++) {
        char c;
        bool e;
        bad += !uart_link_read(&c, &e) || c != 'a' || e;
    }
    CHECK(bad == 0, "%d byte truoc cho mat bi gan co/mat", bad);
    expect('c', 1);
    expect_empty();
}
static void c_day_roi_cham_than(void)
{
    fill_until_full("\nRESET\nARM\n");
    rx('!');
    char c = 0;
    bool e;
    CHECK(uart_link_read(&c, &e) && c == '!', "byte dau phai la '!', co '%c'", c >= 32 ? c : '.');
    expect_empty();                         /* du lieu cu da xa sach */
    rx('x'); rx('\n');
    expect('x', -1); expect('\n', -1);      /* '!' chi tra 1 lan */
    expect_empty();
}
static void c_cham_than_khi_chua_day(void)
{
    rx('a'); rx('!'); rx('b');
    expect('a', 0); expect('!', 0); expect('b', 0);
    expect_empty();
}
static void c_gui(void)
{
    static const char msg[] = "ACK STOP\r\nERR NOT_ARMED\r\n";
    char sent[128];
    int n = 0;
    uart_link_write(msg);
    CHECK(fake_usart1.CR1 & USART_CR1_TXEIE, "chua bat ngat TXE");
    while ((fake_usart1.CR1 & USART_CR1_TXEIE) && n < 100) {
        fake_usart1.SR = USART_SR_TXE;
        uart_link_irq();
        if (fake_usart1.CR1 & USART_CR1_TXEIE) sent[n++] = (char)fake_usart1.DR;
    }
    sent[n] = 0;
    CHECK(strcmp(sent, msg) == 0, "gui ra '%s'", sent);
}
static void c_primask(void)
{
    for (uint32_t m = 0; m <= 1; m++) {
        primask = m;
        char c;
        bool e;
        rx('a');
        uart_link_read(&c, &e);
        uart_link_write("x");
        uart_link_read(&c, &e);
        (void)uart_link_error_count();
        CHECK(primask == m, "PRIMASK %u bi doi thanh %u", (unsigned)m, (unsigned)primask);
    }
}

static const Case cases[] = {
    {"cau_hinh_115200_pa9_pa10", c_cau_hinh, 0},
    {"byte_tot", c_byte_tot, 0},
    {"loi_khung_dung_byte", c_loi_khung, 0},
    {"loi_nhieu_dung_byte", c_loi_nhieu, 0},
    {"tran_ore", c_tran_ore, 0},
    {"tran_ore_o_xuong_dong", c_tran_ore_o_xuong_dong, 0},
    {"ore_khong_rxne", c_ore_khong_rxne, 0},
    {"hang_doi_day", c_hang_doi_day, 0},
    {"day_roi_cham_than_xa_sach", c_day_roi_cham_than, 0},
    {"cham_than_khi_chua_day", c_cham_than_khi_chua_day, 0},
    {"gui_dung_thu_tu", c_gui, 0},
    {"khong_doi_primask", c_primask, 0},
};

int main(int argc, char **argv)
{
    const Case *c = find_case(argc, argv, cases, (int)(sizeof cases / sizeof cases[0]));
    if (c == NULL) {
        return n_fail != 0;
    }
    uart_link_init();
    c->fn();
    return harness_end();
}
