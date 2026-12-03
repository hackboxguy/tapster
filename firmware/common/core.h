// SPDX-License-Identifier: GPL-2.0-or-later
//
// Portable tapster core: message parsing, command dispatch, event queue,
// pulse scheduler, TIP_INIT state machine and safety. No hardware access
// except through hal.h.

#ifndef TAPSTER_CORE_H
#define TAPSTER_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "tapster_proto.h"

#define TP_NO_PIN (-1)

typedef struct {
    int8_t   pulse;      // push-pull, active-high
    int8_t   on;         // button-style, active-low
    int8_t   play;       // button-style, active-low
    int8_t   mcu_pulse;  // input, TP_NO_PIN if not wired
    uint16_t press_ms;   // default button press length
    uint16_t settle_ms;  // default wait after a press
} tp_tip_cfg_t;

typedef struct {
    uint8_t             variant;
    uint8_t             ntips;
    const tp_tip_cfg_t *tips;
    int8_t              probe_pin;   // TP_NO_PIN if none
    uint8_t             report_size; // HID report size in bytes
    uint32_t            features;    // TP_FEAT_*
    uint8_t             fw_major, fw_minor, fw_patch;
    uint16_t            fw_build;
} tp_board_t;

// Called once at boot, after the board has put all pins in their safe state.
void core_init(const tp_board_t *board);

// Feed one received HID output report (any length; parsed in 8-byte steps).
void core_handle_report(const uint8_t *buf, size_t len);

// Main-loop housekeeping: TIP_INIT, readback sampling, safety limits.
void core_poll(void);

// Pack queued responses/events into `buf` (up to `size` bytes, multiple of 8,
// zero padded). Returns the number of messages packed (0 = nothing to send).
int core_take_report(uint8_t *buf, size_t size);

// The report last returned by core_take_report() has been delivered to the
// host (USB IN transfer complete) at device time t_us. Boards that can tell
// set TP_FEAT_TIME_TX; this then emits TIME_TX for a TIME response in it.
void core_report_sent(uint64_t t_us);

// USB bus reset / unmount (full = true): release everything, drop the queue.
// USB suspend (full = false): stop only open-ended activity — endless pulse
// trains and manually held PULSE lines; bounded trains and TIP_INIT finish.
void core_usb_lost(bool full);

// Timer interrupt entry point (see hal_timer_arm).
void core_timer_fire(void);

// For the board's status LED: bit masks of tips.
uint8_t core_busy_mask(void);
uint8_t core_alive_mask(void);

#endif // TAPSTER_CORE_H
