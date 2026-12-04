/*
 * ============================================================================
 *  scheduler.h  -  public functions of the scheduler (scheduler.c)
 * ============================================================================
 *  The .ino file calls only these two functions.
 *  extern "C" tells the C++ compiler (used for the .ino file) that these
 *  are C functions.
 * ============================================================================
 */
#ifndef SCHEDULER_H
#define SCHEDULER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Called once from setup(): hardware init, print config, create tasks. */
void sched_setup(void);

/* Called again and again from loop(), which runs inside the FreeRTOS
 * Idle task (lowest priority). Must never block. */
void sched_idle(void);

#ifdef __cplusplus
}
#endif

#endif /* SCHEDULER_H */
