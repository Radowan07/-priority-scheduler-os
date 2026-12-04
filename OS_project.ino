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
 *  STEP 3 (this version):
 *    - Same periodic tasks and LEDs as Step 2.
 *    - Serial log of every scheduling event:
 *        released  : the job became ready (its release time arrived)
 *        started   : the job got the CPU for the first time
 *        preempted : a higher-priority task took the CPU from this job
 *        resumed   : the job got the CPU back after being preempted
 *        finished  : the job's work is done (+ how many times the task ran)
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
//  name      : short label used in Serial logs (max 5 characters looks best)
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

// The kinds of scheduling events we log to Serial.
// (Defined here, before any function, because the Arduino IDE adds
//  function declarations near the top of the file and they need this type.)
enum Event : uint8_t { EV_RELEASE, EV_START, EV_PREEMPT, EV_RESUME, EV_FINISH };

// Index (row in TASKS[]) of the task that is using the CPU right now,
// or NO_TASK if no task is working (the CPU is idle).
volatile uint8_t runningTask = NO_TASK;

// Tick count when the scheduler starts. All tasks use it as their first
// release time, so all tasks are released TOGETHER at time 0.
// (This is the "critical instant": the worst case for low-priority tasks.)
TickType_t startTick = 0;

// millis() value at start, so log times begin at 0.
uint32_t startMs = 0;

// Per-task counters (one entry per row of the config table).
struct TaskState {
  uint16_t releases;   // how many jobs have been released (and logged)
  uint16_t runs;       // how many jobs have finished
};
TaskState state[NUM_TASKS];

// Last tick value the release checker has looked at.
// Starts at portMAX_DELAY so that tick 0 is treated as "new".
TickType_t lastSeenTick = portMAX_DELAY;

// ----------------------------------------------------------------------------
//  4. SMALL TIME HELPERS
// ----------------------------------------------------------------------------
// Period of task i in ticks.
TickType_t periodTicks(uint8_t i) {
  return pdMS_TO_TICKS(TASKS[i].periodMs);
}

// Tick at which job number n (n = 0, 1, 2, ...) of task i is released.
TickType_t releaseTickOf(uint8_t i, uint16_t n) {
  return (TickType_t)(startTick + (uint32_t)n * periodTicks(i));
}

// True if tick "now" is at or after tick "t". Works even when the tick
// counter wraps around back to 0.
bool tickReached(TickType_t now, TickType_t t) {
  return (TickType_t)(now - t) <= (portMAX_DELAY / 2);
}

// ----------------------------------------------------------------------------
//  5. SERIAL LOGGING
// ----------------------------------------------------------------------------
//  Many tasks print, and a higher-priority task can preempt a lower one in
//  the middle of a line. To keep lines from mixing together, we SUSPEND THE
//  SCHEDULER while printing one line (vTaskSuspendAll). Interrupts still
//  work, so Serial can still send. Then we resume (xTaskResumeAll), and any
//  task switch that was waiting happens right away.
//  Note: printing costs a little CPU time for the task that prints.
//  (The list of event types, "Event", is defined in section 3.)
// ----------------------------------------------------------------------------

// Print a number right-aligned in "width" characters.
void printPadded(uint32_t value, uint8_t width) {
  uint32_t limit = 10;
  for (uint8_t digits = 1; digits < width; digits++) {
    if (value < limit) Serial.print(' ');
    limit *= 10;
  }
  Serial.print(value);
}

// Print a task name padded to 5 characters so the columns line up.
void printName(uint8_t task) {
  const char *n = TASKS[task].name;
  Serial.print(n);
  for (uint8_t len = strlen(n); len < 5; len++) Serial.print(' ');
}

// One log line, e.g.  "[  1000] LOW  preempted by HIGH"
//  value = job number for RELEASE/START/FINISH,
//          index of the preempting task for PREEMPT.
void logEvent(uint8_t task, Event ev, uint16_t value) {
  vTaskSuspendAll();                       // no task switch while printing
  Serial.print('[');
  printPadded(millis() - startMs, 6);      // time in ms since start
  Serial.print(F("] "));
  printName(task);
  switch (ev) {
    case EV_RELEASE:
      Serial.print(F("released  job "));
      Serial.println(value);
      break;
    case EV_START:
      Serial.print(F("started   job "));
      Serial.println(value);
      break;
    case EV_PREEMPT:
      Serial.print(F("preempted by "));
      Serial.println(TASKS[value].name);
      break;
    case EV_RESUME:
      Serial.println(F("resumed"));
      break;
    case EV_FINISH:
      Serial.print(F("finished  job "));
      Serial.print(value);
      Serial.print(F("  runs="));
      Serial.println(state[task].runs);
      break;
  }
  xTaskResumeAll();                        // allow task switches again
}

// ----------------------------------------------------------------------------
//  6. RELEASE CHECKER
// ----------------------------------------------------------------------------
//  A task cannot print "I am released" by itself if a higher-priority task
//  is using the CPU at that moment (the released task is READY, not RUNNING).
//  So whoever IS running (a task in its work loop, or the Idle task) calls
//  this function often. When the tick count changes, it checks every task:
//  if a task's next release tick has arrived, it prints "released".
// ----------------------------------------------------------------------------
void checkReleases() {
  if (xTaskGetTickCount() == lastSeenTick) return;   // nothing new, fast exit

  vTaskSuspendAll();                       // only one caller at a time
  TickType_t now = xTaskGetTickCount();
  if (now != lastSeenTick) {
    lastSeenTick = now;
    for (uint8_t i = 0; i < NUM_TASKS; i++) {
      // "while" (not "if"), in case more than one release was missed.
      while (tickReached(now, releaseTickOf(i, state[i].releases))) {
        state[i].releases++;
        logEvent(i, EV_RELEASE, state[i].releases);
      }
    }
  }
  xTaskResumeAll();
}

// ----------------------------------------------------------------------------
//  7. HELPER: mark task "me" as the one running on the CPU
// ----------------------------------------------------------------------------
//  If another task was marked as running, its job is not finished, so "me"
//  must have PREEMPTED it (or "me" is resuming after being preempted).
//  We switch the LEDs so only ONE LED is ever on, and log the event.
//  resuming = true when "me" already started this job earlier.
// ----------------------------------------------------------------------------
void markRunning(uint8_t me, bool resuming) {
  uint8_t prev;
  taskENTER_CRITICAL();                    // no task switch during the update
  prev = runningTask;
  if (prev != me) {
    if (prev != NO_TASK) {
      digitalWrite(TASKS[prev].ledPin, LOW);   // other task is paused
    }
    digitalWrite(TASKS[me].ledPin, HIGH);      // I am running now
    runningTask = me;
  }
  taskEXIT_CRITICAL();

  if (prev == me) return;                  // nothing changed
  if (prev != NO_TASK) logEvent(prev, EV_PREEMPT, me);
  if (resuming)        logEvent(me, EV_RESUME, 0);
}

// ----------------------------------------------------------------------------
//  8. HELPER: simulate work by BURNING CPU (not sleeping!)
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
    markRunning(me, true);     // notice if I was preempted and now resume
    checkReleases();           // log releases of other tasks while I work
    delayMicroseconds(1000);   // 1 ms of pure CPU work
  }
}

// ----------------------------------------------------------------------------
//  9. THE PERIODIC TASK (one function, shared by ALL tasks)
// ----------------------------------------------------------------------------
//  Every task runs this same code. The parameter tells it which row of the
//  config table it is, so the task knows its own period, workload and LED.
//  This is why the code is "value-agnostic": no task is hardcoded.
// ----------------------------------------------------------------------------
void periodicTask(void *param) {
  const uint8_t me = (uint8_t)(uintptr_t)param;        // my row in TASKS[]
  TickType_t lastRelease = startTick;                  // first release = time 0

  for (;;) {
    // ---- one JOB of this task ----
    uint16_t job = state[me].runs + 1;                 // job number (1, 2, ...)

    checkReleases();                // make sure my "released" line is printed
    markRunning(me, false);         // take the CPU (logs who I preempted)
    logEvent(me, EV_START, job);

    burnCpu(me, TASKS[me].workMs);  // do the work (can be preempted)

    // Job finished: turn my LED off and mark the CPU as free.
    taskENTER_CRITICAL();
    digitalWrite(TASKS[me].ledPin, LOW);
    runningTask = NO_TASK;
    taskEXIT_CRITICAL();

    state[me].runs++;
    logEvent(me, EV_FINISH, job);

    // Sleep until the next release time (lastRelease + period).
    // vTaskDelayUntil keeps a fixed period, no matter how long the job took.
    vTaskDelayUntil(&lastRelease, periodTicks(me));
  }
}

// ----------------------------------------------------------------------------
//  10. HELPER: print the config table (so we can check it in Serial Monitor)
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
//  11. SETUP: runs once at power-on / reset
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
  Serial.println(F("[  time] task event"));

  // All tasks get the same first release time (time 0).
  startTick = xTaskGetTickCount();
  startMs   = millis();
  // The Arduino_FreeRTOS library starts the scheduler by itself after setup().
}

// ----------------------------------------------------------------------------
//  12. LOOP: with Arduino_FreeRTOS, loop() runs inside the Idle task
//      (the lowest priority). It runs only when no task needs the CPU.
//      It must never block. Here it only keeps checking for releases, so
//      a release that happens while the CPU is idle is still logged.
// ----------------------------------------------------------------------------
void loop() {
  checkReleases();
}
