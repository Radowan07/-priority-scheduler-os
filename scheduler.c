/*
 * ============================================================================
 *  Priority-Based Scheduler OS  (CSE-3632 Operating Systems project)
 *  scheduler.c  -  the whole application, written in C
 * ============================================================================
 *  Board  : Arduino Uno (ATmega328P, 2 KB RAM)
 *  RTOS   : Arduino_FreeRTOS library (fixed-priority preemptive scheduling)
 *
 *  Idea:
 *    We run 3 periodic tasks (HIGH, MEDIUM, LOW priority). Each task wakes up
 *    every "period" milliseconds, does some "work" (burns CPU), and goes back
 *    to sleep. A task's LED is ON only while that task is really using the
 *    CPU. Because the scheduler is preemptive, a higher-priority task can
 *    interrupt a lower one at any time. You can SEE this on the LEDs.
 *
 *  C VERSION - STEP 1 (this version): only the skeleton.
 *    - Task config table in config.h.
 *    - UART driver in uart.c (printf goes to the Serial Monitor).
 *    - sched_setup() tests the LEDs and prints the config table.
 *    - No tasks are created yet (that is Step 2).
 * ============================================================================
 */
#include <Arduino.h>          /* pinMode, digitalWrite, millis (C functions) */
#include <avr/pgmspace.h>     /* PSTR: keep text in flash, not in RAM        */
#include <stdio.h>            /* printf_P                                    */
#include <Arduino_FreeRTOS.h>

#include "config.h"
#include "uart.h"
#include "scheduler.h"

/* ----------------------------------------------------------------------------
 *  A NOTE ON printf_P AND PSTR
 *  The Uno has only 2 KB of RAM. Normal strings ("...") are copied into RAM
 *  at start-up. PSTR("...") keeps a string in FLASH memory (32 KB) instead,
 *  and printf_P() reads its format string from flash. This saves RAM.
 * ------------------------------------------------------------------------- */

/* ----------------------------------------------------------------------------
 *  HELPER: wait some milliseconds with a busy loop.
 *  We must NOT use delay() before the scheduler starts: the Arduino_FreeRTOS
 *  library replaces delay() with vTaskDelay(), which hangs if the scheduler
 *  is not running yet.
 * ------------------------------------------------------------------------- */
static void busy_wait_ms(uint32_t ms)
{
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    /* wait */
  }
}

/* ----------------------------------------------------------------------------
 *  HELPER: print the config table (so we can check it in Serial Monitor)
 * ------------------------------------------------------------------------- */
static void print_config_table(void)
{
  uint8_t  i;
  uint32_t u_percent = 0;

  printf_P(PSTR("=== Priority-Based Scheduler OS (C version) ===\n"));
  printf_P(PSTR("Config set: %s\n"), CONFIG_NAME);
  printf_P(PSTR("Tasks: %u\n"), NUM_TASKS);
  printf_P(PSTR("Name  Prio  Period  Work  LED\n"));
  for (i = 0; i < NUM_TASKS; i++) {
    printf_P(PSTR("%-5s %4u  %6u  %4u  %3u\n"),
             TASKS[i].name,
             (unsigned)TASKS[i].priority,
             TASKS[i].periodMs,
             TASKS[i].workMs,
             TASKS[i].ledPin);
  }

  /* Utilization U = sum(work / period). If U > 1.0 the CPU is overloaded
   * and some deadlines MUST be missed. Printed as a percent (integer math). */
  for (i = 0; i < NUM_TASKS; i++) {
    u_percent += (uint32_t)TASKS[i].workMs * 100UL / TASKS[i].periodMs;
  }
  printf_P(PSTR("CPU utilization ~%lu%%\n"), u_percent);
  if (u_percent > 100) {
    printf_P(PSTR("WARNING: U > 100%% -> CPU overloaded, deadline misses expected!\n"));
  }
}

/* ----------------------------------------------------------------------------
 *  sched_setup(): called once from setup()
 * ------------------------------------------------------------------------- */
void sched_setup(void)
{
  uint8_t i;

  uart_init(SERIAL_BAUD);

  /* Set every LED pin from the table as OUTPUT and do a quick LED test:
   * each LED turns on for 300 ms, one after another. */
  for (i = 0; i < NUM_TASKS; i++) {
    pinMode(TASKS[i].ledPin, OUTPUT);
    digitalWrite(TASKS[i].ledPin, HIGH);
    busy_wait_ms(300);
    digitalWrite(TASKS[i].ledPin, LOW);
  }

  print_config_table();

  /* TODO (Step 2): create one FreeRTOS task per row of TASKS[]. */
  printf_P(PSTR("(C version, step 1: tasks are not created yet)\n"));
}

/* ----------------------------------------------------------------------------
 *  sched_idle(): called again and again from loop() (inside the Idle task)
 * ------------------------------------------------------------------------- */
void sched_idle(void)
{
  /* Nothing yet. */
}
