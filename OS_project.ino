/*
 * ============================================================================
 *  Priority-Based Scheduler OS  (CSE-3632 Operating Systems project)
 * ============================================================================
 *  The program is written in C. All the code is in:
 *    config.h      - task config tables (change ONLY this to run other tasks)
 *    uart.c/.h     - serial port driver (printf -> Serial Monitor)
 *    scheduler.c/.h- tasks, LEDs, logging, measurements
 *
 *  Why is there still a .ino file?
 *    Arduino IDE needs one .ino file to open and build a sketch, and it
 *    always compiles that file as C++. So this file only contains the two
 *    functions Arduino calls, and they just call our C code. (The lines
 *    below are also valid C - no C++ features are used here.)
 *
 *  With Arduino_FreeRTOS: setup() runs once, then the scheduler starts,
 *  and loop() runs inside the FreeRTOS Idle task.
 * ============================================================================
 */
#include "scheduler.h"

void setup(void) { sched_setup(); }
void loop(void)  { sched_idle();  }
