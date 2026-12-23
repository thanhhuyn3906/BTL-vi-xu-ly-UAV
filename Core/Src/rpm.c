#include "rpm.h"
#include "config.h"
#include "main.h"
#include <stdbool.h>

static TIM_HandleTypeDef htim5;
static volatile uint32_t period_us;
static volatile uint32_t last_capture;
static volatile uint32_t last_pulse_ms;
static volatile bool pulse_seen;

void rpm_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    TIM_IC_InitTypeDef ic = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM5_CLK_ENABLE();

    gpio.Pin = GPIO_PIN_0;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = GPIO_AF2_TIM5;
    HAL_GPIO_Init(GPIOA, &gpio);

    htim5.Instance = TIM5;
    htim5.Init.Prescaler = 84U - 1U;
    htim5.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim5.Init.Period = 0xFFFFFFFFU;
    if (HAL_TIM_IC_Init(&htim5) != HAL_OK) {
        Error_Handler();
    }

    ic.ICPolarity = TIM_ICPOLARITY_RISING;
    ic.ICSelection = TIM_ICSELECTION_DIRECTTI;
    ic.ICPrescaler = TIM_ICPSC_DIV1;
    ic.ICFilter = 8;
    if (HAL_TIM_IC_ConfigChannel(&htim5, &ic, TIM_CHANNEL_1) != HAL_OK) {
        Error_Handler();
    }

    TIM5->DIER |= TIM_DIER_CC1IE;
    TIM5->CCER |= TIM_CCER_CC1E;
    TIM5->CR1 |= TIM_CR1_CEN;
    HAL_NVIC_SetPriority(TIM5_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(TIM5_IRQn);
}

void rpm_irq(void)
{
    if (!(TIM5->SR & TIM_SR_CC1IF)) {
        return;
    }
    uint32_t capture = TIM5->CCR1;
    uint32_t delta = capture - last_capture;
    uint32_t now = HAL_GetTick();
    bool consecutive = pulse_seen && now - last_pulse_ms <= RPM_TIMEOUT_MS;

    if (consecutive && delta < RPM_MIN_PERIOD_US) {
        return;
    }
    period_us = consecutive ? delta : 0U;
    last_capture = capture;
    last_pulse_ms = now;
    pulse_seen = true;
}

int32_t rpm_read(uint32_t now)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    bool seen = pulse_seen;
    uint32_t period = period_us;
    uint32_t last_pulse = last_pulse_ms;
    __set_PRIMASK(primask);

    if (!seen) {
        return -1;
    }
    // Canh moi co the den sau khi vong lap lay now, trong cung mot vong.
    if (period == 0U || ((now - last_pulse) > RPM_TIMEOUT_MS &&
                         (last_pulse - now) > RPM_TIMEOUT_MS)) {
        return 0;
    }
    return (int32_t)(60000000U / period / RPM_PULSES_PER_REV);
}
