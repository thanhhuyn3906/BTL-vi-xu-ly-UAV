#ifndef COMMAND_H
#define COMMAND_H

#include <stdbool.h>
#include <stdint.h>

void command_init(void);
void command_poll(uint32_t now);
#endif
