// SPDX-License-Identifier: GPL-2.0-or-later
//
// libtapster — host library for tapster USB touch actuators (hidapi).
// Protocol: docs/spec.md §5, firmware/common/tapster_proto.h.

#ifndef TAPSTER_H
#define TAPSTER_H

#include <stdint.h>

#include "tapster_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

// ---- Errors (negative return values) ---------------------------------------
enum {
    TAPSTER_OK            = 0,
    TAPSTER_E_IO          = -1,  // HID read/write failed (unplugged?)
    TAPSTER_E_TIMEOUT     = -2,  // no response / event in time
    TAPSTER_E_PROTO       = -3,  // malformed reply
    TAPSTER_E_ARG         = -4,  // device: BAD_ARG, or bad library argument
    TAPSTER_E_UNSUPPORTED = -5,  // device lacks the feature
    TAPSTER_E_BUSY        = -6,  // tip busy (pulse train / TIP_INIT running)
    TAPSTER_E_STATE       = -7,
    TAPSTER_E_LIMIT       = -8,  // exceeds max press time
    TAPSTER_E_NOTFOUND    = -9,  // no matching device
};
const char *tapster_strerror(int err);

typedef struct tapster tapster_t;

typedef struct {
    char     path[256];
    char     serial[64];
    char     product[64];
    uint16_t vid, pid;
} tapster_devinfo_t;

typedef struct {
    uint8_t  proto_major, proto_minor;
    uint8_t  variant;          // TP_VARIANT_*
    uint8_t  ntips;
    uint8_t  report_size;
    uint32_t features;         // TP_FEAT_*
    uint8_t  fw_major, fw_minor, fw_patch;
    uint16_t fw_build;
    struct {
        uint8_t  signals;      // TP_TIPSIG_*
        uint16_t press_ms;
        uint16_t settle_ms;
    } tip[TP_MAX_TIPS];
} tapster_caps_t;

typedef struct {
    uint8_t busy;   // tips running a pulse train or TIP_INIT
    uint8_t armed;  // tips whose last TIP_INIT succeeded
    uint8_t alive;  // tips whose MCU_PULSE readback currently toggles
    uint8_t flags;  // TP_STATUS_*
} tapster_status_t;

typedef struct {
    uint8_t type;   // TP_EV_*
    uint8_t seq;    // seq of the command that caused it (0 = none)
    uint8_t raw[TP_MSG_SIZE];
    union {
        struct { uint8_t tip, level; uint32_t time_us; } edge;       // TP_EV_EDGE
        struct { uint8_t tips, ok, verified; } init;                  // TP_EV_INIT_DONE
        struct { uint8_t tips; uint16_t pulses; } pulse_done;         // TP_EV_PULSE_DONE
        struct { uint8_t tips, reason; } safety;                      // TP_EV_SAFETY
        struct { uint16_t lost; } overflow;                           // TP_EV_OVERFLOW
    } u;
} tapster_event_t;

// Enumerate attached tapster devices (found by HID usage page 0xFF54).
// Returns the number found (may exceed max), or a negative error.
int tapster_enumerate(tapster_devinfo_t *list, int max);

// Open by hidraw path, by serial number, or the first device (NULL).
tapster_t *tapster_open(const char *path_or_serial, int *err);
void tapster_close(tapster_t *t);

int tapster_info(tapster_t *t, tapster_caps_t *caps);
int tapster_status(tapster_t *t, tapster_status_t *st);

// Device time with the host monotonic times (ns) just before sending and
// just after receiving the reply — the raw sample for clock sync.
int tapster_time(tapster_t *t, uint64_t *dev_us, uint64_t *host_t1_ns, uint64_t *host_t2_ns);

int tapster_set_limits(tapster_t *t, uint16_t max_press_ms);
// Host keep-alive (TP_FEAT_HOST_TIMEOUT): with timeout_ms != 0 (200..60000),
// the device releases endless trains and lines held by SET_LEVEL when no
// command arrives for timeout_ms (SAFETY event, reason HOST_TIMEOUT); any
// command, e.g. tapster_status(), keeps it alive. 0 = off (power-on default).
// TAPSTER_E_UNSUPPORTED on firmware without the feature. *in_force may be NULL.
int tapster_set_host_timeout(tapster_t *t, uint16_t timeout_ms, uint16_t *in_force);
int tapster_set_events(tapster_t *t, uint16_t mask);
int tapster_tip_timing(tapster_t *t, uint8_t tips, uint16_t press_ms, uint16_t settle_ms);

// Arm tips (ON -> PLAY, verified via MCU_PULSE when wired). Blocks until
// INIT_DONE or timeout. ok/verified: per-tip result masks (may be NULL).
int tapster_tip_init(tapster_t *t, uint8_t tips, int timeout_ms, uint8_t *ok, uint8_t *verified);

// Start a pulse train: `count` pulses (0 = until abort) of `width_us`, one
// every `period_us`. Widths/periods are rounded to 100 us. Returns at once;
// EDGE / PULSE_DONE events follow (tapster_next_event). *seq may be NULL.
int tapster_pulse(tapster_t *t, uint8_t tips, uint32_t width_us, uint32_t period_us,
                  uint8_t count, uint8_t *seq);

int tapster_abort(tapster_t *t, uint8_t tips);                       // 0 = all
int tapster_set_level(tapster_t *t, uint8_t tips, uint8_t signal, uint8_t level);
int tapster_set_probe(tapster_t *t, uint8_t mode, uint8_t arg);
int tapster_bootloader(tapster_t *t);

// ---- Clock sync -------------------------------------------------------------
// Maps device microseconds (EDGE timestamps) to the host CLOCK_MONOTONIC.
// With TIME_TX (rp2040) the offset is the lower envelope of
// host_receive - device_send over many TIME exchanges (error ~ the minimum
// USB->user-space latency, typically < 0.1 ms); otherwise the midpoint of
// the fastest round trip (error up to ~0.5 ms).
typedef struct {
    uint64_t ref_dev_us;    // device time of the reference point
    uint64_t ref_host_ns;   // host time at the same instant
    double   drift_ppm;     // device clock rate error vs host (+ = device fast)
    double   spread_us;     // quality: 10th percentile - min of the samples
    double   min_rtt_us;
    int      samples;
    int      precise;       // 1 = TIME_TX method, 0 = midpoint
} tapster_clock_t;

// One sample: device time (64-bit) at which the reply left the device (TIME_TX,
// *precise = 1) or when TIME was handled (*precise = 0), plus host times.
int tapster_time_sample(tapster_t *t, uint64_t *dev_us, uint64_t *host_t1_ns,
                        uint64_t *host_t2_ns, int *precise);

// Sync from `samples` TIME exchanges (~2-3 ms each). A clock that already
// holds a sync taken earlier is updated instead and gets a drift estimate.
int tapster_clock_sync(tapster_t *t, int samples, tapster_clock_t *clk, int update);

// Device time -> host CLOCK_MONOTONIC ns. dev_us32 is a 32-bit EDGE
// timestamp (extended relative to the reference point, valid +-35 min).
uint64_t tapster_clock_to_host_ns(const tapster_clock_t *clk, uint32_t dev_us32);

// Next asynchronous event. timeout_ms < 0 = wait forever.
int tapster_next_event(tapster_t *t, tapster_event_t *ev, int timeout_ms);

// Host monotonic clock in ns (same clock as tapster_time's host times).
uint64_t tapster_host_ns(void);

#ifdef __cplusplus
}
#endif

#endif // TAPSTER_H
