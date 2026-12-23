#ifndef MOTOR_CONTROL_H
#define MOTOR_CONTROL_H

#include "config.h"
#include <stdbool.h>
#include <stdint.h>

void motor_stop_all(void);
bool motor_set(uint8_t motor, uint32_t percent);
bool motor_set_all(uint32_t percent);
void motor_adjust_all(int32_t delta_percent);
void motor_tick(void);
#if CAL_ENABLED
void motor_calibration_high(uint8_t motor);
#endif
uint16_t motor_output_us(uint8_t motor);
uint32_t motor_target_percent(uint8_t motor);

#endif
