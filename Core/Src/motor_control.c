#include "motor_control.h"
#include "config.h"
#include "pwm.h"
#include "ramp.h"

static uint16_t target_us[MOTOR_COUNT] = {
    ESC_PULSE_STOP_US, ESC_PULSE_STOP_US, ESC_PULSE_STOP_US, ESC_PULSE_STOP_US
};
static uint16_t output_us[MOTOR_COUNT] = {
    ESC_PULSE_STOP_US, ESC_PULSE_STOP_US, ESC_PULSE_STOP_US, ESC_PULSE_STOP_US
};

static uint16_t percent_to_us(uint32_t percent)
{
    return (uint16_t)(ESC_PULSE_STOP_US +
                      percent * (ESC_PULSE_MAX_US - ESC_PULSE_STOP_US) / 100U);
}

void motor_stop_all(void)
{
    for (uint8_t i = 0; i < MOTOR_COUNT; i++) {
        target_us[i] = ESC_PULSE_STOP_US;
        output_us[i] = ESC_PULSE_STOP_US;
        pwm_write_us(i, ESC_PULSE_STOP_US);
    }
}

bool motor_set(uint8_t motor, uint32_t percent)
{
    if (motor >= MOTOR_COUNT || percent > THROTTLE_LIMIT_PCT) {
        return false;
    }
    target_us[motor] = percent_to_us(percent);
    return true;
}

bool motor_set_all(uint32_t percent)
{
    if (percent > THROTTLE_LIMIT_PCT) {
        return false;
    }
    for (uint8_t i = 0; i < MOTOR_COUNT; i++) {
        target_us[i] = percent_to_us(percent);
    }
    return true;
}

void motor_adjust_all(int32_t delta_percent)
{
    for (uint8_t i = 0; i < MOTOR_COUNT; i++) {
        int32_t value = (int32_t)motor_target_percent(i) + delta_percent;
        if (value < 0) {
            value = 0;
        }
        if (value > (int32_t)THROTTLE_LIMIT_PCT) {
            value = (int32_t)THROTTLE_LIMIT_PCT;
        }
        target_us[i] = percent_to_us((uint32_t)value);
    }
}

void motor_tick(void)
{
    for (uint8_t i = 0; i < MOTOR_COUNT; i++) {
        output_us[i] = ramp_step(output_us[i], target_us[i],
                                 RAMP_UP_US_PER_TICK, RAMP_DOWN_US_PER_TICK);
        pwm_write_us(i, output_us[i]);
    }
}

void motor_calibration_output(bool high)
{
    for (uint8_t i = 0; i < MOTOR_COUNT; i++) {
        output_us[i] = high ? ESC_PULSE_MAX_US : ESC_PULSE_STOP_US;
        pwm_write_us(i, output_us[i]);
    }
}

uint16_t motor_output_us(uint8_t motor)
{
    return motor < MOTOR_COUNT ? output_us[motor] : ESC_PULSE_STOP_US;
}

uint32_t motor_target_percent(uint8_t motor)
{
    if (motor >= MOTOR_COUNT) {
        return 0;
    }
    return (uint32_t)(target_us[motor] - ESC_PULSE_STOP_US) * 100U /
           (ESC_PULSE_MAX_US - ESC_PULSE_STOP_US);
}
