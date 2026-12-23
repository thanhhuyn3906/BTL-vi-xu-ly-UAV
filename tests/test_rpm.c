/* rpm.c that + thanh ghi TIM5 gia (docs/DAC-TA.md muc 1, 7, 8). */
#include "stm32f4xx_hal.h"
#include "harness.h"
#include "rpm.h"

TIM_TypeDef fake_tim5;
GPIO_TypeDef fake_gpioa;
static uint32_t tick, primask, locks;
static GPIO_InitTypeDef gpio_cfg;
static TIM_HandleTypeDef tim_cfg;
static TIM_IC_InitTypeDef ic_cfg;
static uint32_t ic_channel = 99;
/* ngat chen vao giua luc rpm_read */
static int hook_at, hook_armed;
static uint32_t hook_capture, hook_tick;

uint32_t HAL_GetTick(void) { return tick; }
void HAL_GPIO_Init(GPIO_TypeDef *p, GPIO_InitTypeDef *i) { (void)p; gpio_cfg = *i; }
int HAL_TIM_IC_Init(TIM_HandleTypeDef *h) { tim_cfg = *h; return HAL_OK; }
int HAL_TIM_IC_ConfigChannel(TIM_HandleTypeDef *h, TIM_IC_InitTypeDef *ic, uint32_t ch)
{
    (void)h; ic_cfg = *ic; ic_channel = ch; return HAL_OK;
}
void HAL_NVIC_SetPriority(IRQn_Type q, uint32_t a, uint32_t b) { (void)q; (void)a; (void)b; }
void HAL_NVIC_EnableIRQ(IRQn_Type q) { (void)q; }
void Error_Handler(void) { CHECK(0, "Error_Handler"); }

static void pulse(uint32_t capture_us, uint32_t at_ms)
{
    uint32_t keep = tick;
    tick = at_ms;
    fake_tim5.CCR1 = capture_us;
    fake_tim5.SR |= TIM_SR_CC1IF;
    rpm_irq();
    fake_tim5.SR &= ~TIM_SR_CC1IF;
    tick = keep;
}
static void maybe_hook(int where)
{
    if (hook_armed && hook_at == where) {
        hook_armed = 0;
        pulse(hook_capture, hook_tick);
    }
}
uint32_t __get_PRIMASK(void) { maybe_hook(1); return primask; }
void __disable_irq(void) { if (!primask) maybe_hook(2); primask = 1; locks++; }
void __set_PRIMASK(uint32_t v) { primask = v; if (!v) maybe_hook(3); }

static void expect_rpm(uint32_t now, int32_t want)
{
    tick = now;
    int32_t got = rpm_read(now);
    CHECK(got == want, "rpm_read(%u) = %ld, can %ld", (unsigned)now, (long)got, (long)want);
}
static void two_pulses(void)
{
    pulse(1000000, 1000);
    pulse(1010000, 1010);
}

static void c_chua_co_xung(void)
{
    expect_rpm(0, -1);
    expect_rpm(100000, -1);
    rpm_irq();                              /* khong co co CC1IF thi bo qua */
    expect_rpm(100001, -1);
}
static void c_cau_hinh(void)
{
    CHECK(gpio_cfg.Pin == GPIO_PIN_0 && gpio_cfg.Pull == GPIO_PULLUP && gpio_cfg.Alternate == GPIO_AF2_TIM5,
          "PA0 keo len, AF TIM5");
    CHECK(ic_cfg.ICPolarity == TIM_ICPOLARITY_RISING && ic_channel == TIM_CHANNEL_1, "suon len, CH1");
    CHECK(tim_cfg.Init.Prescaler == 83 && tim_cfg.Init.Period == 0xFFFFFFFFu, "1 us / tick, 32 bit");
    CHECK((fake_tim5.DIER & TIM_DIER_CC1IE) && (fake_tim5.CCER & TIM_CCER_CC1E) && (fake_tim5.CR1 & TIM_CR1_CEN),
          "chua bat ngat/capture/timer");
}
static void c_toc_do(void)
{
    two_pulses();
    expect_rpm(1010, 6000);
    pulse(1030000, 1030);
    expect_rpm(1030, 3000);
    pulse(1030100, 1030);                   /* xung nhieu 100 us bi bo (ban-goc) */
    expect_rpm(1031, 3000);
}
static void c_ngat_sau_now(void)
{
    two_pulses();
    pulse(1020000, 1021);                   /* vong lap lay now=1020, ngat den o 1021 */
    expect_rpm(1020, 6000);
}
static void c_tick_tran(void)
{
    pulse(1000000, 0xFFFFFFF0u);
    pulse(1010000, 0xFFFFFFFAu);
    expect_rpm(5, 6000);
}
static void c_capture_tran(void)
{
    pulse(0xFFFFF000u, 1000);
    pulse(0xFFFFF000u + 10000u, 1010);
    expect_rpm(1010, 6000);
}
static void c_het_han(void)
{
    two_pulses();
    expect_rpm(1510, 6000);
    expect_rpm(1511, 0);
    expect_rpm(100000, 0);
}
static void c_xung_dau_sau_dung(void)
{
    two_pulses();
    pulse(3000000, 3000);                   /* dung gan 2 s */
    tick = 3000;
    int32_t r = rpm_read(3000);
    CHECK(r == 0, "xung dau sau khi dung ra %ld rpm, can 0", (long)r);
    pulse(3010000, 3010);
    expect_rpm(3010, 6000);
}
static void c_dung_rat_lau(void)
{
    two_pulses();
    pulse(1020000, 5000000);                /* bo dem 32 bit quay vong: hieu gia = 10 ms */
    expect_rpm(5000000, 0);
}
static void c_doc_nhat_quan(void)
{
    two_pulses();
    for (int where = 1; where <= 3; where++) {
        uint32_t ms = 1010 + 10u * (uint32_t)where;
        hook_at = where;
        hook_armed = 1;
        hook_capture = 1010000 + 10000u * (uint32_t)where;
        hook_tick = ms + 1;
        expect_rpm(ms, 6000);
        if (hook_armed) {                   /* diem chen khong duoc dung toi: phat xung sau */
            hook_armed = 0;
            pulse(hook_capture, ms);
        }
    }
    CHECK(locks > 0, "rpm_read khong khoa ngat khi doc bien dung chung");
    CHECK(primask == 0, "PRIMASK khong duoc tra lai 0");
    primask = 1;
    (void)rpm_read(1040);
    CHECK(primask == 1, "goi khi ngat dang tat: rpm_read tu bat ngat lai");
}

static const Case cases[] = {
    {"chua_co_xung", c_chua_co_xung, 0},
    {"cau_hinh_tim5_pa0", c_cau_hinh, 0},
    {"toc_do_va_loc_nhieu", c_toc_do, 0},
    {"ngat_den_sau_now", c_ngat_sau_now, 0},
    {"tick_ms_tran", c_tick_tran, 0},
    {"capture_32bit_tran", c_capture_tran, 0},
    {"het_han_500ms", c_het_han, 0},
    {"xung_dau_sau_khi_dung", c_xung_dau_sau_dung, 0},
    {"dung_rat_lau", c_dung_rat_lau, 0},
    {"doc_nhat_quan_voi_ngat", c_doc_nhat_quan, 0},
};

int main(int argc, char **argv)
{
    const Case *c = find_case(argc, argv, cases, (int)(sizeof cases / sizeof cases[0]));
    if (c == NULL) {
        return n_fail != 0;
    }
    rpm_init();
    c->fn();
    return harness_end();
}
