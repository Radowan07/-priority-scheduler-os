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
 *  Features:
 *    - One periodic FreeRTOS task per row of the config table (config.h).
 *    - LEDs show which task is using the CPU (preemption is visible).
 *    - Serial log: released / started / preempted / resumed / finished.
 *    - Response time of every job:  R = finish time - release time  (micros)
 *    - Average and maximum response time per task.
 *    - Deadline-miss detection (deadline = period): a job misses if R > D.
 *    - A summary table every SUMMARY_EVERY_MS ms, with free stack per task.
 *    - Two task sets in config.h: CONFIG_SET 1 = normal, 2 = overload demo.
 * ============================================================================
 */
#include <Arduino.h>          /* pinMode, digitalWrite, millis, micros, ...  */
#include <avr/pgmspace.h>     /* PSTR: keep text in flash, not in RAM        */
#include <stdbool.h>          /* bool, true, false                           */
#include <stdint.h>
#include <stdio.h>            /* printf_P                                    */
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
 *  Times are printed as "ms.tenth" with two integers ("%lu.%lu"), because
 *  printf on AVR does not print float numbers by default.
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
  EV_FINISH,
  EV_MISS
} Event;

/* Per-task counters and statistics (one entry per row of the config table). */
typedef struct {
  uint16_t releases;   /* how many jobs have been released (and logged) */
  uint16_t runs;       /* how many jobs have finished                    */
  uint16_t misses;     /* how many finished jobs missed their deadline   */
  uint32_t avg_us;     /* average response time (microseconds)           */
  uint32_t max_us;     /* maximum response time (microseconds)           */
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
static TaskHandle_t handles[NUM_TASKS];   /* to ask FreeRTOS for free stack */

/* Last tick value the release checker has looked at, and when (micros).
 * last_seen_tick starts at portMAX_DELAY so that tick 0 is treated as "new". */
static TickType_t last_seen_tick = portMAX_DELAY;
static uint32_t   last_check_us  = 0;

/* --- Tick-to-microseconds conversion (see section 3) ---
 * cal_tick/cal_us : the most recent tick change we saw "live", and its micros()
 * ref_tick/ref_us : an older such point, used to measure the real tick length
 * us_per_tick     : real length of one tick in microseconds (measured)      */
static TickType_t cal_tick = 0;
static uint32_t   cal_us   = 0;
static TickType_t ref_tick = 0;
static uint32_t   ref_us   = 0;
static float      us_per_tick = portTICK_PERIOD_MS * 1000.0f;  /* first guess */

/* millis() when the last summary table was printed. */
static uint32_t last_summary_ms = 0;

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
 *  3. CONVERTING TICKS TO MICROSECONDS
 * ============================================================================
 *  Problem: FreeRTOS releases tasks on TICKS. On the Uno the tick comes from
 *  the watchdog timer, which has its own slow oscillator and is only
 *  accurate to a few percent. But micros() comes from the 16 MHz crystal.
 *  To get the release time in micros(), we:
 *    1. Watch the tick counter. When it changes and we looked at it less
 *       than 1.5 ms ago, we know the exact micros() of that tick change.
 *    2. From two such points far apart, we measure the real tick length
 *       (us_per_tick).
 *    3. Release time of tick T = cal_us + (T - cal_tick) * us_per_tick.
 * ========================================================================= */
static void update_calibration(TickType_t now, uint32_t us)
{
  TickType_t span = (TickType_t)(now - ref_tick);

  cal_tick = now;
  cal_us   = us;
  if (span >= 64) {                     /* far enough apart to be accurate */
    us_per_tick = (float)(us - ref_us) / (float)span;
  }
  if (span >= 4096) {                   /* move the old point forward, so  */
    ref_tick = now;                     /* the tick counter can never wrap */
    ref_us   = us;                      /* between the two points          */
  }
}

/* Read us_per_tick safely. (A float is 4 bytes; the 8-bit CPU reads it in
 * pieces, so another task must not change it in the middle of reading.) */
static float get_us_per_tick(void)
{
  float upt;
  taskENTER_CRITICAL();
  upt = us_per_tick;
  taskEXIT_CRITICAL();
  return upt;
}

/* micros() value at which tick T started. */
static uint32_t tick_to_us(TickType_t T)
{
  TickType_t ct;
  uint32_t   cu;
  float      upt;

  taskENTER_CRITICAL();                 /* read the values as one set */
  ct  = cal_tick;
  cu  = cal_us;
  upt = us_per_tick;
  taskEXIT_CRITICAL();
  return cu + (uint32_t)(int32_t)((float)tick_diff(T, ct) * upt);
}

/* Deadline (= period) of task i in microseconds of real time. */
static uint32_t deadline_us(uint8_t i)
{
  return (uint32_t)((float)period_ticks(i) * get_us_per_tick());
}

/* ============================================================================
 *  4. SERIAL LOGGING
 * ============================================================================
 *  Many tasks print, and a higher-priority task can preempt a lower one in
 *  the middle of a line. To keep lines from mixing together, we SUSPEND THE
 *  SCHEDULER while printing one line (vTaskSuspendAll). Then we resume
 *  (xTaskResumeAll), and any task switch that was waiting happens right away.
 *  Note: printing costs a little CPU time for the task that prints.
 * ========================================================================= */

/* One log line, e.g.  "[  1000] LOW   preempted by HIGH"
 *  value = job number for RELEASE/START/FINISH/MISS,
 *          index of the preempting task for PREEMPT.
 *  us    = response time for FINISH/MISS (unused for other events). */
static void log_event(uint8_t task, Event ev, uint16_t value, uint32_t us)
{
  uint32_t d;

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
      printf_P(PSTR("finished  job %u  runs=%u  R=%lu.%lu ms\n"),
               value, state[task].runs, us / 1000, (us % 1000) / 100);
      break;
    case EV_MISS:
      d = deadline_us(task);
      printf_P(PSTR("*** DEADLINE MISS job %u: R=%lu.%lu > D=%lu.%lu ms\n"),
               value, us / 1000, (us % 1000) / 100, d / 1000, (d % 1000) / 100);
      break;
  }
  xTaskResumeAll();                        /* allow task switches again */
}

/* ============================================================================
 *  5. RELEASE CHECKER (+ tick calibration)
 * ============================================================================
 *  A task cannot print "I am released" by itself if a higher-priority task
 *  is using the CPU at that moment (the released task is READY, not RUNNING).
 *  So whoever IS running (a task in its work loop, or the Idle task) calls
 *  this function often. When the tick count changes, it checks every task:
 *  if a task's next release tick has arrived, it prints "released".
 *  It also feeds the tick calibration (section 3).
 * ========================================================================= */
static void check_releases(void)
{
  uint32_t   us, prev_check_us;
  TickType_t now;
  bool       changed;
  uint8_t    i;

  taskENTER_CRITICAL();
  us  = micros();
  now = xTaskGetTickCount();
  prev_check_us = last_check_us;
  last_check_us = us;
  changed = (now != last_seen_tick);
  /* A "live" tick change: the tick moved by exactly 1 and we looked at it
   * less than 1.5 ms ago, so "us" is within 1.5 ms of the real tick change. */
  if (changed && (TickType_t)(now - last_seen_tick) == 1 &&
      (us - prev_check_us) < 1500) {
    update_calibration(now, us);
  }
  taskEXIT_CRITICAL();

  if (!changed) return;                    /* nothing new, fast exit */

  vTaskSuspendAll();                       /* only one caller at a time */
  now = xTaskGetTickCount();
  if (now != last_seen_tick) {
    last_seen_tick = now;
    for (i = 0; i < NUM_TASKS; i++) {
      /* "while" (not "if"), in case more than one release was missed. */
      while (tick_reached(now, release_tick_of(i, state[i].releases))) {
        state[i].releases++;
        log_event(i, EV_RELEASE, state[i].releases, 0);
      }
    }
  }
  xTaskResumeAll();
}

/* ============================================================================
 *  6. SUMMARY TABLE
 * ============================================================================
 *  Columns:
 *    Rel  = jobs released      Runs = jobs finished
 *    Pend = jobs released but not finished yet (waiting or running)
 *    Miss = finished jobs whose response time was bigger than the deadline
 *    AvgR / MaxR = average / maximum response time in ms
 *    FreeStk = stack bytes this task has NEVER used (FreeRTOS "high water
 *              mark"). If it gets close to 0, TASK_STACK_SIZE is too small.
 *  Each row is printed with the scheduler suspended (like a log line), so a
 *  task is never blocked for more than one line.
 * ========================================================================= */
static void print_summary(void)
{
  uint8_t   i;
  TaskState s;

  vTaskSuspendAll();
  printf_P(PSTR("\n=========== SUMMARY at t=%lu ms  (1 tick = %lu us) ===========\n"),
           millis() - start_ms, (uint32_t)get_us_per_tick());
  printf_P(PSTR("Task Prio Period   Rel  Runs  Pend  Miss  AvgR(ms)  MaxR(ms) FreeStk\n"));
  xTaskResumeAll();

  for (i = 0; i < NUM_TASKS; i++) {
    vTaskSuspendAll();
    s = state[i];                          /* copy, so the row is consistent */
    printf_P(PSTR("%-5s%4u%7u%6u%6u%6u%6u"),
             TASKS[i].name,
             (unsigned)TASKS[i].priority,
             TASKS[i].periodMs,
             s.releases,
             s.runs,
             (unsigned)(s.releases - s.runs),
             s.misses);
    if (s.runs > 0) {
      printf_P(PSTR("%8lu.%lu%8lu.%lu"),
               s.avg_us / 1000, (s.avg_us % 1000) / 100,
               s.max_us / 1000, (s.max_us % 1000) / 100);
    } else {
      printf_P(PSTR("         -         -"));   /* never finished a job */
    }
    printf_P(PSTR("%8u\n"), (unsigned)uxTaskGetStackHighWaterMark(handles[i]));
    xTaskResumeAll();
  }

  vTaskSuspendAll();
  printf_P(PSTR("====================================================================\n\n"));
  xTaskResumeAll();
}

/* Print the summary if it is time.
 *  Normally only the Idle task prints it (from_idle = true), so the table
 *  does not steal time from a working task. But if the CPU is so busy that
 *  Idle never runs (overload), a task prints it when it is very late. */
static void maybe_print_summary(bool from_idle)
{
  uint32_t wait_ms = from_idle ? SUMMARY_EVERY_MS : 2UL * SUMMARY_EVERY_MS;
  bool     mine    = false;

  taskENTER_CRITICAL();                    /* only ONE caller may print it */
  if (millis() - last_summary_ms >= wait_ms) {
    last_summary_ms = millis();
    mine = true;
  }
  taskEXIT_CRITICAL();
  if (mine) print_summary();
}

/* ============================================================================
 *  7. MARK TASK "me" AS THE ONE RUNNING ON THE CPU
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
  if (prev != NO_TASK) log_event(prev, EV_PREEMPT, me, 0);
  if (resuming)        log_event(me, EV_RESUME, 0, 0);
}

/* ============================================================================
 *  8. SIMULATE WORK BY BURNING CPU (not sleeping!)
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
    mark_running(me, true);     /* notice if I was preempted and now resume */
    check_releases();           /* log releases of other tasks while I work */
    maybe_print_summary(false); /* only if Idle has not printed it for long */
    delayMicroseconds(1000);    /* 1 ms of pure CPU work                    */
  }
}

/* ============================================================================
 *  9. RECORD THE RESPONSE TIME OF A FINISHED JOB
 * ============================================================================
 *  Average uses the "running average" formula, so we never need a big sum
 *  that could overflow:   avg = avg + (R - avg) / n
 * ========================================================================= */
static void record_response(uint8_t me, uint16_t job, uint32_t response_us)
{
  TaskState *s     = &state[me];
  bool       missed = response_us > deadline_us(me);

  taskENTER_CRITICAL();                    /* summary must not see half-updates */
  s->runs++;
  s->avg_us = (uint32_t)((int32_t)s->avg_us +
                         ((int32_t)response_us - (int32_t)s->avg_us) / (int32_t)s->runs);
  if (response_us > s->max_us) s->max_us = response_us;
  if (missed) s->misses++;
  taskEXIT_CRITICAL();

  log_event(me, EV_FINISH, job, response_us);
  if (missed) log_event(me, EV_MISS, job, response_us);
}

/* ============================================================================
 *  10. THE PERIODIC TASK (one function, shared by ALL tasks)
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
    /* ---- one JOB of this task ----
     * last_release is the tick at which THIS job was released. */
    uint16_t job = state[me].runs + 1;             /* job number 1, 2, ... */
    uint32_t finish_us, release_us;

    check_releases();             /* make sure my "released" line is printed */
    mark_running(me, false);      /* take the CPU (logs who I preempted)     */
    log_event(me, EV_START, job, 0);

    burn_cpu(me, TASKS[me].workMs);   /* do the work (can be preempted) */

    /* Job finished: turn my LED off and mark the CPU as free. */
    taskENTER_CRITICAL();
    digitalWrite(TASKS[me].ledPin, LOW);
    running_task = NO_TASK;
    taskEXIT_CRITICAL();

    /* Response time R = finish time - release time. */
    finish_us  = micros();
    release_us = tick_to_us(last_release);
    record_response(me, job, finish_us - release_us);

    /* Sleep until the next release time (last_release + period).
     * vTaskDelayUntil keeps a fixed period, no matter how long the job took.
     * If the next release time has ALREADY passed (the job was late), it
     * returns at once, so the late job's successor starts immediately. */
    vTaskDelayUntil(&last_release, period_ticks(me));
  }
}

/* ============================================================================
 *  11. PRINT THE CONFIG TABLE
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
 *  12. sched_setup(): called once from setup()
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

  /* All tasks get the same first release time (time 0).
   * Tick 0 starts when the scheduler starts, right after setup() returns,
   * so "now" is our first calibration point (tick 0 <-> micros()). */
  start_tick      = xTaskGetTickCount();
  start_ms        = millis();
  last_summary_ms = start_ms;
  cal_tick = ref_tick = start_tick;
  cal_us   = ref_us   = micros();
  last_check_us = cal_us;
  /* The Arduino_FreeRTOS library starts the scheduler after setup(). */
}

/* ============================================================================
 *  13. sched_idle(): called again and again from loop()
 * ============================================================================
 *  loop() runs inside the FreeRTOS Idle task (the lowest priority), so this
 *  runs only when no task needs the CPU. It must never block. It keeps
 *  checking for releases (so a release while the CPU is idle is still
 *  logged), and prints the summary table when it is time.
 * ========================================================================= */
void sched_idle(void)
{
  check_releases();
  maybe_print_summary(true);
}
