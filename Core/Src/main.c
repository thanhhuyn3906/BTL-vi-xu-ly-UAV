#include "main.h"
#include "command.h"
#include "config.h"
#include "motor_control.h"
#include "pwm.h"
#include "rpm.h"
#include "safety.h"
#include "uart_link.h"
#include "watchdog.h"

static void clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = 8;
    osc.PLL.PLLN = 336;
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLQ = 7;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        Error_Handler();
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV4;
    clk.APB2CLKDivider = RCC_HCLK_DIV2;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5) != HAL_OK) {
        Error_Handler();
    }
}

int main(void)
{
    HAL_Init();
    clock_init();

    bool watchdog_reset = watchdog_caused_reset();

    pwm_init();
    safety_init(watchdog_reset);
    motor_stop_all();
    command_init();
    uart_link_init();
    rpm_init();

    uart_link_write(watchdog_reset ? "BOOT UAV4 WATCHDOG_RESET\r\n" : "BOOT UAV4\r\n");
    watchdog_start();

    uint32_t last_tick = HAL_GetTick();

    while (1) {
        uint32_t now = HAL_GetTick();

        SafetyState previous_state = safety_state();
        safety_update(now);
        SafetyState state = safety_state();
        if (state != previous_state && state != STATE_ARMED) {
            motor_stop_all();
        }
        command_poll(now);

        uint32_t elapsed = now - last_tick;
        if (elapsed >= CONTROL_PERIOD_MS) {
            last_tick += CONTROL_PERIOD_MS;
            if (elapsed >= 2U * CONTROL_PERIOD_MS) {
                // Bo nhip da lo, giu pha cua chu ky.
                last_tick += (elapsed / CONTROL_PERIOD_MS - 1U) * CONTROL_PERIOD_MS;
            }
            if (safety_state() == STATE_ARMED) {
                motor_tick();
            }
        }

        watchdog_refresh();
    }
}

void Error_Handler(void)
{
    __disable_irq();
    while (1) {
    }
}
