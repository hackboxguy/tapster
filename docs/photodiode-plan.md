# Photodiode input: touch-to-photon latency (plan)

**Status:** plan only, nothing here is implemented yet (written 2026-12-10).
It extends [spec.md](spec.md); section numbers below refer to that file.

## 1. Goal

Today `tapsterctl latency` stops when the touch event reaches Linux
(tip down to input event, spec §7.3). A light sensor on the display adds the
second half: the time until the pixels change.

| Value | From | To | Clocks |
|---|---|---|---|
| touch to event (today) | tip down (RP2040) | input event (kernel) | device + host, needs clock sync |
| event to photon (new) | input event (kernel) | light change (RP2040) | device + host, needs clock sync |
| touch to photon (new) | tip down (RP2040) | light change (RP2040) | device only, no sync error |

Not in scope: the ATtiny85 variant, more than one sensor, colour or grey-level
measurements, measuring the frame rate of the display.

## 2. Measurement setup

- A patch on the screen changes between black and white when the touch event
  arrives. The sensor sits on that patch.
- The patch stays in its new state for at least 100 ms. Either it toggles on
  every tap (black, white, black, ...) or it returns to black after a hold
  time. Toggling gives both the rise and the fall time of the panel.
- The patch is on the same horizontal line as the tip, next to it. The panel
  is refreshed line by line, so the vertical position shifts the result by up
  to one frame (16.7 ms at 60 Hz). The position is written into the result.
- The sensor is shielded from room light (black tube or foam ring on the glass).
- Taps keep their random spacing (250 to 300 ms), so they are not locked to
  the display refresh and the result shows the full spread.

Two ways to draw the patch:

1. **Reference app** (new, §6): a minimal full-screen program. Gives the best
   case for a display and its software stack.
2. **App under test:** the sensor is placed over a UI element that changes on
   touch. Gives the latency of the real product UI. Needs nothing from tapster
   except the sensor.

Definition of "light change": the sensor signal crosses 50 % between the
calibrated black and white levels. The threshold is configurable.

## 3. Hardware

| Item | Choice | Notes |
|---|---|---|
| Pin | GP27 (ADC1) | already reserved in spec §4.1 |
| Supply | 3V3 from the RP2040-Zero | no level converter, the signal never exceeds 3.3 V |
| Sensor, first choice | photodiode with built-in amplifier (for example OPT101) | analog output to GP27 through 1 kΩ; check supply range and bandwidth in the datasheet |
| Sensor, alternative | phototransistor + pull-down resistor | keep the resistor small, a large one makes the edge slow (ms) |

Required of the sensor: rise and fall time below 100 µs, usable signal on a
dim display, output between 0 and 3.3 V.

The ADC is used instead of a digital pin because brightness differs per
display and many backlights are dimmed with PWM. With samples the firmware can
use calibrated thresholds and a hold-off.

**Bench check before any firmware work (step P1):** wire the sensor, show a
toggling patch, and look at the signal with a scope: black level, white level,
rise and fall time, PWM frequency of the backlight at low brightness. These
numbers decide the sample rate, the thresholds and the hold-off.

## 4. Protocol (protocol 0.3)

Existing definitions that are reused:

- `TP_FEAT_PHOTODIODE` (feature bit 8): set by a board that has the sensor input.
- `SET_CAPTURE` (`0x31`): input u8, edges u8 (bit0 rise, bit1 fall). Returns
  `UNSUPPORTED` in firmware 0.3.0.
- `CAPTURE` event (`0xC1`): input u8, level u8, device time u32.
- `TP_EVMASK_CAPTURE`.

New:

| Item | Definition |
|---|---|
| Capture input `2` = `PHOTO` | `SET_CAPTURE(2, edges)` starts sampling, `SET_CAPTURE(2, 0)` stops it. Rise = dark to bright. |
| `PHOTO_GET` (`0x32`) | [2] what. `0`: level now u16, state u8 (0 dark, 1 bright). `1`: min u16, max u16 since the last `PHOTO_GET(1)`. `2`: thresholds in force (rise u16, fall u16), hold-off u8. |
| `PHOTO_SET` (`0x33`) | [2..3] rise threshold u16, [4..5] fall threshold u16, [6] hold-off ms u8. `BAD_ARG` if fall > rise. |

Levels are raw 12-bit ADC values (0 to 4095). Responses fit the existing five
data bytes. `CAPTURE` for input 2 carries the time of the threshold crossing,
not the time the event was sent.

Calibration is done by the host (§5.2), the firmware only compares samples
with the thresholds. This keeps the firmware small and the method visible.

## 5. Changes

### 5.1 Firmware

`firmware/common/tapster_proto.h`
- `TP_PROTO_MINOR` 3, `TP_CMD_PHOTO_GET`, `TP_CMD_PHOTO_SET`, capture input
  enum (`TP_CAP_INT` 0, `TP_CAP_MCU_PULSE` 1, `TP_CAP_PHOTO` 2).

`firmware/common/hal.h`
- `hal_adc_start(input, rate_hz)`, `hal_adc_stop()`. The board calls
  `core_adc_sample(value, t_us)` from interrupt context for every sample.

`firmware/common/core.h`, `core.c`
- `tp_board_t`: `photo_adc` (ADC input number, `TP_NO_PIN` if none).
- `SET_CAPTURE`: accept input 2 when the board has `photo_adc`, else `UNSUPPORTED`.
- Detector in `core_adc_sample()` (portable, so it can be unit tested):
  - dark to bright: `N` samples in a row at or above the rise threshold
    (`N` = 2). Time = the first of them, linearly interpolated with the sample
    before it.
  - bright to dark: all samples below the fall threshold for the hold-off
    time (default 5 ms, covers PWM backlights of 200 Hz and faster).
    Time = the first sample of that run.
  - min/max tracking for `PHOTO_GET(1)`.
- `PHOTO_GET`, `PHOTO_SET` handlers. Defaults until `PHOTO_SET`: rise 2048,
  fall 1536.
- `CAPTURE` events go through the existing event queue.
- Sampling stops on `ABORT(all)`, on the host timeout and on USB suspend.

`firmware/boards/rp2040-zero/main.c`
- `adc_gpio_init(27)`, free-running ADC on input 1 at 20 kHz (50 µs per
  sample), FIFO interrupt, handler in RAM (`TP_RAMFUNC`).
- The ADC interrupt has a lower priority than the pulse timer, so the `EDGE`
  timestamps do not change. The ADC only runs while capture is enabled.
- Sample time = `hal_now_us()` in the handler minus the conversion time.
- `.photo_adc = 1`, feature `TP_FEAT_PHOTODIODE`, firmware version 0.4.0.

`firmware/common/test/test_core.c`
- Synthetic waveforms against the fake HAL: clean step, slow ramp (LCD), white
  with PWM dimming, noise around the threshold, single-sample glitch, capture
  disabled. Checks: one event per change, correct time, no event on glitches.
- Regression: pulse edge timestamps are unchanged while sampling runs.

### 5.2 Host

`host/libtapster/tapster.h`, `tapster.c`
- `tapster_set_capture(t, input, edges)`
- `tapster_photo_level(t, &level, &state)`, `tapster_photo_minmax(t, &min, &max)`,
  `tapster_photo_thresholds(t, &rise, &fall, &holdoff_ms)`,
  `tapster_photo_set(t, rise, fall, holdoff_ms)`
- `tapster_event_t`: a named field for the capture input (today `CAPTURE`
  reuses `u.edge.tip`).
- `tapster_caps_t`: nothing new, `PHOTODIODE` is already in the feature flags.

`host/tapsterctl/tapsterctl.c`
- `tapsterctl photo level [--watch]`: prints the live level, for placing the sensor.
- `tapsterctl photo calibrate [--taps=N] [--threshold=50]`: sends `N` warm-up
  taps, reads min/max, sets rise = min + threshold % of (max − min) and
  fall = rise − 10 % of (max − min), prints the result. Fails with a clear
  message when max − min is too small (sensor not on the patch, patch not
  changing).
- `tapsterctl photo set --rise=R --fall=F [--holdoff-ms=H]`: manual thresholds.

`host/tapsterctl/latency.c`, `latency.h`
- `--photo[=rise|fall|any]` (default `any`, for a toggling patch). Calibrates
  first unless `--no-calibrate`.
- Per tap: the first `CAPTURE(PHOTO)` after the tip-down edge and before
  `--timeout`. A tap without one is counted as "no light change" and reported,
  not dropped silently.
- touch to photon = `CAPTURE.time − EDGE(rise).time` on the device clock.
  event to photon = `CAPTURE.time` mapped to host time − input event time,
  with the existing piecewise clock mapping.
- Output: statistics for the three values in §1, split by rise and fall when
  both occur. CSV: new columns `photon_ns, photon_level, event_to_photon_ms,
  touch_to_photon_ms` appended after the existing ones, so old scripts keep
  working.
- `--patch-pos=X,Y` is only written into the output as a note.

### 5.3 Documentation

- `spec.md`: §4.1 pin table (photodiode no longer "future"), §5.4 to §5.6
  (commands, input 2, protocol 0.3), new §7.5 "Mode D: touch to photon",
  §9.1/§9.2, milestones.
- `docs/src/auto-clicker`: sensor wiring, procedure and first results in the
  manual and the blog, then rebuild the two HTML files.

## 6. Reference app

A small program under `tools/` that draws the patch:

- full screen, black background, patch at `--patch=X,Y,SIZE`
- reads the touch device directly (evdev), toggles the patch on touch down
- vertical sync on, one buffer swap per change
- logs for every touch: kernel event time, time the event was read, time the
  buffer swap returned (all `CLOCK_MONOTONIC`). That gives touch to render
  without the sensor, as a cross-check.
- options: `--hold-ms` (return to black instead of toggling), `--invert`

Toolkit not decided (§8). The compositor or DRM/KMS mode used is part of every
result, because it changes the latency by one frame or more.

## 7. Steps and acceptance

| Step | Work | Done when |
|---|---|---|
| P1 | Sensor on GP27, scope check (§3) | black/white levels, edge times and PWM frequency are written down; sensor choice confirmed |
| P2 | Firmware: ADC capture, detector, `PHOTO_GET`/`PHOTO_SET`, unit tests | unit tests pass; `EDGE` timestamps with and without sampling agree within the existing jitter |
| P3 | Host: libtapster calls, `tapsterctl photo`, `latency --photo`, CSV | 500 taps without a missed or double light change on the reference app |
| P4 | Reference app | touch to render (log) + about one frame agrees with touch to photon (sensor) |
| P5 | Cross-check and docs | sensor timestamp compared with a scope on PROBE + sensor output; spec, manual and blog updated |

## 8. Open questions

1. Sensor: OPT101 or phototransistor (decide in P1).
2. Sample rate: 20 kHz is a first guess. Lower is enough if the panel edge is
   slow; higher only helps with a fast sensor and an OLED.
3. Default threshold: 50 %, or 10 % ("first visible change"). Both are in use
   in display measurements; the tool should print which one was used.
4. Reference app toolkit: C with SDL2, or direct DRM/KMS without a compositor.
5. Should `latency --photo` also work without an input device (touch to photon
   only, for hosts where `/dev/input` is not readable)? It would need no clock
   sync at all.
6. A convention for the patch position, so results from different displays
   can be compared (proposal: same line as the tip, 20 mm to the side).
