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

## Project files

| File             | Purpose                                     |
|------------------|---------------------------------------------|
| `OS_project.ino` | The complete sketch (config table + tasks)  |
| `README.md`      | This document                               |

## Progress

- [x] Step 1: Project skeleton and config table
- [x] Step 2: Three periodic FreeRTOS tasks with LED blinking
- [ ] Step 3: Serial logging of release / start / preempt / finish
- [ ] Step 4: Response time, deadline-miss detection, summary table
- [ ] Step 5: Overload demo config
- [ ] Step 6: Expected results and "How priority affects execution"
