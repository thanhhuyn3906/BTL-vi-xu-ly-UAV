#ifndef UART_LINK_H
#define UART_LINK_H

#include <stdbool.h>
#include <stdint.h>

void uart_link_init(void);
bool uart_link_read(char *out, bool *error);
void uart_link_write(const char *text);
uint32_t uart_link_error_count(void);
void uart_link_irq(void);

#endif
