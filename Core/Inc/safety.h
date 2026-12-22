#ifndef SAFETY_H
#define SAFETY_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    STATE_DISARMED,
    STATE_ARMING_CHECK,
    STATE_ARMED,
    STATE_CALIBRATING,
    STATE_FAILSAFE,
    STATE_ESTOP
} SafetyState;

void safety_init(bool watchdog_reset);
void safety_feed_link(uint32_t now);
bool safety_link_ok(uint32_t now);
bool safety_arm(uint32_t now);
bool safety_calibrate(uint32_t now);
void safety_disarm(void);
void safety_estop(void);
bool safety_reset(void);
void safety_update(uint32_t now);
SafetyState safety_state(void);
const char *safety_state_name(void);
uint32_t safety_failsafe_count(void);

#endif
