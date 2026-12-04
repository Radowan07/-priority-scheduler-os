/*
 * ============================================================================
 *  config.h  -  ALL task parameters live here (and nowhere else)
 * ============================================================================
 *  To run a different task set, change only this file:
 *    - pick a set with CONFIG_SET, or
 *    - edit / add a table below.
 *  The scheduler code (scheduler.c) reads everything from TASKS[], so it
 *  does not need to change.
 *
 *  Note: this header DEFINES the TASKS[] table, so include it in only ONE
 *  .c file (scheduler.c).
 * ============================================================================
 */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>
#include <Arduino_FreeRTOS.h>

/* ---------------------------------------------------------------------------
 *  1. GLOBAL SETTINGS
 * ------------------------------------------------------------------------- */
#define SERIAL_BAUD       115200UL  /* Serial Monitor speed                  */
#define TASK_STACK_SIZE   224       /* stack per task, in BYTES on AVR.      */
                                    /* Small, because the Uno has 2 KB RAM.  */
#define SUMMARY_EVERY_MS  10000UL   /* print the summary table every N ms    */

/* Which task set to run:   1 = NORMAL   (U ~77%, all deadlines met)
 *                          2 = OVERLOAD (U ~110%, LOW starves and misses) */
#define CONFIG_SET        1

/* ---------------------------------------------------------------------------
 *  2. ONE ROW OF THE CONFIG TABLE
 * ---------------------------------------------------------------------------
 *  name      : short label used in Serial logs (max 5 characters looks best)
 *  priority  : FreeRTOS priority. BIGGER number = MORE important.
 *              (0 is the Idle task, so use 1..3. On the Uno the library
 *               allows priorities 0..3.)
 *  periodMs  : how often the task is released (ms). Deadline = period.
 *  workMs    : how long the task burns CPU each time it runs (ms).
 *  ledPin    : LED that is ON while the task is using the CPU.
 *
 *  Note: the FreeRTOS tick on the Uno is about 16 ms (watchdog timer), so
 *  periods are rounded to whole ticks. Use periods much bigger than 16 ms.
 * ------------------------------------------------------------------------- */
typedef struct {
  const char  *name;
  UBaseType_t  priority;
  uint16_t     periodMs;
  uint16_t     workMs;
  uint8_t      ledPin;
} TaskConfig;

/* ---------------------------------------------------------------------------
 *  3. TASK CONFIG TABLES
 * ------------------------------------------------------------------------- */
#if CONFIG_SET == 1
/* ---- SET 1: NORMAL ----
 *  U = 200/1000 + 400/1500 + 900/3000 = 0.20 + 0.27 + 0.30 = 0.77
 *  The CPU has spare time, every task meets its deadline. */
#define CONFIG_NAME "NORMAL"
static const TaskConfig TASKS[] = {
  /*  name    priority  periodMs  workMs  ledPin */
  { "HIGH",   3,        1000,     200,    8  },   /* red LED    */
  { "MED",    2,        1500,     400,    9  },   /* yellow LED */
  { "LOW",    1,        3000,     900,    10 },   /* green LED  */
};

#elif CONFIG_SET == 2
/* ---- SET 2: OVERLOAD DEMO ----
 *  U = 450/1000 + 900/2000 + 600/3000 = 0.45 + 0.45 + 0.20 = 1.10  (> 1!)
 *  HIGH + MED alone use 90% of the CPU. LOW gets only the ~10% left, but
 *  needs 20%. Result:
 *    - HIGH and MED still meet their deadlines (priority protects them).
 *      MED worst case: 900 + 2 x 450 (two HIGH jobs) = 1800 ms < 2000 ms.
 *    - LOW is STARVED: it misses every deadline, its waiting jobs (Pend)
 *      keep growing, and its response time keeps getting longer.
 *    - The Idle task never runs (CPU is 100% busy). */
#define CONFIG_NAME "OVERLOAD"
static const TaskConfig TASKS[] = {
  /*  name    priority  periodMs  workMs  ledPin */
  { "HIGH",   3,        1000,     450,    8  },   /* red LED    */
  { "MED",    2,        2000,     900,    9  },   /* yellow LED */
  { "LOW",    1,        3000,     600,    10 },   /* green LED  */
};

#else
#error "CONFIG_SET must be 1 or 2"
#endif

/* Number of tasks, calculated automatically from the table size. */
#define NUM_TASKS ((uint8_t)(sizeof(TASKS) / sizeof(TASKS[0])))

#endif /* CONFIG_H */
