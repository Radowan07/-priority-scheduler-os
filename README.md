# Priority-Based Scheduler OS

**Course:** CSE-3632 Operating Systems
**Platform:** Arduino Uno (ATmega328P, 2 KB RAM) + Arduino_FreeRTOS

## Project description

This project shows **fixed-priority preemptive scheduling** running on real hardware.
Three periodic tasks (HIGH, MEDIUM and LOW priority) run on an Arduino Uno under
FreeRTOS. Each task:

- is **released** every *period* milliseconds,
- does some **work** by keeping the CPU busy for *workMs* milliseconds (a busy loop, not `delay()`, so it can be preempted),
- turns its **LED on** while it is working.

A higher-priority task can **preempt** (interrupt) a lower-priority task at any
time, and you can see this happen on the LEDs. The system also logs scheduling
events to the Serial Monitor, measures response times, detects deadline misses
(deadline = period), and prints a summary table every few seconds.

All task parameters are kept in **one config table** at the top of the sketch.
If you change the table, you run a different task set. No other code needs to change.

## Hardware and wiring

| Task priority | LED colour | Arduino pin | Resistor | LED cathode (short leg) |
|---------------|------------|-------------|----------|-------------------------|
| HIGH          | Red        | D8          | 220 Ω    | GND                     |
| MEDIUM        | Yellow     | D9          | 220 Ω    | GND                     |
| LOW           | Green      | D10         | 220 Ω    | GND                     |

Wiring for each LED: `Pin → 220 Ω resistor → LED anode (long leg) → LED cathode (short leg) → GND`

The USB cable gives power, uploads the sketch, and carries the Serial log.

## Software setup

### 1. Install Arduino IDE
Download Arduino IDE 2.x from <https://www.arduino.cc/en/software> and install it.

### 2. Install the Arduino_FreeRTOS library
1. Open Arduino IDE.
2. Go to **Sketch → Include Library → Manage Libraries…** (or click the Library icon on the left).
3. Search for **`FreeRTOS`**.
4. Install **"FreeRTOS" by Richard Barry / Phillip Stevens (feilipu)**. The header it provides is `Arduino_FreeRTOS.h`.

### 3. Open and upload the sketch
1. Open `OS_project.ino` in Arduino IDE. (The sketch file name matches the folder name `OS_project`, as Arduino IDE requires.)
2. Select **Tools → Board → Arduino AVR Boards → Arduino Uno**.
3. Select **Tools → Port →** the COM port of your Uno (e.g. `COM3`).
4. Click **Upload** (→ arrow).
5. Open **Tools → Serial Monitor** and set the speed to **115200 baud**.

## Task config table

This table is at the top of `OS_project.ino`:

| Name | Priority | Period (ms) | Work (ms) | LED pin |
|------|----------|-------------|-----------|---------|
| HIGH | 3        | 1000        | 200       | 8       |
| MED  | 2        | 1500        | 400       | 9       |
| LOW  | 1        | 3000        | 900       | 10      |

- Bigger priority number = more important task.
- Deadline = period.
- CPU utilization U = Σ (work / period) ≈ 0.20 + 0.27 + 0.30 = **0.77** (77 %). The sketch prints `~76%` because it uses integer math, which rounds down.

Note: on the Uno, the FreeRTOS tick is about 15 ms (it uses the watchdog timer), so
time is counted in ticks of about 15 ms.

## What the LEDs mean

- **Exactly one LED is on** = that task is using the CPU right now.
- **All LEDs off** = the CPU is idle (only the FreeRTOS Idle task is running).
- If a lit LED **goes dark before its work is done** and a higher-priority LED lights up, that is **preemption**. The paused task's LED lights again when it resumes.

All tasks are released together at time 0 (the "critical instant"), so right after a reset you see:
red (HIGH) → yellow (MED) → green (LOW), with green interrupted by red.

## Serial log (115200 baud)

Every scheduling event is printed with a time stamp (ms since start):

| Event       | Meaning                                                          |
|-------------|------------------------------------------------------------------|
| `released`  | The job's release time arrived; the task is now READY            |
| `started`   | The job got the CPU for the first time (now RUNNING)             |
| `preempted` | A higher-priority task took the CPU from this unfinished job     |
| `resumed`   | The job got the CPU back after being preempted                   |
| `finished`  | The job's work is done; `runs` = how many jobs this task has run |

Example (times are approximate):

```
[     0] HIGH released  job 1
[     0] MED  released  job 1
[     0] LOW  released  job 1
[     0] HIGH started   job 1
[   203] HIGH finished  job 1  runs=1
[   205] MED  started   job 1
[   610] MED  finished  job 1  runs=1
[   612] LOW  started   job 1
[  1000] HIGH released  job 2
[  1000] LOW  preempted by HIGH
[  1001] HIGH started   job 2
[  1204] HIGH finished  job 2  runs=2
[  1205] LOW  resumed
```

How it works:
- A released task may not get the CPU right away (a higher-priority task may be running). So the task that **is** running (or the Idle task) checks the tick count all the time and prints `released` for any task whose release time has come.
- `preempted` is printed when a task takes the CPU while another task's job is still unfinished.
- While one line is printed, the scheduler is suspended (`vTaskSuspendAll`), so lines from different tasks never get mixed. Printing uses a little CPU time, so the times are a few ms later than in an ideal schedule.

## Response time, deadlines and the summary table

**Response time** of a job: `R = finish time − release time`, measured with `micros()`.
Each task keeps:
- the **average** R, using a running average `avg = avg + (R − avg) / n` so no big sum can overflow,
- the **maximum** R,
- the number of **deadline misses**. The deadline is equal to the period, and a job misses it if `R > D`.

Every finished job prints its R, and a miss prints an extra line:

```
[  2410] LOW  finished  job 1  runs=1  R=2405.3 ms
[  9120] LOW  *** DEADLINE MISS job 3: R=3402.1 > D=3168.0 ms
```

**Summary table:** this is printed every `SUMMARY_EVERY_MS` (10 s) by the Idle task, so it does not take time away from working tasks. If the CPU is so busy that Idle never runs, a task prints the table after 20 s instead.

```
=========== SUMMARY at t=10003 ms  (1 tick = 16012 us) ===========
Task Prio Period   Rel  Runs  Pend  Miss  AvgR(ms)  MaxR(ms)
HIGH    3   1000    10    10     0     0     205.1     212.4
MED     2   1500     7     7     0     0     512.9     622.0
LOW     1   3000     4     3     1     0    2401.7    2410.3
============================================================
```

| Column | Meaning |
|---|---|
| Rel / Runs | jobs released / jobs finished |
| Pend | jobs released but not finished yet (waiting or running) |
| Miss | finished jobs with R > deadline |
| AvgR / MaxR | average / maximum response time (ms) |

**Why "1 tick = ... us"?** FreeRTOS on the Uno makes its tick from the **watchdog timer**. The watchdog runs on its own slow oscillator, so one tick is not exactly 15 ms (it is often about 16 ms). `micros()` uses the 16 MHz crystal. To turn a release tick into a `micros()` time, the program watches when the tick count changes and measures how long one tick really is. Because of this, real periods are a little longer than the numbers in the table (e.g. about 1056 ms instead of 1000 ms). The deadline `D` is the real period, measured in the same way.

## Overload demo (switching configs)

The sketch has **two task sets**. Pick one with `CONFIG_SET` near the top of `OS_project.ino`:

```cpp
#define CONFIG_SET        1     // 1 = NORMAL, 2 = OVERLOAD
```

Change the number, click **Upload**, and open Serial Monitor again. The first lines show which set is running (`Config set: OVERLOAD`).

| Set | Name     | HIGH (period/work) | MED (period/work) | LOW (period/work) | U      |
|-----|----------|--------------------|-------------------|-------------------|--------|
| 1   | NORMAL   | 1000 / 200         | 1500 / 400        | 3000 / 900        | ≈ 0.77 |
| 2   | OVERLOAD | 1000 / 500         | 2000 / 900        | 3000 / 600        | ≈ 1.15 |

**What happens in OVERLOAD (set 2):**
- U > 1, so the CPU cannot finish all the work. The sketch prints a `WARNING: U > 100%` line at start.
- HIGH and MED together use about 95 % of the CPU. Because they have higher priority, they **still meet their deadlines**. MED's worst case is 900 + 2 × 500 = 1900 ms, which is less than its 2000 ms deadline.
- **LOW starves.** It gets only the few percent of CPU that is left, but needs 20 %.
  - The green LED is on very rarely.
  - Every LOW job prints `*** DEADLINE MISS`.
  - In the summary, LOW's **Pend** keeps growing and its **AvgR / MaxR** keep increasing.
- The Idle task never runs, so a task prints the summary table instead, about every 20 s instead of every 10 s.

To try your own task set, add a new `#elif CONFIG_SET == 3` block with its own table. No other code needs to change.

## Project files

| File             | Purpose                                     |
|------------------|---------------------------------------------|
| `OS_project.ino` | The complete sketch (config table + tasks)  |
| `README.md`      | This document                               |

## Progress

- [x] Step 1: Project skeleton and config table
- [x] Step 2: Three periodic FreeRTOS tasks with LED blinking
- [x] Step 3: Serial logging of release / start / preempt / finish
- [x] Step 4: Response time, deadline-miss detection, summary table
- [x] Step 5: Overload demo config
- [ ] Step 6: Expected results and "How priority affects execution"
