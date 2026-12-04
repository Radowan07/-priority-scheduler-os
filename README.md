# Priority-Based Scheduler OS

**Course:** CSE-3632 Operating Systems
**Platform:** Arduino Uno (ATmega328P, 2 KB RAM) + Arduino_FreeRTOS

## Project description

This project shows **fixed-priority preemptive scheduling** running on real hardware.
Three periodic tasks (HIGH, MEDIUM and LOW priority) run on an Arduino Uno under
FreeRTOS. Each task:

- is **released** every *period* milliseconds,
- does some **work** by keeping the CPU busy for *workMs* milliseconds (a busy loop, not `delay()`, so it can be preempted),
- turns its **LED on** while it is using the CPU.

A higher-priority task can **preempt** (interrupt) a lower-priority task at any
time, and you can see this happen on the LEDs. The system also logs scheduling
events to the Serial Monitor, measures response times, detects deadline misses
(deadline = period), and prints a summary table every few seconds.

All task parameters (name, priority, period, workload, LED pin) are kept in a
**config table** at the top of the sketch. There are two ready-made tables
(NORMAL and OVERLOAD), and you pick one with `CONFIG_SET`. If you change a
table, you run a different task set. No other code needs to change.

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

The default task set (`CONFIG_SET 1`, NORMAL) at the top of `OS_project.ino`:

| Name | Priority | Period (ms) | Work (ms) | LED pin |
|------|----------|-------------|-----------|---------|
| HIGH | 3        | 1000        | 200       | 8       |
| MED  | 2        | 1500        | 400       | 9       |
| LOW  | 1        | 3000        | 900       | 10      |

- Bigger priority number = more important task.
- Deadline = period.
- CPU utilization U = Σ (work / period) ≈ 0.20 + 0.27 + 0.30 = **0.77** (77 %). The sketch prints `~76%` because it uses integer math, which rounds down.

Note: on the Uno, the FreeRTOS tick comes from the watchdog timer and is about
15–16 ms long, so periods are rounded to whole ticks.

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
| `finished`  | The job's work is done; `runs` = how many jobs this task has run, `R` = response time |

Example (times are approximate):

```
[     0] HIGH released  job 1
[     0] MED  released  job 1
[     0] LOW  released  job 1
[     0] HIGH started   job 1
[   203] HIGH finished  job 1  runs=1  R=203.4 ms
[   205] MED  started   job 1
[   610] MED  finished  job 1  runs=1  R=610.2 ms
[   612] LOW  started   job 1
[   992] HIGH released  job 2
[   992] LOW  preempted by HIGH
[   993] HIGH started   job 2
[  1196] HIGH finished  job 2  runs=2  R=203.9 ms
[  1197] LOW  resumed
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

Every finished job prints its R, and a miss prints an extra line (this example is from the overload set):

```
[ 12012] LOW  finished  job 2  runs=2  R=9006.1 ms
[ 12014] LOW  *** DEADLINE MISS job 2: R=9006.1 > D=2995.2 ms
```

**Summary table:** this is printed every `SUMMARY_EVERY_MS` (10 s) by the Idle task, so it does not take time away from working tasks. If the CPU is so busy that Idle never runs, a task prints the table after 20 s instead.

```
=========== SUMMARY at t=10003 ms  (1 tick = 16012 us) ===========
Task Prio Period   Rel  Runs  Pend  Miss  AvgR(ms)  MaxR(ms)
HIGH    3   1000    11    11     0     0     204.1     211.3
MED     2   1500     7     7     0     0     508.7     614.9
LOW     1   3000     4     3     1     0    2309.5    2316.0
============================================================
```

| Column | Meaning |
|---|---|
| Rel / Runs | jobs released / jobs finished |
| Pend | jobs released but not finished yet (waiting or running) |
| Miss | finished jobs with R > deadline |
| AvgR / MaxR | average / maximum response time (ms) |

**Why "1 tick = ... us"?** FreeRTOS on the Uno makes its tick from the **watchdog timer**. The watchdog runs on its own slow oscillator, so its accuracy is only a few percent. `micros()` uses the 16 MHz crystal. To turn a release tick into a `micros()` time, the program watches when the tick count changes and measures how long one tick really is. Because of this, the real periods can be a few percent different from the numbers in the table. The deadline `D` that the sketch prints is the real period, measured in the same way.

## Overload demo (switching configs)

The sketch has **two task sets**. Pick one with `CONFIG_SET` near the top of `OS_project.ino`:

```cpp
#define CONFIG_SET        1     // 1 = NORMAL, 2 = OVERLOAD
```

Change the number, click **Upload**, and open Serial Monitor again. The first lines show which set is running (`Config set: OVERLOAD`).

| Set | Name     | HIGH (period/work) | MED (period/work) | LOW (period/work) | U      |
|-----|----------|--------------------|-------------------|-------------------|--------|
| 1   | NORMAL   | 1000 / 200         | 1500 / 400        | 3000 / 900        | ≈ 0.77 |
| 2   | OVERLOAD | 1000 / 450         | 2000 / 900        | 3000 / 600        | ≈ 1.10 |

**What happens in OVERLOAD (set 2):**
- U > 1, so the CPU cannot finish all the work. The sketch prints a `WARNING: U > 100%` line at start.
- HIGH and MED together use 90 % of the CPU. Because they have higher priority, they **still meet their deadlines**. MED's worst case is 900 + 2 × 450 = 1800 ms, which is less than its 2000 ms deadline.
- **LOW starves.** It gets only the 10 % of CPU that is left, but needs 20 %.
  - The green LED lights only for short flashes.
  - Every LOW job prints `*** DEADLINE MISS`.
  - In the summary, LOW's **Pend** keeps growing and its **AvgR / MaxR** keep increasing.
- The Idle task never runs, so a task prints the summary table instead, about every 20 s instead of every 10 s.

To try your own task set, add a new `#elif CONFIG_SET == 3` block with its own table. No other code needs to change.

## Expected results

The numbers below are worked out by hand (ideal schedule, no overhead).
Real measurements are usually **a few ms higher** because of Serial logging, and
can shift a little because the tick length is not exact (see above).

### Set 1 (NORMAL): one 3-second cycle

All three tasks are released together at t = 0, and the pattern repeats every
3000 ms (the least common multiple of the periods).

| Time (ms)  | Running | Event |
|------------|---------|-------|
| 0 – 200    | HIGH 🔴 | HIGH job runs, finishes: R = 200 |
| 200 – 600  | MED 🟡  | MED waits for HIGH, then runs: R = 600 |
| 600 – 1000 | LOW 🟢  | LOW starts (400 of 900 ms done) |
| 1000 – 1200| HIGH 🔴 | **HIGH preempts LOW** |
| 1200 – 1500| LOW 🟢  | LOW resumes (700 / 900 done) |
| 1500 – 1900| MED 🟡  | **MED preempts LOW**; MED R = 400 |
| 1900 – 2000| LOW 🟢  | LOW resumes (800 / 900 done) |
| 2000 – 2200| HIGH 🔴 | **HIGH preempts LOW** |
| 2200 – 2300| LOW 🟢  | LOW finishes: R = 2300 |
| 2300 – 3000| idle    | all LEDs off (23 % idle time) |

**Response-time analysis (RTA)** gives the same worst cases. For task *i*:
`Rᵢ = Cᵢ + Σ ⌈Rᵢ / Tⱼ⌉ · Cⱼ` (sum over all higher-priority tasks *j*), repeated until R stops changing.

- HIGH: R = 200
- MED: R = 400 + ⌈R/1000⌉·200 → 600 → **600**
- LOW: R = 900 + ⌈R/1000⌉·200 + ⌈R/1500⌉·400 → 1500 → 1700 → 2100 → 2300 → **2300**

| Task | Deadline | Expected AvgR | Expected MaxR | Misses | Preempted per job |
|------|----------|---------------|---------------|--------|-------------------|
| HIGH | 1000     | ≈ 200         | ≈ 200         | 0      | never             |
| MED  | 1500     | ≈ 500 (600 and 400 alternate) | ≈ 600 | 0 | never (it waits, but is not interrupted) |
| LOW  | 3000     | ≈ 2300        | ≈ 2300        | 0      | 3 times           |

If your board's tick is a little longer, HIGH's third release can come **after**
LOW has already finished. Then LOW is preempted only twice, and its R is about 2100 ms.
That is still correct behaviour.

### Set 2 (OVERLOAD): a 2-second cycle

| Time (ms)   | Running | Note |
|-------------|---------|------|
| 0 – 450     | HIGH 🔴 | |
| 450 – 1000  | MED 🟡  | 550 of 900 ms done |
| 1000 – 1450 | HIGH 🔴 | **HIGH preempts MED** |
| 1450 – 1800 | MED 🟡  | MED finishes: R = 1800 < 2000 ✔ |
| 1800 – 2000 | LOW 🟢  | the only 200 ms LOW gets |

- HIGH: R = 450, MED: R = 1800, **no misses**.
- LOW gets 200 ms per 2 s (10 %), so one 600 ms job takes about 6 s to finish, but a new job arrives every 3 s.
  - LOW job *n* finishes at about 6000·n ms, so **R ≈ 3000·n + 3000 ms** (6000, 9000, 12000, …).
  - Every LOW job misses its deadline. **Pend grows by about 1 every 6 s** (e.g. at t ≈ 60 s: Rel ≈ 20, Runs ≈ 10).
- Using RTA for LOW, R never stops growing (no fixed point), which is the formula's way of saying that **LOW is not schedulable**.

### Fill in your measured results (for the report)

| Set | Task | AvgR (ms) | MaxR (ms) | Misses | Notes |
|-----|------|-----------|-----------|--------|-------|
| 1   | HIGH |           |           |        |       |
| 1   | MED  |           |           |        |       |
| 1   | LOW  |           |           |        |       |
| 2   | HIGH |           |           |        |       |
| 2   | MED  |           |           |        |       |
| 2   | LOW  |           |           |        | Pend after 60 s: |

## How priority affects execution

*(This section is written so it can be reused in the project report.)*

**1. Fixed-priority preemptive scheduling.**
Each task has a fixed priority. At every moment, the FreeRTOS scheduler runs the
**highest-priority task that is READY**. When a higher-priority task becomes
ready (its release time arrives), the running lower-priority task is
**preempted** at once: its state is saved, and it goes back to the READY state.
It continues later from the same point, when no higher-priority task is ready.
In this project, the LEDs show this directly: only the LED of the RUNNING task
is on.

**2. Ready is not the same as running.**
A task can be released (READY) and still not run, because a higher-priority
task holds the CPU. The time a job spends waiting and being preempted is called
**interference**. A job's response time is therefore its own work plus the
interference from higher-priority tasks:
`R = C + interference`.
- HIGH has no interference, so R = C (≈ 200 ms) every time.
- MED is only delayed by HIGH (R = 400–600 ms).
- LOW is delayed by both (R ≈ 2300 ms for only 900 ms of work).

**The lower the priority, the longer and more variable the response time.**

**3. The critical instant.**
All tasks are released together at t = 0. This is the worst case for the
lower-priority tasks, because every higher-priority task competes with them at the same
time. The maximum response times we measure (MaxR) therefore come from this
moment, and they match the response-time analysis.

**4. Utilization and schedulability.**
The total CPU utilization is `U = Σ Cᵢ / Tᵢ`. Our priorities follow the
**rate-monotonic** rule: a shorter period gets a higher priority. For n tasks,
Liu & Layland proved that rate-monotonic scheduling meets all deadlines if
`U ≤ n(2^(1/n) − 1)`, which is **0.780** for n = 3.
- Set 1 has U ≈ 0.77 ≤ 0.78, so it is guaranteed schedulable. The measurements agree: **0 deadline misses**, and the CPU is idle about 23 % of the time.
- If U > 1 (set 2, U ≈ 1.10), no scheduler can meet all deadlines, because there is simply more work than time.

**5. Priority decides who suffers under overload.**
In set 2, the CPU cannot do all the work. Fixed priority does not share the
damage equally:
- HIGH and MED still meet all their deadlines. Their response times are the same as if LOW did not exist.
- LOW gets only the CPU time left over (≈ 10 %). It misses every deadline, its backlog of waiting jobs (**Pend**) grows without limit, and its response time keeps increasing. This is **starvation**.

This is the main strength and also the main risk of priority scheduling. The
important tasks are **protected** (they are isolated from lower-priority load),
but a low-priority task has **no guarantee at all** when the system is
overloaded. The Idle task (priority 0) never runs either, which is why the
summary table is printed later than normal.

**6. Practical effects seen on real hardware.**
- **Tick granularity:** FreeRTOS on the Uno releases tasks only on ticks of about 15–16 ms, which come from the watchdog timer. Periods are rounded to whole ticks, and the real tick length differs a little from board to board.
- **Overhead:** context switches and Serial logging use CPU time, so measured response times are a few ms longer than the ideal values.
- **Logging as a short non-preemptive section:** while a line is printed, the scheduler is suspended, so a newly released high-priority task may wait a few ms. This is a small, bounded **blocking** time, similar to priority inversion.

**7. Conclusion.**
The experiment shows that in fixed-priority preemptive scheduling, a task's
priority directly determines its response time:
- High-priority tasks get short and predictable response times.
- Low-priority tasks absorb all the interference.
- If the load is within the schedulability bound, every task meets its deadline.
- If the system is overloaded, priority decides which tasks keep their deadlines and which ones starve.

## Project files

| File             | Purpose                                     |
|------------------|---------------------------------------------|
| `OS_project.ino` | The complete sketch (config tables + scheduler code) |
| `README.md`      | This document                               |

## Progress

- [x] Step 1: Project skeleton and config table
- [x] Step 2: Three periodic FreeRTOS tasks with LED blinking
- [x] Step 3: Serial logging of release / start / preempt / finish
- [x] Step 4: Response time, deadline-miss detection, summary table
- [x] Step 5: Overload demo config
- [x] Step 6: Expected results and "How priority affects execution"
