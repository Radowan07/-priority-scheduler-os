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
 *  Features:
 *    - One periodic FreeRTOS task per row of the config table.
 *    - LEDs show which task is using the CPU (preemption is visible).
 *    - Serial log: released / started / preempted / resumed / finished.
 *    - Response time of every job:  R = finish time - release time  (micros)
 *    - Average and maximum response time per task.
 *    - Deadline-miss detection (deadline = period): a job misses if R > D.
 *    - A summary table printed every SUMMARY_EVERY_MS milliseconds.
 *    - Two task sets: CONFIG_SET 1 = normal, CONFIG_SET 2 = overload demo.
 * ============================================================================
 */

#include <Arduino_FreeRTOS.h>

// ----------------------------------------------------------------------------
//  1. GLOBAL SETTINGS
// ----------------------------------------------------------------------------
#define SERIAL_BAUD       115200  // Serial Monitor speed (must match the monitor)
#define TASK_STACK_SIZE   224     // Stack per task. On AVR this is in BYTES.
                                  // Kept small because the Uno has only 2 KB RAM.
#define SUMMARY_EVERY_MS  10000   // Print the summary table every N ms.

// Which task set to run:   1 = NORMAL   (U ~77%, all deadlines met)
//                          2 = OVERLOAD (U ~110%, LOW starves and misses)
#define CONFIG_SET        1

// ----------------------------------------------------------------------------
//  2. TASK CONFIG TABLES  <<< CHANGE ONLY THESE TABLES TO RUN A DIFFERENT TASK SET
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

#if CONFIG_SET == 1
// ---- SET 1: NORMAL ----
//  U = 200/1000 + 400/1500 + 900/3000 = 0.20 + 0.27 + 0.30 = 0.77
//  The CPU has spare time, every task meets its deadline.
#define CONFIG_NAME "NORMAL"
const TaskConfig TASKS[] = {
  //  name    priority  periodMs  workMs  ledPin
  { "HIGH",   3,        1000,     200,    8  },   // red LED
  { "MED",    2,        1500,     400,    9  },   // yellow LED
  { "LOW",    1,        3000,     900,    10 },   // green LED
};

#elif CONFIG_SET == 2
// ---- SET 2: OVERLOAD DEMO ----
//  U = 450/1000 + 900/2000 + 600/3000 = 0.45 + 0.45 + 0.20 = 1.10  (> 1!)
//  HIGH + MED alone use 90% of the CPU. LOW gets only the ~10% left, but
//  needs 20%. Result:
//    - HIGH and MED still meet their deadlines (priority protects them).
//      MED worst case: 900 + 2 x 450 (two HIGH jobs) = 1800 ms < 2000 ms.
//      (10% safety margin, because the Uno's tick is not exactly accurate.)
//    - LOW is STARVED: it misses every deadline, its waiting jobs (Pend)
//      keep growing, and its response time keeps getting longer.
//    - The Idle task never runs (CPU is 100% busy).
#define CONFIG_NAME "OVERLOAD"
const TaskConfig TASKS[] = {
  //  name    priority  periodMs  workMs  ledPin
  { "HIGH",   3,        1000,     450,    8  },   // red LED
  { "MED",    2,        2000,     900,    9  },   // yellow LED
  { "LOW",    1,        3000,     600,    10 },   // green LED
};

#else
#error "CONFIG_SET must be 1 or 2"
#endif

// Number of tasks is calculated automatically from the table size.
const uint8_t NUM_TASKS = sizeof(TASKS) / sizeof(TASKS[0]);

// ----------------------------------------------------------------------------
//  3. SHARED STATE (kept very small to save RAM)
// ----------------------------------------------------------------------------
#define NO_TASK 0xFF

// The kinds of scheduling events we log to Serial.
// (Defined here, before any function, because the Arduino IDE adds
//  function declarations near the top of the file and they need this type.)
enum Event : uint8_t { EV_RELEASE, EV_START, EV_PREEMPT, EV_RESUME, EV_FINISH,
                       EV_MISS };

// Index (row in TASKS[]) of the task that is using the CPU right now,
// or NO_TASK if no task is working (the CPU is idle).
volatile uint8_t runningTask = NO_TASK;

// Tick count when the scheduler starts. All tasks use it as their first
// release time, so all tasks are released TOGETHER at time 0.
// (This is the "critical instant": the worst case for low-priority tasks.)
TickType_t startTick = 0;

// millis() value at start, so log times begin at 0.
uint32_t startMs = 0;

// Per-task counters and statistics (one entry per row of the config table).
struct TaskState {
  uint16_t releases;   // how many jobs have been released (and logged)
  uint16_t runs;       // how many jobs have finished
  uint16_t misses;     // how many finished jobs missed their deadline
  uint32_t avgUs;      // average response time (microseconds)
  uint32_t maxUs;      // maximum response time (microseconds)
};
TaskState state[NUM_TASKS];

// Last tick value the release checker has looked at, and when (micros).
// lastSeenTick starts at portMAX_DELAY so that tick 0 is treated as "new".
TickType_t lastSeenTick = portMAX_DELAY;
uint32_t   lastCheckUs  = 0;

// --- Tick-to-microseconds conversion (see section 5) ---
// calTick/calUs : the most recent tick change we saw "live", and its micros().
// refTick/refUs : an older such point, used to measure the real tick length.
// usPerTick     : real length of one tick in microseconds (measured).
TickType_t calTick = 0;
uint32_t   calUs   = 0;
TickType_t refTick = 0;
uint32_t   refUs   = 0;
float      usPerTick = portTICK_PERIOD_MS * 1000.0;   // first guess: 16 ms

// millis() when the last summary table was printed.
uint32_t lastSummaryMs = 0;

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

// a - b as a signed number. Works even when the tick counter wraps
// around back to 0 (TickType_t is 16-bit on the Uno).
int32_t tickDiff(TickType_t a, TickType_t b) {
  if (sizeof(TickType_t) == 2) return (int16_t)(a - b);
  return (int32_t)(a - b);
}

// True if tick "now" is at or after tick "t".
bool tickReached(TickType_t now, TickType_t t) {
  return tickDiff(now, t) >= 0;
}

// ----------------------------------------------------------------------------
//  5. CONVERTING TICKS TO MICROSECONDS
// ----------------------------------------------------------------------------
//  Problem: FreeRTOS releases tasks on TICKS. On the Uno the tick comes from
//  the watchdog timer, which has its own slow oscillator and is NOT exactly
//  15 ms (often ~16 ms). But micros() comes from the 16 MHz crystal.
//  To get the release time in micros(), we:
//    1. Watch the tick counter. When it changes and we looked at it less
//       than 1.5 ms ago, we know the exact micros() of that tick change.
//    2. From two such points far apart, we measure the real tick length
//       (usPerTick).
//    3. Release time of tick T = calUs + (T - calTick) * usPerTick.
// ----------------------------------------------------------------------------
void updateCalibration(TickType_t now, uint32_t us) {
  calTick = now;
  calUs   = us;
  TickType_t span = now - refTick;
  if (span >= 64) {                       // far enough apart to be accurate
    usPerTick = (float)(us - refUs) / span;
  }
  if (span >= 4096) {                     // move the old point forward, so
    refTick = now;                        // the tick counter can never wrap
    refUs   = us;                         // between the two points
  }
}

// Read usPerTick safely. (A float is 4 bytes; the 8-bit CPU reads it in
// pieces, so another task must not change it in the middle of reading.)
float getUsPerTick() {
  taskENTER_CRITICAL();
  float upt = usPerTick;
  taskEXIT_CRITICAL();
  return upt;
}

// micros() value at which tick T started.
uint32_t tickToUs(TickType_t T) {
  taskENTER_CRITICAL();                   // read the values as one set
  TickType_t ct  = calTick;
  uint32_t   cu  = calUs;
  float      upt = usPerTick;
  taskEXIT_CRITICAL();
  return cu + (int32_t)(tickDiff(T, ct) * upt);
}

// Deadline (= period) of task i in microseconds of real time.
uint32_t deadlineUs(uint8_t i) {
  return (uint32_t)(periodTicks(i) * getUsPerTick());
}

// ----------------------------------------------------------------------------
//  6. SERIAL LOGGING
// ----------------------------------------------------------------------------
//  Many tasks print, and a higher-priority task can preempt a lower one in
//  the middle of a line. To keep lines from mixing together, we SUSPEND THE
//  SCHEDULER while printing one line (vTaskSuspendAll). Interrupts still
//  work, so Serial can still send. Then we resume (xTaskResumeAll), and any
//  task switch that was waiting happens right away.
//  Note: printing costs a little CPU time for the task that prints.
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

// Print microseconds as milliseconds with 1 decimal, e.g. 203456 -> "203.4".
// width = total characters (right-aligned).
void printMs(uint32_t us, uint8_t width) {
  printPadded(us / 1000, width - 2);
  Serial.print('.');
  Serial.print((us % 1000) / 100);
}

// Print a task name padded to 5 characters so the columns line up.
void printName(uint8_t task) {
  const char *n = TASKS[task].name;
  Serial.print(n);
  for (uint8_t len = strlen(n); len < 5; len++) Serial.print(' ');
}

// One log line, e.g.  "[  1000] LOW  preempted by HIGH"
//  value = job number for RELEASE/START/FINISH/MISS,
//          index of the preempting task for PREEMPT.
//  us    = response time for FINISH/MISS (unused for other events).
void logEvent(uint8_t task, Event ev, uint16_t value, uint32_t us) {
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
      Serial.print(state[task].runs);
      Serial.print(F("  R="));
      printMs(us, 3);
      Serial.println(F(" ms"));
      break;
    case EV_MISS:
      Serial.print(F("*** DEADLINE MISS job "));
      Serial.print(value);
      Serial.print(F(": R="));
      printMs(us, 3);
      Serial.print(F(" > D="));
      printMs(deadlineUs(task), 3);
      Serial.println(F(" ms"));
      break;
  }
  xTaskResumeAll();                        // allow task switches again
}

// ----------------------------------------------------------------------------
//  7. RELEASE CHECKER (+ tick calibration)
// ----------------------------------------------------------------------------
//  A task cannot print "I am released" by itself if a higher-priority task
//  is using the CPU at that moment (the released task is READY, not RUNNING).
//  So whoever IS running (a task in its work loop, or the Idle task) calls
//  this function often. When the tick count changes, it checks every task:
//  if a task's next release tick has arrived, it prints "released".
//  It also feeds the tick calibration (section 5).
// ----------------------------------------------------------------------------
void checkReleases() {
  taskENTER_CRITICAL();
  uint32_t   us   = micros();
  TickType_t now  = xTaskGetTickCount();
  uint32_t   prevCheckUs = lastCheckUs;
  lastCheckUs = us;
  bool changed = (now != lastSeenTick);
  // A "live" tick change: the tick moved by exactly 1 and we looked at it
  // less than 1.5 ms ago, so "us" is within 1.5 ms of the real tick change.
  if (changed && (TickType_t)(now - lastSeenTick) == 1 &&
      (us - prevCheckUs) < 1500) {
    updateCalibration(now, us);
  }
  taskEXIT_CRITICAL();

  if (!changed) return;                    // nothing new, fast exit

  vTaskSuspendAll();                       // only one caller at a time
  now = xTaskGetTickCount();
  if (now != lastSeenTick) {
    lastSeenTick = now;
    for (uint8_t i = 0; i < NUM_TASKS; i++) {
      // "while" (not "if"), in case more than one release was missed.
      while (tickReached(now, releaseTickOf(i, state[i].releases))) {
        state[i].releases++;
        logEvent(i, EV_RELEASE, state[i].releases, 0);
      }
    }
  }
  xTaskResumeAll();
}

// ----------------------------------------------------------------------------
//  8. SUMMARY TABLE
// ----------------------------------------------------------------------------
//  Columns:
//    Rel  = jobs released      Runs = jobs finished
//    Pend = jobs released but not finished yet (waiting or running)
//    Miss = finished jobs whose response time was bigger than the deadline
//    AvgR / MaxR = average / maximum response time in ms
//  Each row is printed with the scheduler suspended (like a log line), so a
//  task is never blocked for more than one line.
// ----------------------------------------------------------------------------
void printSummary() {
  vTaskSuspendAll();
  Serial.println();
  Serial.print(F("=========== SUMMARY at t="));
  Serial.print(millis() - startMs);
  Serial.print(F(" ms  (1 tick = "));
  Serial.print((uint32_t)getUsPerTick());
  Serial.println(F(" us) ==========="));
  Serial.println(F("Task Prio Period   Rel  Runs  Pend  Miss  AvgR(ms)  MaxR(ms)"));
  xTaskResumeAll();

  for (uint8_t i = 0; i < NUM_TASKS; i++) {
    vTaskSuspendAll();
    TaskState s = state[i];                // copy, so the row is consistent
    printName(i);
    printPadded(TASKS[i].priority, 4);
    printPadded(TASKS[i].periodMs, 7);
    printPadded(s.releases, 6);
    printPadded(s.runs, 6);
    printPadded(s.releases - s.runs, 6);
    printPadded(s.misses, 6);
    if (s.runs > 0) {
      printMs(s.avgUs, 10);
      printMs(s.maxUs, 10);
    } else {
      Serial.print(F("         -         -"));   // never finished a job
    }
    Serial.println();
    xTaskResumeAll();
  }

  vTaskSuspendAll();
  Serial.println(F("============================================================"));
  Serial.println();
  xTaskResumeAll();
}

// Print the summary if it is time.
//  Normally only the Idle task prints it (fromIdle = true), so the table
//  does not steal time from a working task. But if the CPU is so busy that
//  Idle never runs (overload), a task prints it when it is very late.
void maybePrintSummary(bool fromIdle) {
  uint32_t waitMs = fromIdle ? SUMMARY_EVERY_MS : 2UL * SUMMARY_EVERY_MS;
  bool mine = false;
  taskENTER_CRITICAL();                    // only ONE caller may print it
  if (millis() - lastSummaryMs >= waitMs) {
    lastSummaryMs = millis();
    mine = true;
  }
  taskEXIT_CRITICAL();
  if (mine) printSummary();
}

// ----------------------------------------------------------------------------
//  9. HELPER: mark task "me" as the one running on the CPU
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
  if (prev != NO_TASK) logEvent(prev, EV_PREEMPT, me, 0);
  if (resuming)        logEvent(me, EV_RESUME, 0, 0);
}

// ----------------------------------------------------------------------------
//  10. HELPER: simulate work by BURNING CPU (not sleeping!)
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
    maybePrintSummary(false);  // only if Idle has not printed it for too long
    delayMicroseconds(1000);   // 1 ms of pure CPU work
  }
}

// ----------------------------------------------------------------------------
//  11. RECORD RESPONSE TIME OF A FINISHED JOB
// ----------------------------------------------------------------------------
//  Average uses the "running average" formula, so we never need a big sum
//  that could overflow:   avg = avg + (R - avg) / n
// ----------------------------------------------------------------------------
void recordResponse(uint8_t me, uint16_t job, uint32_t responseUs) {
  TaskState &s = state[me];
  bool missed = responseUs > deadlineUs(me);

  taskENTER_CRITICAL();                    // summary must not see half-updates
  s.runs++;
  s.avgUs = (uint32_t)((int32_t)s.avgUs +
                       ((int32_t)responseUs - (int32_t)s.avgUs) / (int32_t)s.runs);
  if (responseUs > s.maxUs) s.maxUs = responseUs;
  if (missed) s.misses++;
  taskEXIT_CRITICAL();

  logEvent(me, EV_FINISH, job, responseUs);
  if (missed) logEvent(me, EV_MISS, job, responseUs);
}

// ----------------------------------------------------------------------------
//  12. THE PERIODIC TASK (one function, shared by ALL tasks)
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
    // lastRelease is the tick at which THIS job was released.
    uint16_t job = state[me].runs + 1;                 // job number (1, 2, ...)

    checkReleases();                // make sure my "released" line is printed
    markRunning(me, false);         // take the CPU (logs who I preempted)
    logEvent(me, EV_START, job, 0);

    burnCpu(me, TASKS[me].workMs);  // do the work (can be preempted)

    // Job finished: turn my LED off and mark the CPU as free.
    taskENTER_CRITICAL();
    digitalWrite(TASKS[me].ledPin, LOW);
    runningTask = NO_TASK;
    taskEXIT_CRITICAL();

    // Response time R = finish time - release time.
    uint32_t finishUs  = micros();
    uint32_t releaseUs = tickToUs(lastRelease);
    recordResponse(me, job, finishUs - releaseUs);

    // Sleep until the next release time (lastRelease + period).
    // vTaskDelayUntil keeps a fixed period, no matter how long the job took.
    // If the next release time has ALREADY passed (the job was late), it
    // returns at once, so the late job's successor starts immediately.
    vTaskDelayUntil(&lastRelease, periodTicks(me));
  }
}

// ----------------------------------------------------------------------------
//  13. HELPER: print the config table (so we can check it in Serial Monitor)
// ----------------------------------------------------------------------------
void printConfigTable() {
  Serial.println(F("=== Priority-Based Scheduler OS ==="));
  Serial.print(F("Config set: "));
  Serial.println(F(CONFIG_NAME));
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
  if (uPercent > 100) {
    Serial.println(F("WARNING: U > 100% -> CPU overloaded, deadline misses expected!"));
  }
}

// ----------------------------------------------------------------------------
//  14. SETUP: runs once at power-on / reset
// ----------------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);

  // Set every LED pin from the table as OUTPUT and do a quick LED test:
  // each LED turns on for 300 ms, one after another.
  // IMPORTANT: we must NOT use delay() here. The Arduino_FreeRTOS library
  // replaces delay() with vTaskDelay(), and vTaskDelay() hangs if it is
  // called before the scheduler has started. So we wait with a simple
  // busy loop on millis() instead.
  for (uint8_t i = 0; i < NUM_TASKS; i++) {
    pinMode(TASKS[i].ledPin, OUTPUT);
    digitalWrite(TASKS[i].ledPin, HIGH);
    uint32_t t0 = millis();
    while (millis() - t0 < 300) { }        // wait 300 ms (busy wait)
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
  // Tick 0 starts when the scheduler starts, right after setup() returns,
  // so "now" is our first calibration point (tick 0 <-> micros()).
  startTick     = xTaskGetTickCount();
  startMs       = millis();
  lastSummaryMs = startMs;
  calTick = refTick = startTick;
  calUs   = refUs   = micros();
  lastCheckUs = calUs;
  // The Arduino_FreeRTOS library starts the scheduler by itself after setup().
}

// ----------------------------------------------------------------------------
//  15. LOOP: with Arduino_FreeRTOS, loop() runs inside the Idle task
//      (the lowest priority). It runs only when no task needs the CPU.
//      It must never block. Here it keeps checking for releases (so a
//      release that happens while the CPU is idle is still logged), and it
//      prints the summary table when it is time.
// ----------------------------------------------------------------------------
void loop() {
  checkReleases();
  maybePrintSummary(true);
}
