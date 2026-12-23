#include "safety.h"
#include "config.h"
#include <stddef.h>

static SafetyState state;
static uint32_t last_link;
static uint32_t state_since;
static uint32_t failsafe_count;
static bool link_seen;
#if CAL_ENABLED
static bool calibration_locked;
static uint8_t calibration_motor;
#endif

void safety_init(bool watchdog_reset)
{
    state = watchdog_reset ? STATE_FAILSAFE : STATE_DISARMED;
    failsafe_count = watchdog_reset ? 1U : 0U;
    link_seen = false;
    last_link = 0;
    state_since = 0;
#if CAL_ENABLED
    calibration_locked = false;
#endif
}

void safety_feed_link(uint32_t now)
{
    last_link = now;
    link_seen = true;
}

bool safety_link_ok(uint32_t now)
{
    return link_seen && (now - last_link) <= LINK_TIMEOUT_MS;
}

bool safety_arm(uint32_t now)
{
    if (state != STATE_DISARMED || !safety_link_ok(now)) {
        return false;
    }
    state = STATE_ARMING_CHECK;
    state_since = now;
    return true;
}

#if CAL_ENABLED
const char *safety_cal_begin(uint32_t now, uint8_t motor)
{
    if (state != STATE_DISARMED || !safety_link_ok(now)) {
        return "NOT_READY";
    }
    if (calibration_locked) {
        return "REBOOT_FIRST";
    }
    if (motor >= MOTOR_COUNT) {
        return "BAD_MOTOR";
    }
    calibration_motor = motor;
    state = STATE_CAL_WAIT;
    state_since = now;
    return NULL;
}

bool safety_cal_high(uint32_t now, uint8_t motor)
{
    if (state != STATE_CAL_WAIT) {
        return false;
    }
    if (motor != calibration_motor) {
        state = STATE_DISARMED;
        return false;
    }
    state = STATE_CALIBRATING;
    state_since = now;
    calibration_locked = true;
    return true;
}
#endif

void safety_disarm(void)
{
    if (state != STATE_FAILSAFE && state != STATE_ESTOP) {
        state = STATE_DISARMED;
    }
}

void safety_estop(void)
{
    state = STATE_ESTOP;
}

bool safety_reset(void)
{
    if (state != STATE_FAILSAFE && state != STATE_ESTOP) {
        return false;
    }
    state = STATE_DISARMED;
    return true;
}

void safety_update(uint32_t now)
{
    bool active = state == STATE_ARMING_CHECK || state == STATE_ARMED ||
                  state == STATE_CALIBRATING || state == STATE_CAL_WAIT;

    if (active && !safety_link_ok(now)) {
        state = STATE_FAILSAFE;
        failsafe_count++;
        return;
    }
    if (state == STATE_ARMING_CHECK && now - state_since >= ARMING_CHECK_MS) {
        state = STATE_ARMED;
#if CAL_ENABLED
        calibration_locked = true;
#endif
    }
    if ((state == STATE_CAL_WAIT && now - state_since >= CAL_WAIT_TIMEOUT_MS) ||
        (state == STATE_CALIBRATING && now - state_since >= CAL_HIGH_TIMEOUT_MS)) {
        state = STATE_DISARMED;
    }
}

SafetyState safety_state(void)
{
    return state;
}

const char *safety_state_name(void)
{
    static const char *const names[] = {
        "DISARMED", "ARMING_CHECK", "ARMED", "CALIBRATING", "FAILSAFE", "EMERGENCY_STOP",
        "CAL_WAIT"
    };
    return names[state];
}

uint32_t safety_failsafe_count(void)
{
    return failsafe_count;
}
