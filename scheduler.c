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
 *  C VERSION - STEP 2 (this version):
 *    - One FreeRTOS task per row of the config table (config.h).
 *    - Each task is periodic (vTaskDelayUntil) and burns CPU (busy loop).
 *    - Exactly one LED is ON = the task that is running right now.
 *    - Serial log of every scheduling event:
 *        released  : the job became ready (its release time arrived)
 *        started   : the job got the CPU for the first time
 *        preempted : a higher-priority task took the CPU from this job
 *        resumed   : the job got the CPU back after being preempted
 *        finished  : the job's work is done (+ how many times the task ran)
 * ============================================================================
 */
#include <Arduino.h>          /* pinMode, digitalWrite, millis, delayMicroseconds */
#include <avr/pgmspace.h>     /* PSTR: keep text in flash, not in RAM        */
#include <stdbool.h>          /* bool, true, false                           */
#include <stdint.h>
#include <stdio.h>            /* printf_P                                    */
#include <string.h>
#include <Arduino_FreeRTOS.h>
#include <task.h>

#include "config.h"
#include "uart.h"
#include "scheduler.h"

/* ----------------------------------------------------------------------------
 *  A NOTE ON printf_P AND PSTR
 *  The Uno has only 2 KB of RAM. Normal strings ("...") are copied into RAM
 *  at start-up. PSTR("...") keeps a string in FLASH memory (32 KB) instead,
 *  and printf_P() reads its format string from flash. This saves RAM.
 * ------------------------------------------------------------------------- */

/* ============================================================================
 *  1. SHARED STATE (kept very small to save RAM)
 * ========================================================================= */
#define NO_TASK 0xFF

/* The kinds of scheduling events we log. */
typedef enum {
  EV_RELEASE,
  EV_START,
  EV_PREEMPT,
  EV_RESUME,
  EV_FINISH
} Event;

/* Per-task counters (one entry per row of the config table). */
typedef struct {
  uint16_t releases;   /* how many jobs have been released (and logged) */
  uint16_t runs;       /* how many jobs have finished                    */
} TaskState;

/* Index (row in TASKS[]) of the task that is using the CPU right now,
 * or NO_TASK if no task is working (the CPU is idle). */
static volatile uint8_t running_task = NO_TASK;

/* Tick count when the scheduler starts. All tasks use it as their first
 * release time, so all tasks are released TOGETHER at time 0.
 * (This is the "critical instant": the worst case for low-priority tasks.) */
static TickType_t start_tick = 0;

/* millis() value at start, so log times begin at 0. */
static uint32_t start_ms = 0;

static TaskState    state[NUM_TASKS];
static TaskHandle_t handles[NUM_TASKS];   /* used in Step 3 (free stack) */

/* Last tick value the release checker has looked at.
 * Starts at portMAX_DELAY so that tick 0 is treated as "new". */
static TickType_t last_seen_tick = portMAX_DELAY;

/* ============================================================================
 *  2. SMALL TIME HELPERS
 * ========================================================================= */
/* Period of task i in ticks. */
static TickType_t period_ticks(uint8_t i)
{
  return pdMS_TO_TICKS(TASKS[i].periodMs);
}

/* Tick at which job number n (n = 0, 1, 2, ...) of task i is released. */
static TickType_t release_tick_of(uint8_t i, uint16_t n)
{
  return (TickType_t)(start_tick + (uint32_t)n * period_ticks(i));
}

/* a - b as a signed number. Works even when the tick counter wraps
 * around back to 0 (TickType_t is 16-bit on the Uno). */
static int32_t tick_diff(TickType_t a, TickType_t b)
{
  if (sizeof(TickType_t) == 2) return (int16_t)(a - b);
  return (int32_t)(a - b);
}

/* True if tick "now" is at or after tick "t". */
static bool tick_reached(TickType_t now, TickType_t t)
{
  return tick_diff(now, t) >= 0;
}

/* Wait some milliseconds with a busy loop.
 * We must NOT use delay() before the scheduler starts: the Arduino_FreeRTOS
 * library replaces delay() with vTaskDelay(), which hangs if the scheduler
 * is not running yet. */
static void busy_wait_ms(uint32_t ms)
{
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    /* wait */
  }
}

/* ============================================================================
 *  3. SERIAL LOGGING
 * ============================================================================
 *  Many tasks print, and a higher-priority task can preempt a lower one in
 *  the middle of a line. To keep lines from mixing together, we SUSPEND THE
 *  SCHEDULER while printing one line (vTaskSuspendAll). Then we resume
 *  (xTaskResumeAll), and any task switch that was waiting happens right away.
 *  Note: printing costs a little CPU time for the task that prints.
 * ========================================================================= */

/* One log line, e.g.  "[  1000] LOW   preempted by HIGH"
 *  value = job number for RELEASE/START/FINISH,
 *          index of the preempting task for PREEMPT. */
static void log_event(uint8_t task, Event ev, uint16_t value)
{
  vTaskSuspendAll();                       /* no task switch while printing */
  printf_P(PSTR("[%6lu] %-5s "), millis() - start_ms, TASKS[task].name);
  switch (ev) {
    case EV_RELEASE:
      printf_P(PSTR("released  job %u\n"), value);
      break;
    case EV_START:
      printf_P(PSTR("started   job %u\n"), value);
      break;
    case EV_PREEMPT:
      printf_P(PSTR("preempted by %s\n"), TASKS[value].name);
      break;
    case EV_RESUME:
      printf_P(PSTR("resumed\n"));
      break;
    case EV_FINISH:
      printf_P(PSTR("finished  job %u  runs=%u\n"), value, state[task].runs);
      break;
  }
  xTaskResumeAll();                        /* allow task switches again */
}

/* ============================================================================
 *  4. RELEASE CHECKER
 * ============================================================================
 *  A task cannot print "I am released" by itself if a higher-priority task
 *  is using the CPU at that moment (the released task is READY, not RUNNING).
 *  So whoever IS running (a task in its work loop, or the Idle task) calls
 *  this function often. When the tick count changes, it checks every task:
 *  if a task's next release tick has arrived, it prints "released".
 * ========================================================================= */
static void check_releases(void)
{
  TickType_t now;
  uint8_t    i;

  if (xTaskGetTickCount() == last_seen_tick) return;   /* fast exit */

  vTaskSuspendAll();                       /* only one caller at a time */
  now = xTaskGetTickCount();
  if (now != last_seen_tick) {
    last_seen_tick = now;
    for (i = 0; i < NUM_TASKS; i++) {
      /* "while" (not "if"), in case more than one release was missed. */
      while (tick_reached(now, release_tick_of(i, state[i].releases))) {
        state[i].releases++;
        log_event(i, EV_RELEASE, state[i].releases);
      }
    }
  }
  xTaskResumeAll();
}

/* ============================================================================
 *  5. MARK TASK "me" AS THE ONE RUNNING ON THE CPU
 * ============================================================================
 *  If another task was marked as running, its job is not finished, so "me"
 *  must have PREEMPTED it (or "me" is resuming after being preempted).
 *  We switch the LEDs so only ONE LED is ever on, and log the event.
 *  resuming = true when "me" already started this job earlier.
 * ========================================================================= */
static void mark_running(uint8_t me, bool resuming)
{
  uint8_t prev;

  taskENTER_CRITICAL();                    /* no task switch during update */
  prev = running_task;
  if (prev != me) {
    if (prev != NO_TASK) {
      digitalWrite(TASKS[prev].ledPin, LOW);   /* other task is paused */
    }
    digitalWrite(TASKS[me].ledPin, HIGH);      /* I am running now     */
    running_task = me;
  }
  taskEXIT_CRITICAL();

  if (prev == me) return;                  /* nothing changed */
  if (prev != NO_TASK) log_event(prev, EV_PREEMPT, me);
  if (resuming)        log_event(me, EV_RESUME, 0);
}

/* ============================================================================
 *  6. SIMULATE WORK BY BURNING CPU (not sleeping!)
 * ============================================================================
 *  delayMicroseconds() is a busy loop that counts CPU cycles. It does NOT
 *  give the CPU away, so the scheduler can preempt us in the middle.
 *  We burn 1 ms at a time, workMs times. If we are preempted, the remaining
 *  chunks simply run later, so each job always gets workMs of real CPU time.
 *  (We do NOT use delay() because it would let other tasks run, and then
 *   there would be nothing to preempt.)
 * ========================================================================= */
static void burn_cpu(uint8_t me, uint16_t work_ms)
{
  uint16_t ms;
  for (ms = 0; ms < work_ms; ms++) {
    mark_running(me, true);    /* notice if I was preempted and now resume */
    check_releases();          /* log releases of other tasks while I work */
    delayMicroseconds(1000);   /* 1 ms of pure CPU work                    */
  }
}

/* ============================================================================
 *  7. THE PERIODIC TASK (one function, shared by ALL tasks)
 * ============================================================================
 *  Every task runs this same code. The parameter tells it which row of the
 *  config table it is, so the task knows its own period, workload and LED.
 *  This is why the code is "value-agnostic": no task is hardcoded.
 * ========================================================================= */
static void periodic_task(void *param)
{
  const uint8_t me = (uint8_t)(uintptr_t)param;    /* my row in TASKS[]  */
  TickType_t last_release = start_tick;            /* first release = 0  */

  for (;;) {
    /* ---- one JOB of this task ---- */
    uint16_t job = state[me].runs + 1;             /* job number 1, 2, ... */

    check_releases();             /* make sure my "released" line is printed */
    mark_running(me, false);      /* take the CPU (logs who I preempted)     */
    log_event(me, EV_START, job);

    burn_cpu(me, TASKS[me].workMs);   /* do the work (can be preempted) */

    /* Job finished: turn my LED off and mark the CPU as free. */
    taskENTER_CRITICAL();
    digitalWrite(TASKS[me].ledPin, LOW);
    running_task = NO_TASK;
    taskEXIT_CRITICAL();

    state[me].runs++;
    log_event(me, EV_FINISH, job);

    /* Sleep until the next release time (last_release + period).
     * vTaskDelayUntil keeps a fixed period, no matter how long the job took. */
    vTaskDelayUntil(&last_release, period_ticks(me));
  }
}

/* ============================================================================
 *  8. PRINT THE CONFIG TABLE
 * ========================================================================= */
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

/* ============================================================================
 *  9. sched_setup(): called once from setup()
 * ========================================================================= */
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

  /* Create one FreeRTOS task per row of the config table. */
  for (i = 0; i < NUM_TASKS; i++) {
    BaseType_t ok = xTaskCreate(
        periodic_task,             /* the function the task runs     */
        TASKS[i].name,             /* name (for debugging)           */
        TASK_STACK_SIZE,           /* stack size                     */
        (void *)(uintptr_t)i,      /* parameter = row index in TASKS */
        TASKS[i].priority,         /* priority from the table        */
        &handles[i]);              /* save the task handle           */
    if (ok != pdPASS) {
      printf_P(PSTR("ERROR: not enough RAM to create task %s\n"), TASKS[i].name);
    }
  }

  printf_P(PSTR("Scheduler starting...\n"));
  printf_P(PSTR("[  time] task  event\n"));

  /* All tasks get the same first release time (time 0). */
  start_tick = xTaskGetTickCount();
  start_ms   = millis();
  /* The Arduino_FreeRTOS library starts the scheduler after setup(). */
}

/* ============================================================================
 *  10. sched_idle(): called again and again from loop()
 * ============================================================================
 *  loop() runs inside the FreeRTOS Idle task (the lowest priority), so this
 *  runs only when no task needs the CPU. It must never block. It keeps
 *  checking for releases, so a release that happens while the CPU is idle
 *  is still logged.
 * ========================================================================= */
void sched_idle(void)
{
  check_releases();
}
