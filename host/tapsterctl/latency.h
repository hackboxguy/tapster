// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef TAPSTERCTL_LATENCY_H
#define TAPSTERCTL_LATENCY_H

#include "tapster.h"

typedef struct {
    const char *evdev;      // /dev/input/eventN of the touch screen under test
    uint8_t     tips;
    int         count;
    double      width_ms;
    double      gap_ms;     // pause after each tap ...
    double      jitter_ms;  // ... plus uniform random 0..jitter
    const char *csv;        // per-tap results (optional)
    const char *driver_trace; // e.g. /proc/himax_mmi_latency (optional)
    int         verbose, quiet;
} latency_opts_t;

int cmd_latency(tapster_t *t, const latency_opts_t *o);

#endif
