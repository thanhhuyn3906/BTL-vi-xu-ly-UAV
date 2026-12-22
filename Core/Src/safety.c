#include "safety.h"
#include "config.h"

static SafetyState state;
static uint32_t last_link;
static uint32_t state_since;
static uint32_t failsafe_count;
static bool link_seen;

void safety_init(bool watchdog_reset)
{
    state = watchdog_reset ? STATE_FAILSAFE : STATE_DISARMED;
    failsafe_count = watchdog_reset ? 1U : 0U;
    link_seen = false;
    last_link = 0;
    state_since = 0;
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

bool safety_calibrate(uint32_t now)
{
    if (state != STATE_DISARMED || !safety_link_ok(now)) {
        return false;
    }
    state = STATE_CALIBRATING;
    state_since = now;
    return true;
}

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
                  state == STATE_CALIBRATING;

    if (active && !safety_link_ok(now)) {
        state = STATE_FAILSAFE;
        failsafe_count++;
        return;
    }
    if (state == STATE_ARMING_CHECK && now - state_since >= ARMING_CHECK_MS) {
        state = STATE_ARMED;
    }
    if (state == STATE_CALIBRATING && now - state_since >= CAL_HIGH_TIMEOUT_MS) {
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
        "DISARMED", "ARMING_CHECK", "ARMED", "CALIBRATING", "FAILSAFE", "EMERGENCY_STOP"
    };
    return names[state];
}

uint32_t safety_failsafe_count(void)
{
    return failsafe_count;
}
