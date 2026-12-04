/*
 * ============================================================================
 *  Priority-Based Scheduler OS  (CSE-3632 Operating Systems project)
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
 *  STEP 2 (this version):
 *    - One FreeRTOS task is created for every row of the config table.
 *    - Each task is periodic (vTaskDelayUntil) and burns CPU (busy loop).
 *    - Exactly one LED is ON = the task that is running right now.
 * ============================================================================
 */

#include <Arduino_FreeRTOS.h>

// ----------------------------------------------------------------------------
//  1. GLOBAL SETTINGS
// ----------------------------------------------------------------------------
#define SERIAL_BAUD      115200  // Serial Monitor speed (must match the monitor)
#define TASK_STACK_SIZE  192     // Stack per task. On AVR this is in BYTES.
                                 // Kept small because the Uno has only 2 KB RAM.

// ----------------------------------------------------------------------------
//  2. TASK CONFIG TABLE   <<< CHANGE ONLY THIS TABLE TO RUN A DIFFERENT TASK SET
// ----------------------------------------------------------------------------
//  name      : short label used in Serial logs
//  priority  : FreeRTOS priority. BIGGER number = MORE important.
//              (0 is the Idle task, so use 1..3. On the Uno the library allows
//               priorities 0..3 by default.)
//  periodMs  : how often the task is released (ms). Deadline = period.
//  workMs    : how long the task burns CPU each time it runs (ms).
//  ledPin    : LED that is ON while the task is using the CPU.
//
//  Note: the FreeRTOS tick on the Uno is about 15 ms (watchdog timer), so
//  periods are rounded to whole ticks. Use periods that are much bigger
//  than 15 ms.
// ----------------------------------------------------------------------------
struct TaskConfig {
  const char  *name;
  UBaseType_t  priority;
  uint16_t     periodMs;
  uint16_t     workMs;
  uint8_t      ledPin;
};

const TaskConfig TASKS[] = {
  //  name    priority  periodMs  workMs  ledPin
  { "HIGH",   3,        1000,     200,    8  },   // red LED
  { "MED",    2,        1500,     400,    9  },   // yellow LED
  { "LOW",    1,        3000,     900,    10 },   // green LED
};

// Number of tasks is calculated automatically from the table size.
const uint8_t NUM_TASKS = sizeof(TASKS) / sizeof(TASKS[0]);

// ----------------------------------------------------------------------------
//  3. SHARED STATE (kept very small to save RAM)
// ----------------------------------------------------------------------------
#define NO_TASK 0xFF

// Index (row in TASKS[]) of the task that is using the CPU right now,
// or NO_TASK if no task is working (the CPU is idle).
volatile uint8_t runningTask = NO_TASK;

// Tick count when the scheduler starts. All tasks use it as their first
// release time, so all tasks are released TOGETHER at time 0.
// (This is the "critical instant": the worst case for low-priority tasks.)
TickType_t startTick = 0;

// ----------------------------------------------------------------------------
//  4. HELPER: mark task "me" as the one running on the CPU
// ----------------------------------------------------------------------------
//  Called again and again while a task works. If another task was running
//  before (meaning: I preempted it, or I am resuming after being preempted),
//  turn its LED off and turn my LED on. So only ONE LED is ever on.
//  A critical section stops a task switch in the middle of this update.
// ----------------------------------------------------------------------------
void markRunning(uint8_t me) {
  taskENTER_CRITICAL();
  if (runningTask != me) {
    if (runningTask != NO_TASK) {
      digitalWrite(TASKS[runningTask].ledPin, LOW);   // other task is paused
    }
    digitalWrite(TASKS[me].ledPin, HIGH);             // I am running now
    runningTask = me;
  }
  taskEXIT_CRITICAL();
}

// ----------------------------------------------------------------------------
//  5. HELPER: simulate work by BURNING CPU (not sleeping!)
// ----------------------------------------------------------------------------
//  delayMicroseconds() is a busy loop that counts CPU cycles. It does NOT
//  give the CPU away, so the scheduler can preempt us in the middle.
//  We burn 1 ms at a time, workMs times. If we are preempted, the remaining
//  chunks simply run later, so each job always gets workMs of real CPU time.
//  (We do NOT use delay() because delay() would let other tasks run, and
//   then there would be nothing to preempt.)
// ----------------------------------------------------------------------------
void burnCpu(uint8_t me, uint16_t workMs) {
  for (uint16_t ms = 0; ms < workMs; ms++) {
    markRunning(me);           // keep my LED on (re-light it after preemption)
    delayMicroseconds(1000);   // 1 ms of pure CPU work
  }
}

// ----------------------------------------------------------------------------
//  6. THE PERIODIC TASK (one function, shared by ALL tasks)
// ----------------------------------------------------------------------------
//  Every task runs this same code. The parameter tells it which row of the
//  config table it is, so the task knows its own period, workload and LED.
//  This is why the code is "value-agnostic": no task is hardcoded.
// ----------------------------------------------------------------------------
void periodicTask(void *param) {
  const uint8_t me = (uint8_t)(uintptr_t)param;        // my row in TASKS[]
  const TaskConfig &cfg = TASKS[me];
  const TickType_t periodTicks = pdMS_TO_TICKS(cfg.periodMs);

  TickType_t lastRelease = startTick;                  // first release = time 0

  for (;;) {
    // ---- one JOB of this task ----
    burnCpu(me, cfg.workMs);                           // do the work

    // Job finished: turn my LED off and mark the CPU as free.
    taskENTER_CRITICAL();
    digitalWrite(cfg.ledPin, LOW);
    runningTask = NO_TASK;
    taskEXIT_CRITICAL();

    // Sleep until the next release time (lastRelease + period).
    // vTaskDelayUntil keeps a fixed period, no matter how long the job took.
    vTaskDelayUntil(&lastRelease, periodTicks);
  }
}

// ----------------------------------------------------------------------------
//  7. HELPER: print the config table (so we can check it in Serial Monitor)
// ----------------------------------------------------------------------------
void printConfigTable() {
  Serial.println(F("=== Priority-Based Scheduler OS ==="));
  Serial.print(F("Tasks: "));
  Serial.println(NUM_TASKS);
  Serial.println(F("Name\tPrio\tPeriod\tWork\tLED"));
  for (uint8_t i = 0; i < NUM_TASKS; i++) {
    Serial.print(TASKS[i].name);     Serial.print('\t');
    Serial.print(TASKS[i].priority); Serial.print('\t');
    Serial.print(TASKS[i].periodMs); Serial.print('\t');
    Serial.print(TASKS[i].workMs);   Serial.print('\t');
    Serial.println(TASKS[i].ledPin);
  }
  // Utilization U = sum(work / period). If U > 1.0 the CPU is overloaded
  // and some deadlines MUST be missed. Printed as a percent (integer math).
  uint32_t uPercent = 0;
  for (uint8_t i = 0; i < NUM_TASKS; i++) {
    uPercent += (uint32_t)TASKS[i].workMs * 100UL / TASKS[i].periodMs;
  }
  Serial.print(F("CPU utilization ~"));
  Serial.print(uPercent);
  Serial.println(F("%"));
}

// ----------------------------------------------------------------------------
//  8. SETUP: runs once at power-on / reset
// ----------------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);

  // Set every LED pin from the table as OUTPUT and do a quick LED test:
  // each LED turns on for 300 ms, one after another.
  for (uint8_t i = 0; i < NUM_TASKS; i++) {
    pinMode(TASKS[i].ledPin, OUTPUT);
    digitalWrite(TASKS[i].ledPin, HIGH);
    delay(300);
    digitalWrite(TASKS[i].ledPin, LOW);
  }

  printConfigTable();

  // All tasks get the same first release time.
  startTick = xTaskGetTickCount();

  // Create one FreeRTOS task per row of the config table.
  for (uint8_t i = 0; i < NUM_TASKS; i++) {
    BaseType_t ok = xTaskCreate(
      periodicTask,            // the function the task runs
      TASKS[i].name,           // name (for debugging)
      TASK_STACK_SIZE,         // stack size
      (void *)(uintptr_t)i,    // parameter = row index in TASKS[]
      TASKS[i].priority,       // priority from the table
      NULL);                   // we do not need the task handle
    if (ok != pdPASS) {
      Serial.print(F("ERROR: not enough RAM to create task "));
      Serial.println(TASKS[i].name);
    }
  }

  Serial.println(F("Scheduler starting..."));
  // The Arduino_FreeRTOS library starts the scheduler by itself after setup().
}

// ----------------------------------------------------------------------------
//  9. LOOP: with Arduino_FreeRTOS, loop() runs inside the Idle task
//     (the lowest priority). It runs only when no task needs the CPU.
//     It must never block, so we leave it empty.
// ----------------------------------------------------------------------------
void loop() {
  // Nothing here. All work is done by the FreeRTOS tasks.
}
