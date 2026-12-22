#ifndef RPM_H
#define RPM_H

#include <stdint.h>

void rpm_init(void);
int32_t rpm_read(uint32_t now);
void rpm_irq(void);

#endif
