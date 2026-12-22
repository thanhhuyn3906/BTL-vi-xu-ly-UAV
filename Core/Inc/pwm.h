#ifndef PWM_H
#define PWM_H

#include <stdint.h>

void pwm_init(void);
void pwm_write_us(uint8_t motor, uint16_t pulse_us);

#endif
