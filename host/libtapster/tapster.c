// SPDX-License-Identifier: GPL-2.0-or-later
//
// libtapster implementation on hidapi.

#define _POSIX_C_SOURCE 200809L

#include "tapster.h"

#include <hidapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

#define EVQ_LEN         512
#define DEFAULT_REPORT  64
#define CMD_TIMEOUT_MS  1000

struct tapster {
    hid_device *dev;
    int         in_size;   // input report bytes
    int         out_size;  // output report bytes
    uint8_t     seq;
    uint8_t     evq[EVQ_LEN][TP_MSG_SIZE];
    int         evq_head, evq_tail;
};

static int lib_users;

static int lib_init(void)
{
    if (lib_users++ == 0 && hid_init() != 0) {
        lib_users = 0;
        return TAPSTER_E_IO;
    }
    return TAPSTER_OK;
}

static void lib_exit(void)
{
    if (lib_users > 0 && --lib_users == 0)
        hid_exit();
}

const char *tapster_strerror(int err)
{
    switch (err) {
    case TAPSTER_OK:            return "ok";
    case TAPSTER_E_IO:          return "I/O error (device unplugged or no permission?)";
    case TAPSTER_E_TIMEOUT:     return "timeout";
    case TAPSTER_E_PROTO:       return "protocol error";
    case TAPSTER_E_ARG:         return "invalid argument";
    case TAPSTER_E_UNSUPPORTED: return "not supported by this device";
    case TAPSTER_E_BUSY:        return "busy";
    case TAPSTER_E_STATE:       return "invalid state";
    case TAPSTER_E_LIMIT:       return "exceeds limit (max press time)";
    case TAPSTER_E_NOTFOUND:    return "no tapster device found";
    default:                    return "unknown error";
    }
}

uint64_t tapster_host_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static void wcs_to_utf8(char *dst, size_t n, const wchar_t *src)
{
    dst[0] = 0;
    if (!src)
        return;
    size_t r = wcstombs(dst, src, n - 1);
    if (r == (size_t)-1) { // non-ASCII without a locale: keep ASCII only
        size_t i = 0;
        for (; src[i] && i < n - 1; i++)
            dst[i] = (src[i] < 0x80) ? (char)src[i] : '?';
        dst[i] = 0;
    } else {
        dst[r < n ? r : n - 1] = 0;
    }
}

int tapster_enumerate(tapster_devinfo_t *list, int max)
{
    if (lib_init() != TAPSTER_OK)
        return TAPSTER_E_IO;
    struct hid_device_info *all = hid_enumerate(0, 0), *d;
    int n = 0;
    for (d = all; d; d = d->next) {
        if (d->usage_page != TP_USAGE_PAGE || d->usage != TP_USAGE)
            continue;
        if (list && n < max) {
            tapster_devinfo_t *o = &list[n];
            memset(o, 0, sizeof(*o));
            snprintf(o->path, sizeof(o->path), "%s", d->path);
            wcs_to_utf8(o->serial, sizeof(o->serial), d->serial_number);
            wcs_to_utf8(o->product, sizeof(o->product), d->product_string);
            o->vid = d->vendor_id;
            o->pid = d->product_id;
        }
        n++;
    }
    hid_free_enumeration(all);
    lib_exit();
    return n;
}

// Report sizes from the HID report descriptor (sum of Input / Output fields).
// hidapi < 0.14 (e.g. Debian bookworm) cannot read the descriptor: assume 64.
static void parse_report_sizes(tapster_t *t)
{
    t->in_size = t->out_size = DEFAULT_REPORT;
#if defined(HID_API_VERSION) && HID_API_VERSION >= HID_API_MAKE_VERSION(0, 14, 0)
    unsigned char desc[HID_API_MAX_REPORT_DESCRIPTOR_SIZE];
    int len = hid_get_report_descriptor(t->dev, desc, sizeof(desc));
    if (len <= 0)
        return;
    uint32_t rsize = 0, rcount = 0, in_bits = 0, out_bits = 0;
    for (int i = 0; i < len;) {
        uint8_t b = desc[i];
        if (b == 0xFE) { // long item
            if (i + 1 >= len)
                break;
            i += 3 + desc[i + 1];
            continue;
        }
        int sz = (b & 3) == 3 ? 4 : (b & 3);
        uint32_t v = 0;
        for (int k = 0; k < sz && i + 1 + k < len; k++)
            v |= (uint32_t)desc[i + 1 + k] << (8 * k);
        switch (b & 0xFC) {
        case 0x74: rsize = v; break;                       // Report Size
        case 0x94: rcount = v; break;                      // Report Count
        case 0x80: in_bits += rsize * rcount; break;       // Input
        case 0x90: out_bits += rsize * rcount; break;      // Output
        default: break;
        }
        i += 1 + sz;
    }
    if (in_bits >= 8 * TP_MSG_SIZE)
        t->in_size = (int)(in_bits / 8);
    if (out_bits >= 8 * TP_MSG_SIZE)
        t->out_size = (int)(out_bits / 8);
#endif
}

tapster_t *tapster_open(const char *path_or_serial, int *err)
{
    int e = TAPSTER_E_NOTFOUND;
    tapster_t *t = NULL;
    tapster_devinfo_t list[16];
    int n = tapster_enumerate(list, 16);
    const char *path = NULL;

    if (n < 0) {
        e = n;
        goto out;
    }
    for (int i = 0; i < n && i < 16; i++) {
        if (!path_or_serial || !strcmp(list[i].path, path_or_serial) ||
            !strcmp(list[i].serial, path_or_serial)) {
            path = list[i].path;
            break;
        }
    }
    if (!path)
        goto out;
    if (lib_init() != TAPSTER_OK) {
        e = TAPSTER_E_IO;
        goto out;
    }
    t = calloc(1, sizeof(*t));
    if (!t || !(t->dev = hid_open_path(path))) {
        free(t);
        t = NULL;
        lib_exit();
        e = TAPSTER_E_IO;
        goto out;
    }
    parse_report_sizes(t);
    t->seq = (uint8_t)(1 + (tapster_host_ns() % 200));
    e = TAPSTER_OK;
out:
    if (err)
        *err = e;
    return t;
}

void tapster_close(tapster_t *t)
{
    if (!t)
        return;
    hid_close(t->dev);
    free(t);
    lib_exit();
}

static uint8_t next_seq(tapster_t *t)
{
    if (++t->seq == 0)
        t->seq = 1; // 0 is used by unsolicited events
    return t->seq;
}

static void evq_push(tapster_t *t, const uint8_t *m)
{
    int next = (t->evq_head + 1) % EVQ_LEN;
    if (next == t->evq_tail)
        t->evq_tail = (t->evq_tail + 1) % EVQ_LEN; // drop oldest
    memcpy(t->evq[t->evq_head], m, TP_MSG_SIZE);
    t->evq_head = next;
}

// Read one input report; responses go to *resp if they match (op, seq),
// everything else to the event queue. Returns 1 if the response arrived,
// 0 on timeout, <0 on error.
static int read_report(tapster_t *t, int timeout_ms, uint8_t op, uint8_t seq, uint8_t *resp)
{
    uint8_t buf[256];
    int n = hid_read_timeout(t->dev, buf, (size_t)t->in_size, timeout_ms);
    if (n < 0)
        return TAPSTER_E_IO;
    int got = 0;
    for (int off = 0; off + TP_MSG_SIZE <= n; off += TP_MSG_SIZE) {
        const uint8_t *m = &buf[off];
        if (m[0] == 0)
            break;
        if (resp && m[0] == TP_RESPONSE(op) && m[1] == seq) {
            memcpy(resp, m, TP_MSG_SIZE);
            got = 1;
        } else if (TP_IS_EVENT(m[0])) {
            evq_push(t, m);
        } // stray responses (e.g. to timed-out commands) are dropped
    }
    return got;
}

static int status_to_err(uint8_t st)
{
    switch (st) {
    case TP_OK:          return TAPSTER_OK;
    case TP_BAD_ARG:     return TAPSTER_E_ARG;
    case TP_UNSUPPORTED: return TAPSTER_E_UNSUPPORTED;
    case TP_BUSY:        return TAPSTER_E_BUSY;
    case TP_BAD_STATE:   return TAPSTER_E_STATE;
    case TP_LIMIT:       return TAPSTER_E_LIMIT;
    default:             return TAPSTER_E_PROTO;
    }
}

// Send one command and wait for its response. `args` = bytes 2..7.
static int transact(tapster_t *t, uint8_t op, const uint8_t *args, int nargs, uint8_t *resp,
                    uint64_t *t1, uint64_t *t2)
{
    uint8_t out[1 + 256] = {0};
    uint8_t r[TP_MSG_SIZE];
    uint8_t seq = next_seq(t);

    out[0] = 0; // no report IDs
    out[1] = op;
    out[2] = seq;
    if (args)
        memcpy(&out[3], args, nargs > 6 ? 6 : (size_t)nargs);

    if (t1)
        *t1 = tapster_host_ns();
    if (hid_write(t->dev, out, (size_t)t->out_size + 1) < 0)
        return TAPSTER_E_IO;

    uint64_t deadline = tapster_host_ns() + (uint64_t)CMD_TIMEOUT_MS * 1000000u;
    for (;;) {
        int64_t left = (int64_t)(deadline - tapster_host_ns()) / 1000000;
        if (left <= 0)
            return TAPSTER_E_TIMEOUT;
        int g = read_report(t, (int)left, op, seq, r);
        if (g < 0)
            return g;
        if (g == 1)
            break;
    }
    if (t2)
        *t2 = tapster_host_ns();
    if (resp)
        memcpy(resp, r, TP_MSG_SIZE);
    return status_to_err(r[2]);
}

int tapster_info(tapster_t *t, tapster_caps_t *c)
{
    uint8_t r[TP_MSG_SIZE], page;
    int e;
    memset(c, 0, sizeof(*c));

    page = 0;
    if ((e = transact(t, TP_CMD_GET_INFO, &page, 1, r, NULL, NULL)))
        return e;
    c->proto_major = r[3]; c->proto_minor = r[4]; c->variant = r[5];
    c->ntips = r[6]; c->report_size = r[7];
    if (c->ntips > TP_MAX_TIPS)
        return TAPSTER_E_PROTO;

    page = 1;
    if ((e = transact(t, TP_CMD_GET_INFO, &page, 1, r, NULL, NULL)))
        return e;
    c->features = tp_get_u32(&r[3]);

    page = 2;
    if ((e = transact(t, TP_CMD_GET_INFO, &page, 1, r, NULL, NULL)))
        return e;
    c->fw_major = r[3]; c->fw_minor = r[4]; c->fw_patch = r[5];
    c->fw_build = tp_get_u16(&r[6]);

    for (int i = 0; i < c->ntips; i++) {
        page = (uint8_t)(3 + i);
        if ((e = transact(t, TP_CMD_GET_INFO, &page, 1, r, NULL, NULL)))
            return e;
        c->tip[i].signals = r[3];
        c->tip[i].press_ms = tp_get_u16(&r[4]);
        c->tip[i].settle_ms = tp_get_u16(&r[6]);
    }
    return TAPSTER_OK;
}

int tapster_status(tapster_t *t, tapster_status_t *st)
{
    uint8_t r[TP_MSG_SIZE];
    int e = transact(t, TP_CMD_GET_STATUS, NULL, 0, r, NULL, NULL);
    if (e)
        return e;
    st->busy = r[3]; st->armed = r[4]; st->alive = r[5]; st->flags = r[6];
    return TAPSTER_OK;
}

int tapster_time(tapster_t *t, uint64_t *dev_us, uint64_t *t1, uint64_t *t2)
{
    uint8_t r[TP_MSG_SIZE];
    int e = transact(t, TP_CMD_TIME, NULL, 0, r, t1, t2);
    if (e)
        return e;
    uint64_t v = 0;
    for (int k = 0; k < 5; k++)
        v |= (uint64_t)r[3 + k] << (8 * k);
    *dev_us = v;
    return TAPSTER_OK;
}

int tapster_time_sample(tapster_t *t, uint64_t *dev_us, uint64_t *t1, uint64_t *t2,
                        int *precise)
{
    uint64_t handled;
    int e = tapster_time(t, &handled, t1, t2);
    if (e)
        return e;
    uint8_t seq = t->seq;
    *dev_us = handled;
    *precise = 0;
    // TIME_TX follows on the next IN poll (1 ms). Older firmware never sends
    // it: give up after a short wait and keep the midpoint sample.
    uint64_t deadline = tapster_host_ns() + 20000000u;
    for (;;) {
        // look in the queue first
        for (int i = t->evq_tail; i != t->evq_head; i = (i + 1) % EVQ_LEN) {
            uint8_t *m = t->evq[i];
            if (m[0] == TP_EV_TIME_TX && m[1] == seq) {
                uint32_t tx32 = tp_get_u32(&m[4]);
                *dev_us = handled + (uint32_t)(tx32 - (uint32_t)handled);
                *precise = 1;
                m[0] = 0xFF; // consumed (skipped by tapster_next_event)
                return TAPSTER_OK;
            }
        }
        int64_t left = (int64_t)(deadline - tapster_host_ns()) / 1000000;
        if (left <= 0)
            return TAPSTER_OK;
        int g = read_report(t, (int)left, 0, 0, NULL);
        if (g < 0)
            return g;
    }
}

static int cmp_dbl(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

int tapster_clock_sync(tapster_t *t, int samples, tapster_clock_t *clk, int update)
{
    if (samples < 4)
        samples = 4;
    double *d = calloc((size_t)samples, sizeof(double));
    if (!d)
        return TAPSTER_E_ARG;
    // d = host_ns - dev_us * 1000, relative to the first sample (fits a double)
    uint64_t dev0 = 0, host0 = 0;
    double best = 1e300, best_rtt = 1e300;
    uint64_t best_dev = 0;
    int n = 0, precise_all = 1;
    for (int i = 0; i < samples; i++) {
        uint64_t dev, t1, t2;
        int precise;
        int e = tapster_time_sample(t, &dev, &t1, &t2, &precise);
        if (e) {
            free(d);
            return e;
        }
        if (!precise)
            precise_all = 0;
        uint64_t host = precise ? t2 : t1 + (t2 - t1) / 2;
        if (n == 0) {
            dev0 = dev;
            host0 = host;
        }
        double v = (double)(int64_t)(host - host0) - (double)(int64_t)(dev - dev0) * 1000.0;
        double rtt = (double)(t2 - t1) / 1000.0;
        if (rtt < best_rtt)
            best_rtt = rtt;
        // precise: lower envelope; midpoint: fastest round trip
        if (precise ? v < best : rtt <= best_rtt) {
            best = v;
            best_dev = dev;
        }
        d[n++] = v;
    }
    qsort(d, (size_t)n, sizeof(double), cmp_dbl);
    double spread = (d[n / 10] - d[0]) / 1000.0;
    free(d);

    uint64_t ref_dev = best_dev;
    uint64_t ref_host = host0 + (uint64_t)((int64_t)(ref_dev - dev0) * 1000 + (int64_t)best);
    if (update && clk->samples > 0 && ref_dev > clk->ref_dev_us + 1000000u) {
        // drift: how far the new reference is from the old line
        double el_us = (double)(ref_dev - clk->ref_dev_us);
        double host_el_ns = (double)(int64_t)(ref_host - clk->ref_host_ns);
        clk->drift_ppm = (host_el_ns / 1000.0 - el_us) / el_us * -1e6;
    } else if (!update) {
        clk->drift_ppm = 0;
    }
    clk->ref_dev_us = ref_dev;
    clk->ref_host_ns = ref_host;
    clk->spread_us = spread;
    clk->min_rtt_us = best_rtt;
    clk->samples = n;
    clk->precise = precise_all;
    return TAPSTER_OK;
}

uint64_t tapster_clock_to_host_ns(const tapster_clock_t *clk, uint32_t dev_us32)
{
    int64_t dd = (int32_t)(dev_us32 - (uint32_t)clk->ref_dev_us); // +-35 min
    double ns = (double)dd * 1000.0 * (1.0 - clk->drift_ppm * 1e-6);
    return clk->ref_host_ns + (uint64_t)(int64_t)ns;
}

int tapster_set_limits(tapster_t *t, uint16_t max_press_ms)
{
    uint8_t a[2];
    tp_put_u16(a, max_press_ms);
    return transact(t, TP_CMD_SET_LIMITS, a, 2, NULL, NULL, NULL);
}

int tapster_set_host_timeout(tapster_t *t, uint16_t timeout_ms, uint16_t *in_force)
{
    uint8_t a[2], r[TP_MSG_SIZE];
    tp_put_u16(a, timeout_ms);
    int e = transact(t, TP_CMD_SET_HOST_TIMEOUT, a, 2, r, NULL, NULL);
    if (in_force && (e == TAPSTER_OK || e == TAPSTER_E_ARG))
        *in_force = tp_get_u16(&r[3]);
    return e;
}

int tapster_set_events(tapster_t *t, uint16_t mask)
{
    uint8_t a[2];
    tp_put_u16(a, mask);
    return transact(t, TP_CMD_SET_EVENTS, a, 2, NULL, NULL, NULL);
}

int tapster_tip_timing(tapster_t *t, uint8_t tips, uint16_t press_ms, uint16_t settle_ms)
{
    uint8_t a[5] = {tips};
    tp_put_u16(&a[1], press_ms);
    tp_put_u16(&a[3], settle_ms);
    return transact(t, TP_CMD_TIP_TIMING, a, 5, NULL, NULL, NULL);
}

int tapster_tip_init(tapster_t *t, uint8_t tips, int timeout_ms, uint8_t *ok, uint8_t *verified)
{
    int e = transact(t, TP_CMD_TIP_INIT, &tips, 1, NULL, NULL, NULL);
    if (e)
        return e;
    uint8_t seq = t->seq;
    uint64_t deadline = tapster_host_ns() + (uint64_t)timeout_ms * 1000000u;
    tapster_event_t ev;
    // Keep unrelated events: re-queue them after INIT_DONE is found.
    uint8_t keep[EVQ_LEN][TP_MSG_SIZE];
    int nkeep = 0;
    for (;;) {
        int64_t left = (int64_t)(deadline - tapster_host_ns()) / 1000000;
        if (left <= 0) {
            e = TAPSTER_E_TIMEOUT;
            break;
        }
        e = tapster_next_event(t, &ev, (int)left);
        if (e)
            break;
        if (ev.type == TP_EV_INIT_DONE && ev.seq == seq) {
            if (ok)
                *ok = ev.u.init.ok;
            if (verified)
                *verified = ev.u.init.verified;
            break;
        }
        if (nkeep < EVQ_LEN)
            memcpy(keep[nkeep++], ev.raw, TP_MSG_SIZE);
    }
    for (int i = 0; i < nkeep; i++)
        evq_push(t, keep[i]);
    return e;
}

int tapster_pulse(tapster_t *t, uint8_t tips, uint32_t width_us, uint32_t period_us,
                  uint8_t count, uint8_t *seq)
{
    uint32_t w = (width_us + TP_PULSE_UNIT_US / 2) / TP_PULSE_UNIT_US;
    uint32_t p = (period_us + TP_PULSE_UNIT_US / 2) / TP_PULSE_UNIT_US;
    if (w == 0 || w > 0xFFFF || p > 0xFFFF)
        return TAPSTER_E_ARG;
    uint8_t a[6] = {tips};
    tp_put_u16(&a[1], (uint16_t)w);
    tp_put_u16(&a[3], (uint16_t)p);
    a[5] = count;
    int e = transact(t, TP_CMD_PULSE, a, 6, NULL, NULL, NULL);
    if (!e && seq)
        *seq = t->seq;
    return e;
}

int tapster_abort(tapster_t *t, uint8_t tips)
{
    return transact(t, TP_CMD_ABORT, &tips, 1, NULL, NULL, NULL);
}

int tapster_set_level(tapster_t *t, uint8_t tips, uint8_t signal, uint8_t level)
{
    uint8_t a[3] = {tips, signal, level};
    return transact(t, TP_CMD_SET_LEVEL, a, 3, NULL, NULL, NULL);
}

int tapster_set_probe(tapster_t *t, uint8_t mode, uint8_t arg)
{
    uint8_t a[2] = {mode, arg};
    return transact(t, TP_CMD_SET_PROBE, a, 2, NULL, NULL, NULL);
}

int tapster_bootloader(tapster_t *t)
{
    uint8_t a[4];
    tp_put_u32(a, TP_BOOTLOADER_MAGIC);
    return transact(t, TP_CMD_BOOTLOADER, a, 4, NULL, NULL, NULL);
}

static void decode_event(const uint8_t *m, tapster_event_t *ev)
{
    memset(ev, 0, sizeof(*ev));
    memcpy(ev->raw, m, TP_MSG_SIZE);
    ev->type = m[0];
    ev->seq = m[1];
    switch (m[0]) {
    case TP_EV_EDGE:
    case TP_EV_CAPTURE:
        ev->u.edge.tip = m[2];
        ev->u.edge.level = m[3];
        ev->u.edge.time_us = tp_get_u32(&m[4]);
        break;
    case TP_EV_INIT_DONE:
        ev->u.init.tips = m[2];
        ev->u.init.ok = m[3];
        ev->u.init.verified = m[4];
        break;
    case TP_EV_PULSE_DONE:
        ev->u.pulse_done.tips = m[2];
        ev->u.pulse_done.pulses = tp_get_u16(&m[3]);
        break;
    case TP_EV_SAFETY:
        ev->u.safety.tips = m[2];
        ev->u.safety.reason = m[3];
        break;
    case TP_EV_OVERFLOW:
        ev->u.overflow.lost = tp_get_u16(&m[2]);
        break;
    default:
        break;
    }
}

int tapster_next_event(tapster_t *t, tapster_event_t *ev, int timeout_ms)
{
    uint64_t deadline = tapster_host_ns() + (uint64_t)(timeout_ms < 0 ? 0 : timeout_ms) * 1000000u;
    for (;;) {
        while (t->evq_tail != t->evq_head) {
            const uint8_t *m = t->evq[t->evq_tail];
            t->evq_tail = (t->evq_tail + 1) % EVQ_LEN;
            if (m[0] == 0xFF || m[0] == TP_EV_TIME_TX)
                continue; // consumed by / meant for tapster_time_sample
            decode_event(m, ev);
            return TAPSTER_OK;
        }
        int wait = -1;
        if (timeout_ms >= 0) {
            int64_t left = (int64_t)(deadline - tapster_host_ns()) / 1000000;
            if (left <= 0)
                return TAPSTER_E_TIMEOUT;
            wait = (int)left;
        }
        int g = read_report(t, wait, 0, 0, NULL);
        if (g < 0)
            return g;
    }
}
