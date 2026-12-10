# tapster — Specification (draft v0.1)

Status: **draft for review**. Nothing here is implemented yet.

tapster is a USB dongle that physically taps a capacitive touchscreen by driving
one or more modified auto-clicker "touch tips". A host (Android head unit,
Linux Pi4, Windows PC) sends commands over a vendor-defined USB HID interface;
the dongle executes all timing-critical work itself and reports µs timestamps
back, so the host can measure touch latency.

The design is **hardware-agnostic**: this spec (the USB protocol and the
capability model) is the product. Each hardware variant is one implementation
of it.

---

## 1. Goals and non-goals

**Goals**

1. Tap a real touchscreen from any OS without a custom driver (HID class).
2. Pulse timing done by the dongle hardware, never bit-banged by the host.
3. Touch-latency measurement:
   - **device-only** (pulse edge → touch-controller INT edge, µs accuracy),
   - **host-correlated** (pulse edge → OS input event, ±0.5 ms on full-speed variants).
4. Several hardware variants behind one protocol, discovered at runtime.
5. Safe by default: no stray touches at boot, no stuck "finger".

**Non-goals**

- Emulating a HID touchscreen/mouse (that injects input into the host, it does
  not touch the panel).
- Moving tips mechanically (X/Y positioning). Each tip is fixed on the panel.

---

## 2. Terminology

| Term | Meaning |
|---|---|
| **tip** | One modified auto-clicker: its electrode + its own MCU |
| **PULSE** | Tip input, active-high. While high, the tip "touches" |
| **ON** | Tip power button, active-low momentary press (~300 ms) |
| **PLAY** | Tip play button, active-low momentary press (~300 ms). Without it the tip MCU sleeps |
| **MCU_PULSE** | The tip MCU's original pulse output (R4 removed), usable as "tip alive" readback |
| **INT** | Touch controller interrupt line of the DUT (bench setups only) |
| **PROBE** | Dongle output for an oscilloscope trigger |
| **device time** | Dongle's free-running µs counter |
| **host time** | Host monotonic clock (Linux `CLOCK_MONOTONIC`, Android `System.nanoTime()`, Windows QPC) |

---

## 3. Touch-tip interface (modified auto-clicker)

Findings from the modified clicker. Photos:
[harness](img/touch-tip-harness.jpg),
[PCB front](img/clicker-mod-front.png) (wire points, R4 removed),
[PCB back](img/clicker-mod-back.png) (alternative PULSE solder point at `Q1`).

- Powered from USB 5 V, draws < 100 mA.
- The clicker MCU runs at **5 V** (measured, see below). The `V33` pad on the
  PCB is not the MCU supply.
- Native tap path: **MCU pin 5 → R4 (1 kΩ) → `Q1`** (tip-drive transistor).
  In the modified unit R4 is removed and the external PULSE wire drives `Q1`;
  MCU pin 5 becomes free (→ MCU_PULSE readback).
- Measured on an **unmodified** clicker in play mode, MCU pin 5
  (Rigol DHO924S, 2026-12-03):

  | Parameter | Value |
  |---|---|
  | Levels | 0 V / 5.0 V, push-pull |
  | Period | ~363 ms (~2.75 taps/s) |
  | High (touch) | ~136 ms |
  | Low | ~227 ms (duty ~37.5 %) |
  | Edges | ≤ 15 µs (limited by roll-mode sampling) |

  Pin 5 toggles **only in the PLAYING state** (flat when OFF and when ON but
  paused). So in the modified unit a ~2.75 Hz square wave on MCU_PULSE means
  "tip armed".
- MCU pin map (14-pin, unmarked MCU, no battery on the board):

  | Pin | Function |
  |---|---|
  | 1, 2, 12, 13, 14 | 2-digit LED display, multiplexed (~730 Hz, tri-state) |
  | 3 | not driven (floating; only mains hum on the scope) |
  | 4 / 11 | +5 V / GND |
  | **5** | **tap output → R4 → `Q1`** (→ MCU_PULSE in the modified unit) |
  | 6 | ON button (active-low) |
  | 7 | PLAY button (active-low) |
  | 8 | "powered on" heartbeat: high, low ~210 ms every ~1.08 s; starts at ON, unaffected by PLAY |
  | 9, 10 | low |

  No pin holds a steady "enable" level; the MCU arms the tip circuit in a way
  not visible on its pins. Reflashing is not an option (unmarked, very likely
  OTP).
- Start-up sequence (from bench notes, Pi GPIO14 = ON, GPIO18 = PLAY):

  ```
  PULSE low
  wait 2 s
  ON:   press (low) 300 ms, release
  wait 2 s
  PLAY: press (low) 300 ms, release
  wait 2 s            → tip ready; PULSE high = touch
  ```
- Working tap timing: pulse width 20–25 ms, ≥ 80 ms between taps (100 ms "safe").

#### 3.0.1 Button state machine (verified 2026-12-03)

Verified with a Pi4 driving the modified clicker and a second Pi4 reading the
`himax-touchscreen` events (15/15 pulses in PLAYING detected, 0/12 otherwise):

```
            ON                  PLAY
  OFF  ───────────►  ON/paused ───────►  PLAYING  (external PULSE works)
   ▲                    ▲   ◄──────────     │
   │                    │       PLAY        │
   └────────────────────┴───────────────────┘
                 ON (from either on-state)
```

- An external PULSE taps **only in PLAYING**. ON + PLAY are therefore
  mandatory → 3 control wires per tip.
- Both buttons **toggle**; blind presses can disarm a tip.
- The dongle supplies the tip's 5 V, so after dongle power-up every tip starts
  **OFF** → ON, then PLAY is always the right sequence.
- Touch held time ≈ pulse width − ~10 ms (25 ms → ~17 ms, 100 ms → 84–93 ms,
  300 ms → ~290 ms), quantised by the controller's ~8.3 ms (120 Hz) scan.
- Stays armed while PLAYING: no sleep seen in a 15-minute run.
- Test runs must filter touches by the tip's position: a hand on the panel
  shows up as extra contacts (seen twice during testing).

### 3.1 Electrical rules (all variants)

| Signal | Drive mode | Idle | Active | Rule |
|---|---|---|---|---|
| PULSE | push-pull, **5 V** | low | high | **1 kΩ in series** (replaces the removed R4; original drive was 5 V through R4). Must be low from power-on: pull-down (100 kΩ) where the driver floats at reset |
| ON, PLAY | **button-style (open-drain), 5 V tolerant** | released (Hi-Z) | driven low | Never driven high: the physical S1/S2 buttons are still fitted, and pressing one while a driver holds the line high would short it |
| MCU_PULSE | input | — | — | 5 V signal → divider / 5 V-tolerant buffer for 3.3 V MCUs. **Recommended** (armed detection, §5.4 `TIP_INIT`) |
| 5 V | — | — | — | From dongle VBUS; later via a switchable, current-limited load switch |

### 3.2 Tip harness (6-pin, all variants)

| Pin | Signal |
|:-:|---|
| 1 | GND |
| 2 | 5V |
| 3 | PULSE |
| 4 | ON |
| 5 | PLAY |
| 6 | MCU_PULSE (recommended) |

### 3.3 Open measurements (to be filled in)

- [x] MCU-side pad of R4 (MCU pin 5): 0/5 V push-pull, ~363 ms period, ~136 ms high → MCU runs at 5 V
- [ ] Idle voltage of ON (green) / PLAY (blue) with the wires disconnected (expected 5 V pull-up)
- [ ] Does the pin-5 period follow the clicker's speed setting?
- [x] Map the remaining MCU pins (see pin map above; the "strobes" are the display)
- [ ] `Q1` marking (MOSFET or BJT)
- [x] Is ON a toggle? Yes, and so is PLAY (§3.0.1)
- [x] Does the tip stay armed in long runs? Yes: 30 taps (100 ms) every 30 s over ~15 min, all detected (one overlapped a human touch on the panel); held 84–93 ms
- [ ] Tip current at 5 V, idle and while tapping

Consequence: **RP2040 GPIOs are not 5 V tolerant**, so 3.3 V variants need a
level-shifting stage (§4.1). 5 V variants (Digispark, ATmega32U4) drive the
tip directly.

---

## 4. Hardware variants

| | **rp2040-zero** (reference) | **digispark-attiny85** (lite) |
|---|---|---|
| MCU | RP2040, 125 MHz, crystal | ATtiny85, 16.5 MHz RC (OSCCAL-trimmed via USB frames, ~±1 %) |
| USB | hardware, **full-speed** (TinyUSB) | software V-USB, **low-speed** |
| Report size | 64 bytes | 8 bytes |
| Poll interval | 1 ms | 10 ms (spec minimum for LS) |
| Logic level | 3.3 V | 5 V |
| Tips | 1 now, up to 5 (8 in protocol) | 1 |
| PROBE / INT / MCU_PULSE | yes | no (no free pins) |
| Clock sync target | ±0.5 ms | best-effort (to be measured, ms range) |
| Sequences | yes | no |
| Firmware update | UF2 / `BOOTLOADER` command | micronucleus |

Additional variants (e.g. ATmega32U4 Pro Micro: 5 V, full-speed) are added as
new board files; the protocol does not change.

### 4.1 rp2040-zero pin map

The RP2040-Zero exposes 20 GPIOs on its edge (GP0–GP15, GP26–GP29); GP16
drives the on-board LED and the remaining GPIOs are only on unlabelled
underside solder pads. Everything needed for one tip uses edge pins.

Chosen so all PULSE lines are adjacent (simultaneous multi-tip in one register
write) and the single-tip wiring never changes when tips are added.

| Signal | Tip 0 | Tips 1–4 | Notes |
|---|---|---|---|
| PULSE | **GP0** | GP1–GP4 | push-pull, 1 kΩ series |
| ON | **GP5** | GP6–GP9 | open-drain |
| PLAY | **GP10** | GP11–GP14 | open-drain |
| MCU_PULSE | **GP29** | underside pads (carrier board) | input; GP29 also ADC3 |
| PROBE out | **GP15** | | scope trigger (was Pi GPIO7) |
| INT in | **GP26** | | touch controller interrupt (was Pi GPIO17) |
| Photodiode | GP27 (ADC1) | | planned, see [photodiode-plan.md](photodiode-plan.md) |
| Tip 5 V enable | GP28 | | future, load switch on carrier board |
| Status LED | GP16 | | on-board WS2812 |

**Interim wiring with the existing BSS138 level-converter board:** LV → 3V3,
HV → 5V, GND → GND, LV1/2/3/4 → GP0/GP5/GP10/GP29, HV1/2/3/4 → PULSE (via
1 kΩ) / ON / PLAY / MCU_PULSE (the BSS138 channel also works in the 5 V → 3.3 V
direction). The BSS138 channels behave exactly like a button on the 5 V side, so
they are the right part for ON/PLAY. Known artefact: the converter's pull-ups
hold PULSE high until the firmware runs (~tens of ms) → one stray touch at
plug-in. Gone with the carrier board.

**Carrier board (later):**

| Function | Part | Notes |
|---|---|---|
| PULSE × 5 | 1 × 74AHCT245 at 5 V (3.3 V-compatible inputs) | 100 kΩ pull-down on each output, 1 kΩ series to the tip; OE held inactive by pull-up until firmware is ready |
| ON/PLAY × 10 | 2 × 74LVC07A at 3.3 V (open-drain, 5 V-tolerant outputs) | 10 kΩ pull-up on each **input** to 3.3 V so no button is "pressed" while the RP2040 boots |
| MCU_PULSE × 5 | resistor divider (e.g. 10 k / 20 k) | 5 V → 3.3 V |
| Tip 5 V | current-limited load switch on GP28 | soft-start, deterministic power cycling |
| Tips | 6-pin connector each (§3.2) | |

### 4.2 digispark-attiny85 pin map

| Pin | Signal | Notes |
|---|---|---|
| PB0 | ON | open-drain (DDR toggle, PORT=0) |
| PB1 | PULSE | push-pull, 1 kΩ series; the on-board LED (Model A) blinks with each tap |
| PB2 | PLAY | open-drain (DDR toggle, PORT=0) |
| PB3 / PB4 | USB D− / D+ | V-USB |
| PB5 | RESET | unchanged (keeps ISP) |

The ATtiny85 runs at 5 V like the tip MCU, so **no level converter is
needed** — tip wires connect directly. **External 100 kΩ pull-down on PULSE is mandatory**: micronucleus runs for
~5 s after plug-in with all pins floating.

Reuse from `i2c-tiny-usb-pwm`: Makefile/micronucleus flow, `.init3` watchdog
disable, OSCCAL calibration, set pin states before USB enumeration.

---

## 5. USB interface

### 5.1 Identity

| | Development | Release |
|---|---|---|
| rp2040-zero | pid.codes test PID `1209:0001` | own PID (pid.codes or Raspberry Pi `2E8A` PID program) |
| digispark | V-USB shared HID pair `16C0:05DF` | same (V-USB rules: identify by vendor/product string) |

- Product string: `tapster (<variant>)`, e.g. `tapster (rp2040-zero)`.
- Serial: unique per unit (RP2040 flash unique ID; ATtiny: build-time or EEPROM).
- **Hosts find devices by HID usage, never by VID/PID:**
  Usage Page `0xFF54` (vendor-defined, "T"), Usage `0x0001`.

### 5.2 HID reports

One interface, no report IDs:

- **Input report** (device → host), N bytes, interrupt IN endpoint.
- **Output report** (host → device), N bytes, interrupt OUT (FS) or
  SET_REPORT control transfer (LS; hidapi/Android handle this transparently).

N = 64 (full-speed) or 8 (low-speed). The host takes N from the HID
capabilities, or falls back to 8 and reads it from `GET_INFO`.

### 5.3 Messages

**Every report is a sequence of 8-byte messages.** A low-speed report carries
1 message, a full-speed report up to 8. Opcode `0x00` = padding / end of report.

```
byte  0     1     2 … 7
    +-----+-----+---------------------+
    | op  | seq |  args (6 bytes, LE) |
    +-----+-----+---------------------+
```

| Opcode range | Kind |
|---|---|
| `0x01–0x3F` | command (host → device) |
| `0x81–0xBF` | response = command opcode \| `0x80` (device → host) |
| `0xC0–0xFE` | asynchronous event (device → host) |

- `seq` is chosen by the host; responses echo it; events caused by a command
  carry that command's `seq`.
- Every command gets exactly one response. Response byte 2 = status:
  `0 OK`, `1 BAD_ARG`, `2 UNSUPPORTED`, `3 BUSY`, `4 BAD_STATE`, `5 LIMIT`.
- All multi-byte fields little-endian. Times in µs unless stated.
- `tip_mask`: bit n = tip n (max 8 tips).

### 5.4 Commands

| Op | Name | Args (bytes 2–7) | Response args (bytes 3–7) |
|---|---|---|---|
| `0x01` | `GET_INFO` | page u8 | 5 bytes of page data (§5.6) |
| `0x02` | `GET_STATUS` | — | busy_mask u8, armed_mask u8, alive_mask u8, flags u8 |
| `0x03` | `TIME` | — | device time u40 (µs) |
| `0x04` | `SET_EVENTS` | event_mask u16 | — |
| `0x05` | `SET_LIMITS` | max_press_ms u16 | — |
| `0x06` | `SET_HOST_TIMEOUT` | timeout_ms u16 (0 = off, 200–60000; else `BAD_ARG`, unchanged) | timeout in force u16 (protocol 0.2, feature `HOST_TIMEOUT`) |
| `0x10` | `TIP_TIMING` | tip_mask u8, press_ms u16, settle_ms u16 | — |
| `0x11` | `TIP_INIT` | tip_mask u8 | — (then event `INIT_DONE`; see below) |
| `0x12` | `TIP_POWER` | tip_mask u8, on u8 | — (only with 5 V switch) |
| `0x20` | `PULSE` | tip_mask u8, width u16, period u16, count u8 | — |
| `0x21` | `ABORT` | tip_mask u8 (0 = all) | — |
| `0x22` | `SET_LEVEL` | tip_mask u8, signal u8, level u8 | — (debug/manual) |
| `0x28` | `SEQ_BEGIN` | — | — |
| `0x29` | `SEQ_STEP` | t_offset u32, tip_mask u8, levels u8 | — |
| `0x2A` | `SEQ_RUN` | start_delay u32 | — |
| `0x30` | `SET_PROBE` | mode u8 (0 off, 1 mirror PULSE of tip n, 2 manual), arg u8 | — |
| `0x31` | `SET_CAPTURE` | input u8 (0 INT, 1 MCU_PULSE), edges u8 (bit0 rise, bit1 fall) | — |
| `0x3F` | `BOOTLOADER` | magic u32 `0x54415053` | — (device reboots) |

**PULSE details:** `width` and `period` in units of **100 µs** (max 6.55 s).
Edges are generated by a hardware timer with µs accuracy; only the requested
duration is quantised. `count` = number of pulses (1–255); `0` = repeat until
`ABORT`. Multiple tips in `tip_mask` switch in the same instant.

**TIP_INIT details** (per tip, using the §3.0.1 state machine):

- With MCU_PULSE: if MCU_PULSE already toggles → armed, done. Otherwise press
  PLAY, wait `settle_ms`, check; if still flat, press ON, wait, press PLAY,
  wait, check. A check = edges on MCU_PULSE within ~1 s. Report the result
  in `INIT_DONE.ok_mask`.
- Without MCU_PULSE: run ON → PLAY blind; only valid right after the tip was
  powered (OFF state), e.g. after `TIP_POWER` off/on or dongle power-up.
  `ok_mask` then means "sequence executed", not "verified".

**SEQ_*** (gestures, multi-tip patterns): `SEQ_STEP` sets tip levels at
`t_offset` µs from start. Sequences need feature flag `SEQUENCE`.

### 5.5 Events

| Op | Name | Args |
|---|---|---|
| `0xC0` | `EDGE` | tip u8, level u8, device time u32 — a PULSE edge, as executed |
| `0xC1` | `CAPTURE` | input u8, level u8, device time u32 — INT / MCU_PULSE edge |
| `0xC2` | `INIT_DONE` | tip_mask u8, ok_mask u8, verified_mask u8 (armed state confirmed via MCU_PULSE) |
| `0xC3` | `PULSE_DONE` | tip_mask u8, pulses u16 |
| `0xC4` | `SAFETY` | tip_mask u8, reason u8 (1 max press, 2 USB suspend/reset, 3 watchdog, 4 host timeout) |
| `0xC5` | `OVERFLOW` | lost u16 — event queue overflowed |
| `0xC6` | `TIME_TX` | seq = the `TIME` command's seq; device time u32 at [4..7] when the report carrying the `TIME` reply completed its USB IN transfer (feature bit 11 `TIME_TX`; not maskable) |

`EDGE` and `CAPTURE` carry the low 32 bits of device time (wraps after ~71
minutes); the host extends them using the latest `TIME` reply. Events are
enabled per type with `SET_EVENTS` (default: all on).

### 5.6 GET_INFO pages

| Page | Content |
|---|---|
| 0 | protocol major u8, minor u8, variant id u8, tip count u8, report size u8 |
| 1 | feature flags u32, timer resolution ns u8 |
| 2 | firmware version major, minor, patch u8, build u16 |
| 3+n | tip n: signal flags u8 (PULSE/ON/PLAY/MCU_PULSE/POWER), press_ms u16, settle_ms u16 |

**Feature flags:** `EDGE_TIMESTAMPS`, `TIME_SYNC`, `MULTI_TIP`, `SEQUENCE`,
`PROBE_OUT`, `CAPTURE_INT`, `CAPTURE_MCU_PULSE`, `TIP_POWER`, `PHOTODIODE`,
`BOOTLOADER_CMD`, `TIP_READBACK` (bit 10), `TIME_TX` (bit 11), `HOST_TIMEOUT`
(bit 12, protocol 0.2).

Variant ids: `1` rp2040-zero, `2` digispark-attiny85.

---

## 6. Safety

1. **Boot:** PULSE low, ON/PLAY released, set in the first instructions after
   reset (RP2040: before clocks/USB init; ATtiny: `.init3`). Hardware
   pull-down on PULSE covers the time before that.
2. **Max press:** PULSE high, or ON/PLAY held by `SET_LEVEL`, longer than
   `max_press_ms` (default 10 s) → released, `SAFETY` event (reason 1).
3. **USB loss:** bus reset or disconnect → all tips released, all activity
   aborted. **Suspend** (e.g. Linux suspending an idle HID device after the
   host program exits) → only open-ended activity stops (endless trains,
   manually held PULSE); bounded trains and `TIP_INIT` complete.
4. **Watchdog** on every variant; on reset the boot state applies.
5. ON/PLAY are never driven high.
6. **Host keep-alive** (opt-in, `SET_HOST_TIMEOUT`): while the timeout is
   non-zero, open-ended activity — endless trains (count 0) and any line held
   by `SET_LEVEL` (PULSE, ON, PLAY) — is released when no OUT report of any
   kind arrives for `timeout_ms`, then `SAFETY` (reason 4). Any OUT report
   restarts the timer (`GET_STATUS` is the intended keep-alive; a second
   tool polling the device also keeps it alive). Bounded trains and
   `TIP_INIT` are not affected. The timeout stays set after expiry and is
   off after power-on, USB reset and unmount. `tapsterctl` enables it
   (default 2000 ms, `--host-timeout`) for `tap -n 0` and `level … 1`, stays
   in the foreground sending `GET_STATUS` every ≤ 500 ms, and on Ctrl-C /
   SIGTERM stops the activity and switches the timeout off. Firmware without
   the feature answers `UNSUPPORTED`; tapsterctl then prints a notice and
   behaves as before (activity runs until `abort`).

---

## 7. Timing and latency measurement

### 7.1 Clock sync (host ↔ device)

The host repeatedly sends `TIME`, recording host time `t1` before sending and
`t2` on reply; the device reply carries `d`.

- Per sample: offset = `d − (t1 + t2)/2`, uncertainty = `(t2 − t1)/2`.
- Keep the samples with the smallest round trip; fit **offset and drift**
  (linear fit over the last ~2 s). Drift matters: an RC-clocked ATtiny can be
  off by ~1 % (1 ms per 100 ms); even the RP2040 crystal (~±30 ppm) drifts
  30 µs/s.
- Re-sync before every measurement burst and at least once per second during
  one.
- Expected uncertainty: full-speed ≈ ±0.5 ms; low-speed to be measured.

**Precise method (`TIME_TX`, rp2040):** after the `TIME` reply has been
delivered, the device sends `TIME_TX` with the device time at which the USB
IN transfer completed. The host records `t2` when `read()` returns that
report, so `t2 − tx` is only the host's USB→user-space latency (always ≥ 0).
The minimum of `t2 − tx` over ~200 samples gives the offset; a second sync
after the run gives the drift (libtapster `tapster_clock_sync(…, update=1)`).

Measured (Pi4, hidapi 0.13): spread of the best 10 % of samples 10–30 µs,
repeat syncs within ±40 µs, RP2040 drift +23…+33 ppm (0.36 ms after 10 s
uncorrected).

**Two hosts** (tapster on one machine, display under test on another):
`tools/netclock.py` measures the CLOCK_MONOTONIC offset between them over
UDP (fastest 5 % of round trips; ~100 µs RTT and a few µs scatter on wired
Ethernet). `tools/evlog.py` logs evdev touches in CLOCK_MONOTONIC.

### 7.1a First results (display-pi4, himax-touchscreen, 2026-12-03)

80 ms taps, tapster on clicker-pi4, touches read on display-pi4:

| Period | Taps | tip down → `BTN_TOUCH 1` | tip up → `BTN_TOUCH 0` |
|---|---|---|---|
| 1000.0 ms | 20/20 | 37.5–38.2 ms (σ 0.23) | 15.7–16.4 ms |
| 1003.7 ms | 40/40 | 30.4–38.8 ms, mean 34.4 (σ 2.4) | 13.9–22.3 ms |

The panel scans at ~120 Hz: a period that is a whole number of scans
(1000 ms) phase-locks the taps to the scan and hides its 8.3 ms
quantisation. **Use a period that is not a multiple of the scan period**
(or random jitter) for representative latency statistics.

Same host (dongle on display-pi4, `tapsterctl latency --evdev=/dev/input/event6`,
100 × 50 ms taps, gap 250 + 0…50 ms random): 100/100 matched, tip down →
touch down min 30.1 / median 34.7 / mean 34.4 / p95 37.8 / max 38.7 ms,
tip up → touch up 13.7–21.9 ms. Agrees with the two-host method. The panel
sees a 50 ms press as 4 scans (33.8 ms) or occasionally 3 (25 ms).

**Driver stages** (br-wrapper himax drivers, optional `latency_trace`, read with
`tapsterctl latency --driver-trace=/proc/himax_mmi_latency`; 150 taps):

| Stage | median | range |
|---|---|---|
| tip down → INT (touch controller) | 26.8 ms | 22.9–47.9 |
| INT → IRQ thread | 0.02 ms | 0.01–0.06 |
| IRQ thread → I2C read done | **7.13 ms** | 7.12–7.22 (every frame) |
| read → `input_sync` | 0.05 ms | 0.04–0.11 |
| evdev → application `read()` | 0.05 ms | nice 0 / -20 / SCHED_FIFO alike |

**Minimum pulse width** (display-pi4 / himax, 40 taps per width, gap
250–300 ms):

| width | 15–17 ms | 18 | 19 | 20 | 22 | 24 | **≥ 26 ms** |
|---|---|---|---|---|---|---|---|
| detected | 0 % | 23 % | 35 % | 45 % | 68 % | 80 % | **100 %** |

Short pulses register only when they start just before a panel scan (their
latency is the 30 ms minimum). The 0 → 100 % ramp spans ~8 ms, one scan
interval: the controller needs the touch present for ~2 scans, measured from
the PULSE edge (the clicker's own response time is included). Use ≥ 26 ms
on this panel; tapsterctl defaults to 50 ms for margin on other panels.

Confirmation runs: 30 ms → 198/200 (1 % missed, panel saw 1–2 scans);
**40 ms → 500/500** (tip down → touch down 30.01 / median 34.13 / mean 34.18
/ p95 38.07 / max 38.87 ms).

**Host clock rate changes during a run.** Shortly after boot, NTP
(timesyncd) slews CLOCK_MONOTONIC: in one 164 s run the measured device/host
rate moved from +48 to +59 ppm. A single drift value per run then leaves
errors of ~1 ms mid-run, so `tapsterctl latency` re-syncs every 10 s and maps
device time piecewise-linearly between the sync points.

Scheduling priority of the reading process does not matter on an idle Pi;
the I2C read of each touch report (through FPDLink) is ~21 % of the latency.

### 7.2 Mode A — device-only latency (µs)

`SET_CAPTURE(INT)`; latency = `CAPTURE.time − EDGE(rise).time`. Both stamps come
from the same device clock — no sync needed. Measures pulse → touch-controller
interrupt. Requires the INT wire (bench setups).

### 7.3 Mode B — host-correlated latency (±0.5 ms)

latency = host input-event timestamp − `EDGE(rise).time` mapped to host time.
Measures pulse → OS input event (what an app sees).

| Host | Input timestamp source | Clock |
|---|---|---|
| Linux | evdev `input_event.time`, with `EVIOCSCLOCKID(CLOCK_MONOTONIC)` | `CLOCK_MONOTONIC` |
| Android ≥ 14 | `MotionEvent.getEventTimeNanos()` | `System.nanoTime()` (monotonic) |
| Android < 14 | `MotionEvent.getEventTime()` (1 ms resolution) | `SystemClock.uptimeMillis()` |
| Windows | `POINTER_INFO.PerformanceCount` (WM_POINTER) | QPC |

On Android the app only receives events inside its own (full-screen) window;
reading `/dev/input` directly needs root or a system app.

### 7.4 Mode C — oscilloscope (reference)

`SET_PROBE(mirror)` puts PULSE on the PROBE pin; existing Rigol scripts keep
working with CH1 = PROBE, CH3 = INT.

---

## 8. Firmware architecture

```
firmware/
├── common/
│   ├── tapster_proto.h     # opcodes, structs, flags — shared with host code
│   ├── core.c              # message parsing, command dispatch, event queue,
│   │                       # pulse/sequence scheduler, safety
│   ├── hal.h               # what a board must provide (below)
│   └── test/               # core built for the PC against a fake HAL
└── boards/
    ├── rp2040-zero/        # Pico SDK + TinyUSB, CMake → tapster-rp2040-zero.uf2
    └── digispark-attiny85/ # V-USB + avr-gcc, Makefile → .hex, micronucleus
```

**HAL** (per board): `hal_now_us()`, `hal_set_tip_signals(mask, levels)`,
`hal_schedule_at(t, cb)`, `hal_capture_enable(input, edges)`,
`hal_usb_send(report)`, `hal_usb_poll()`, `hal_watchdog_kick()`, `hal_reboot_bootloader()`.

**Board file** = data: tips × (signal, pin, drive mode, active level), default
press/settle times, features.

The ATtiny85 (8 KB flash, 512 B RAM, ~6 KB usable after micronucleus) likely
gets a **minimal standalone implementation** sharing only `tapster_proto.h`
and the host-side test vectors, not `core.c`.

---

## 9. Host software

```
host/
├── libtapster/      # C, hidapi: Linux / Windows / macOS
├── tapsterctl/      # CLI
├── python/          # pip package (hidapi)
└── android/         # Kotlin library (UsbManager) + demo app
udev/70-tapster.rules
```

### 9.1 libtapster API (sketch)

```c
int  tapster_enumerate(tapster_devinfo_t *list, int max);
tapster_t *tapster_open(const char *serial_or_path);       /* NULL = first */
int  tapster_info(tapster_t *, tapster_caps_t *caps);       /* GET_INFO pages */
int  tapster_tip_init(tapster_t *, uint8_t tip_mask, int timeout_ms);
int  tapster_pulse(tapster_t *, uint8_t tip_mask, uint32_t width_us,
                   uint32_t period_us, uint8_t count);
int  tapster_abort(tapster_t *, uint8_t tip_mask);
int  tapster_sync(tapster_t *, int samples);                /* clock sync */
int64_t tapster_dev_to_host_ns(tapster_t *, uint64_t dev_us);
int  tapster_next_event(tapster_t *, tapster_event_t *ev, int timeout_ms);
void tapster_close(tapster_t *);
```

Functions needing a feature the device lacks return `TAPSTER_E_UNSUPPORTED`.

### 9.2 tapsterctl (sketch)

```
tapsterctl list
tapsterctl info
tapsterctl init   --tips=0
tapsterctl tap    --tips=0 --width-ms=25 [--count=10 --period-ms=100]
tapsterctl sync   [--samples=50]          # prints offset/drift/uncertainty
tapsterctl latency --tips=0 --input=/dev/input/eventX --count=100 \
                   [--mode=host|int] [--format=human|json|csv]
```

### 9.3 Integration with br-wrapper

- `br-wrapper/package/tapster/`: builds `libtapster` + `tapsterctl` from this
  repo (pinned tag), installs the udev rule.
- `touch-tester`: new actuator backend (`GpioActuator` | `TapsterActuator`)
  using `libtapster`.

---

## 9a. Building and flashing (rp2040-zero)

```sh
cmake -S firmware/boards/rp2040-zero -B build/rp2040-zero   # fetches Pico SDK 2.3.1
cmake --build build/rp2040-zero -j
make -C firmware/common/test                                # core unit tests
cmake -S host -B build/host && cmake --build build/host -j  # libtapster + tapsterctl
sudo tools/install-udev.sh                                  # once per host
sudo tools/flash-rp2040.sh                                  # board in BOOTSEL / after `tapsterctl bootloader`
```

Without cmake (e.g. on a Raspberry Pi), build tapsterctl directly:

```sh
gcc -O2 -Wall -Wextra -std=gnu11 -I. -I/usr/include/hidapi -Ihost/libtapster -Ifirmware/common \
    host/libtapster/tapster.c host/tapsterctl/tapsterctl.c host/tapsterctl/latency.c \
    -o tapsterctl -lhidapi-hidraw -lm -lpthread
```

`hidapi.h` is in `/usr/include/hidapi` on Arch and Debian (`libhidapi-dev`).

Entering the bootloader: `tapsterctl bootloader` (switches armed tips off
first), or press RESET twice within 200 ms (`pico_bootsel_via_double_reset`),
or hold BOOT while plugging in.

## 10. Milestones

| # | Deliverable |
|---|---|
| M1 | rp2040-zero single tip: `GET_INFO`, `TIP_INIT`, `PULSE`, `ABORT`, `EDGE`, safety; `tapsterctl info/init/tap` on Linux |
| M2 | `TIME` + `TIME_TX` clock sync (done, see §7.1a); `tapsterctl latency` mode B (evdev) and mode A (INT); cross-check against the Rigol |
| M3 | digispark-attiny85 lite firmware; measure its sync accuracy |
| M4 | multi-tip (5), sequences, `MCU_PULSE` readback; carrier board |
| M5 | Android library + demo app; Windows build of libtapster/tapsterctl |
| M6 | br-wrapper package; touch-tester backend |
| M7 | photodiode input, touch-to-photon latency: plan in [photodiode-plan.md](photodiode-plan.md) |

---

## 11. Open questions

1. Tip measurements (§3.3).
2. ~~License~~ — decided: whole repo, including libtapster, is
   **GPL-2.0-or-later** (`SPDX-License-Identifier: GPL-2.0-or-later` in every
   source file). hidapi is used under its BSD option.
3. Release USB PID for the rp2040 variant.
4. Android head unit: version, and whether a system app / root is available.
