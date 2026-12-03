// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hardware abstraction implemented by each board (firmware/boards/<board>/).
// The portable core (core.c) only talks to the hardware through these.

#ifndef TAPSTER_HAL_H
#define TAPSTER_HAL_H

#include <stdbool.h>
#include <stdint.h>

// Boards may place interrupt-path code in RAM (e.g. RP2040 XIP flash cache
// misses add ~100 us to the first edge otherwise).
#ifndef TP_RAMFUNC
#define TP_RAMFUNC(name) name
#endif

// Free-running microsecond clock.
uint64_t hal_now_us(void);

// Push-pull outputs (PULSE, PROBE): set every pin in `mask` to its bit in
// `values`, all in the same instant.
void hal_pins_write(uint32_t mask, uint32_t values);

// Button-style (open-drain) output: pressed = driven low, released = Hi-Z.
void hal_pin_button(int pin, bool pressed);

// Digital input (MCU_PULSE readback).
bool hal_pin_read(int pin);

// One-shot timer: call core_timer_fire() from interrupt context at (or as
// soon as possible after) `at_us`. Re-arming replaces the previous target.
void hal_timer_arm(uint64_t at_us);
void hal_timer_cancel(void);

// Interrupt masking for data shared with core_timer_fire().
uint32_t hal_irq_save(void);
void hal_irq_restore(uint32_t state);

// Reboot into the USB bootloader (does not return).
void hal_reboot_bootloader(void);

#endif // TAPSTER_HAL_H
