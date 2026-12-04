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
 *    to sleep. While a task is working, its LED is ON. Because the scheduler
 *    is preemptive, a higher-priority task can interrupt a lower one at any
 *    time. You can SEE this on the LEDs.
 *
 *  STEP 1 (this version): only the skeleton.
 *    - The task config table (all task parameters live here, nowhere else).
 *    - setup() prints the table to Serial and tests the LEDs.
 *    - No tasks are created yet (that is Step 2).
 * ============================================================================
 */

#include <Arduino_FreeRTOS.h>

// ----------------------------------------------------------------------------
//  1. GLOBAL SETTINGS
// ----------------------------------------------------------------------------
#define SERIAL_BAUD  115200   // Serial Monitor speed (must match the monitor)

// ----------------------------------------------------------------------------
//  2. TASK CONFIG TABLE   <<< CHANGE ONLY THIS TABLE TO RUN A DIFFERENT TASK SET
// ----------------------------------------------------------------------------
//  name      : short label used in Serial logs
//  priority  : FreeRTOS priority. BIGGER number = MORE important.
//              (0 is the Idle task, so use 1..3. On the Uno the library allows
//               priorities 0..3 by default.)
//  periodMs  : how often the task is released (ms). Deadline = period.
//  workMs    : how long the task burns CPU each time it runs (ms).
//  ledPin    : LED that is ON while the task is working.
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
//  3. HELPER: print the config table (so we can check it in Serial Monitor)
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
//  4. SETUP: runs once at power-on / reset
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

  // TODO (Step 2): create one FreeRTOS task per row of TASKS[].
  // The Arduino_FreeRTOS library starts the scheduler by itself after setup().
}

// ----------------------------------------------------------------------------
//  5. LOOP: with Arduino_FreeRTOS, loop() runs inside the Idle task.
//     It must never block, so we leave it empty.
// ----------------------------------------------------------------------------
void loop() {
  // Nothing here. All work is done by the FreeRTOS tasks.
}
