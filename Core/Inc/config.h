#ifndef CONFIG_H
#define CONFIG_H

#define MOTOR_COUNT            4U

#define ESC_PWM_PERIOD_US      20000U
#define ESC_PULSE_STOP_US      1000U
#define ESC_PULSE_MAX_US       2000U

#define THROTTLE_LIMIT_PCT     30U

#define CONTROL_PERIOD_MS      5U
#define RAMP_UP_US_PER_TICK    2U
#define RAMP_DOWN_US_PER_TICK  4U

#define LINK_TIMEOUT_MS        300U
#define ARMING_CHECK_MS        2000U
#define CAL_WAIT_TIMEOUT_MS    10000U
#define CAL_HIGH_TIMEOUT_MS    10000U
#ifndef CAL_ENABLED
#define CAL_ENABLED            0U
#endif

#define IWDG_RELOAD            199U

#define UART_BAUD              115200U
#define UART_RX_SIZE           256U
#define UART_TX_SIZE           1024U
#define CMD_LINE_SIZE          32U

#define RPM_PULSES_PER_REV     1U
#define RPM_TIMEOUT_MS         500U
#define RPM_MIN_PERIOD_US      500U

#endif
