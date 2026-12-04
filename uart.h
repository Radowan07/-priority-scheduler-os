/*
 * ============================================================================
 *  uart.h  -  Serial port (UART0) driver, written in plain C
 * ============================================================================
 *  The Arduino "Serial" object is C++, so we do not use it. Instead we talk
 *  to the ATmega328P's UART hardware registers directly, and connect it to
 *  the C standard library, so that printf() prints to the Serial Monitor.
 * ============================================================================
 */
#ifndef UART_H
#define UART_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Set up UART0 (pins 0/1, the USB cable) at the given baud rate, 8N1,
 * and make printf() / puts() send their text to it. */
void uart_init(uint32_t baud);

#ifdef __cplusplus
}
#endif

#endif /* UART_H */
