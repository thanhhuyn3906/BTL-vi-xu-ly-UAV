#ifndef WATCHDOG_H
#define WATCHDOG_H

#include <stdbool.h>

bool watchdog_caused_reset(void);
void watchdog_start(void);
void watchdog_refresh(void);

#endif
