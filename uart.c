/*
 * ============================================================================
 *  uart.c  -  Serial port (UART0) driver, written in plain C
 * ============================================================================
 *  How it works:
 *    - UBRR0     : baud-rate register (how fast bits are sent)
 *    - UCSR0A/B/C: control and status registers
 *    - UDR0      : data register. Writing a byte here sends it.
 *    - UDRE0 bit : "data register empty", set when UDR0 can take a new byte.
 *  uart_putchar() waits until UDRE0 is set, then writes the byte to UDR0.
 *  (This is called "polling": simple, and needs no interrupt.)
 *
 *  avr-libc lets us connect our own putchar function to stdout, so all
 *  normal C functions (printf, puts, putchar) print through this UART.
 * ============================================================================
 */
#include <avr/io.h>
#include <stdio.h>
#include "uart.h"

/* Send one character. Called by printf() for every character it prints. */
static int uart_putchar(char c, FILE *stream)
{
  if (c == '\n') {
    uart_putchar('\r', stream);          /* send "\r\n" for a new line */
  }
  while (!(UCSR0A & _BV(UDRE0))) {
    /* wait until the UART can take the next byte */
  }
  UDR0 = (uint8_t)c;                     /* send the byte */
  return 0;
}

/* A C stdio "stream" that writes through uart_putchar(). */
static FILE uart_stream = FDEV_SETUP_STREAM(uart_putchar, NULL, _FDEV_SETUP_WRITE);

void uart_init(uint32_t baud)
{
  /* Double-speed mode (U2X0) gives a more exact 115200 baud at 16 MHz.
   * Formula: UBRR = F_CPU / (8 * baud) - 1, rounded to nearest. */
  uint16_t ubrr = (uint16_t)((F_CPU / 4UL / baud - 1UL) / 2UL);

  UCSR0A = _BV(U2X0);                    /* double speed                 */
  UBRR0H = (uint8_t)(ubrr >> 8);         /* baud rate (high byte)        */
  UBRR0L = (uint8_t)(ubrr & 0xFF);       /* baud rate (low byte)         */
  UCSR0B = _BV(TXEN0);                   /* turn on the transmitter      */
  UCSR0C = _BV(UCSZ01) | _BV(UCSZ00);    /* 8 data bits, no parity, 1 stop */

  stdout = &uart_stream;                 /* printf() now goes to the UART */
}
