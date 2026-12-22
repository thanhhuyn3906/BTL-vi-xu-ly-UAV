#include "pwm.h"
#include "config.h"
#include "main.h"

static TIM_HandleTypeDef htim3;

static const uint32_t channels[MOTOR_COUNT] = {
    TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3, TIM_CHANNEL_4
};

void pwm_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    TIM_OC_InitTypeDef oc = {0};

    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_TIM3_CLK_ENABLE();

    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLDOWN;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = GPIO_AF2_TIM3;
    HAL_GPIO_Init(GPIOC, &gpio);

    htim3.Instance = TIM3;
    htim3.Init.Prescaler = 84U - 1U;
    htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim3.Init.Period = ESC_PWM_PERIOD_US - 1U;
    htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(&htim3) != HAL_OK) {
        Error_Handler();
    }

    oc.OCMode = TIM_OCMODE_PWM1;
    oc.Pulse = ESC_PULSE_STOP_US;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    for (uint8_t i = 0; i < MOTOR_COUNT; i++) {
        if (HAL_TIM_PWM_ConfigChannel(&htim3, &oc, channels[i]) != HAL_OK ||
            HAL_TIM_PWM_Start(&htim3, channels[i]) != HAL_OK) {
            Error_Handler();
        }
    }
}

void pwm_write_us(uint8_t motor, uint16_t pulse_us)
{
    if (motor >= MOTOR_COUNT) {
        return;
    }
    if (pulse_us < ESC_PULSE_STOP_US) {
        pulse_us = ESC_PULSE_STOP_US;
    }
    if (pulse_us > ESC_PULSE_MAX_US) {
        pulse_us = ESC_PULSE_MAX_US;
    }
    __HAL_TIM_SET_COMPARE(&htim3, channels[motor], pulse_us);
}
