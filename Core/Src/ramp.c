#include "ramp.h"

uint16_t ramp_step(uint16_t current, uint16_t target, uint16_t up, uint16_t down)
{
    if (current < target) {
        return (target - current > up) ? (uint16_t)(current + up) : target;
    }
    return (current - target > down) ? (uint16_t)(current - down) : target;
}
