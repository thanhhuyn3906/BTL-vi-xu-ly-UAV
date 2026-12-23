#ifndef SAFETY_H
#define SAFETY_H

#include "config.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    STATE_DISARMED,
    STATE_ARMING_CHECK,
    STATE_ARMED,
    STATE_CALIBRATING,
    STATE_FAILSAFE,
    STATE_ESTOP,
    STATE_CAL_WAIT
} SafetyState;

void safety_init(bool watchdog_reset);
void safety_feed_link(uint32_t now);
bool safety_link_ok(uint32_t now);
bool safety_arm(uint32_t now);
#if CAL_ENABLED
const char *safety_cal_begin(uint32_t now, uint8_t motor);
bool safety_cal_high(uint32_t now, uint8_t motor);
#endif
void safety_disarm(void);
void safety_estop(void);
bool safety_reset(void);
void safety_update(uint32_t now);
SafetyState safety_state(void);
const char *safety_state_name(void);
uint32_t safety_failsafe_count(void);

#endif
