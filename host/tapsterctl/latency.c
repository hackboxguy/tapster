// SPDX-License-Identifier: GPL-2.0-or-later
//
// tapsterctl latency — tap -> evdev touch event latency on the same host
// (spec §7.3, mode B). Linux only.
//
// Taps are sent one at a time with a random gap, so the taps do not
// phase-lock to the touch panel's scan (spec §7.1a). Edge times come from the
// device and are mapped to CLOCK_MONOTONIC with the TIME_TX clock sync; the
// evdev device is switched to CLOCK_MONOTONIC with EVIOCSCLOCKID.

#define _GNU_SOURCE

#include "latency.h"

#ifdef __linux__

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#define MAX_TOUCH 8192
#define MATCH_WINDOW_NS 500000000ull // a touch must follow its edge within 500 ms

typedef struct {
    uint64_t t_ns;    // kernel event timestamp
    uint64_t rd_ns;   // when read() returned it to this process
    int      down;    // 1 = touch down, 0 = up
    int      x, y;
} touch_t;

static touch_t touches[MAX_TOUCH];
static atomic_int ntouch;
static atomic_int stop_reader;
static int     have_btn_touch; // driver reports BTN_TOUCH (else use tracking id)
static int     cur_x = -1, cur_y = -1;

static void evdev_drain(int fd)
{
    struct input_event ev[64];
    for (;;) {
        ssize_t r = read(fd, ev, sizeof(ev));
        if (r <= 0)
            return;
        uint64_t rd = tapster_host_ns();
        for (size_t i = 0; i < (size_t)r / sizeof(ev[0]); i++) {
            const struct input_event *e = &ev[i];
            uint64_t t = (uint64_t)e->input_event_sec * 1000000000ull +
                         (uint64_t)e->input_event_usec * 1000ull;
            int down = -1;
            if (e->type == EV_ABS && (e->code == ABS_MT_POSITION_X || e->code == ABS_X))
                cur_x = e->value;
            else if (e->type == EV_ABS && (e->code == ABS_MT_POSITION_Y || e->code == ABS_Y))
                cur_y = e->value;
            else if (e->type == EV_KEY && e->code == BTN_TOUCH) {
                have_btn_touch = 1;
                down = e->value != 0;
            } else if (e->type == EV_ABS && e->code == ABS_MT_TRACKING_ID && !have_btn_touch)
                down = e->value >= 0;
            int n = atomic_load(&ntouch);
            if (down >= 0 && n < MAX_TOUCH) {
                // position arrives in the same SYN frame, usually before the key
                touches[n] = (touch_t){t, rd, down, cur_x, cur_y};
                atomic_store(&ntouch, n + 1);
            }
        }
    }
}

// Reader thread: blocks in poll() on the evdev fd and reads each event as
// soon as it is delivered, like an application's input thread would.
static void *reader(void *arg)
{
    int fd = *(int *)arg;
    while (!atomic_load(&stop_reader)) {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 50) > 0)
            evdev_drain(fd);
    }
    return NULL;
}

// ---- Driver stage trace (/proc/<module>_latency, himax drivers) ------------
typedef struct {
    uint64_t irq, thread, read, pre, post;
    unsigned fingers;
} drv_rec_t;

static drv_rec_t *drv;
static int        ndrv, cap_drv, drv_off, drv_lost;

// Read and drain the driver's records; keep them unless `discard`.
static int driver_trace_read(const char *path, int discard)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#') {
            int tr, its;
            unsigned lost;
            if (sscanf(line, "# trace=%d irq_ts=%d lost=%u", &tr, &its, &lost) == 3) {
                drv_off |= !tr;
                if (!discard)
                    drv_lost += (int)lost;
            }
            continue;
        }
        drv_rec_t r;
        unsigned seq;
        unsigned long long a, b, c, d, e;
        if (sscanf(line, "%u %u %llu %llu %llu %llu %llu", &seq, &r.fingers, &a, &b, &c, &d, &e) != 7)
            continue;
        if (discard)
            continue;
        r.irq = a, r.thread = b, r.read = c, r.pre = d, r.post = e;
        if (ndrv == cap_drv) {
            cap_drv = cap_drv ? cap_drv * 2 : 1024;
            drv = realloc(drv, sizeof(*drv) * (size_t)cap_drv);
        }
        drv[ndrv++] = r;
    }
    fclose(f);
    return 0;
}

// The driver report whose input_sync produced the evdev event at t_ns.
static const drv_rec_t *driver_trace_find(uint64_t t_ns)
{
    for (int i = 0; i < ndrv; i++)
        if (drv[i].fingers && drv[i].pre <= t_ns + 50000 && t_ns <= drv[i].post + 50000)
            return &drv[i];
    return NULL;
}

// ---- Piecewise clock map ----------------------------------------------------
// The host CLOCK_MONOTONIC rate is slewed by NTP (strongly so shortly after
// boot), so one drift value per run is not enough: re-sync every few seconds
// and interpolate between the sync points.
#define RESYNC_NS   10000000000ull
#define MAX_ANCHOR  1024

typedef struct { uint64_t dev_us, host_ns; } anchor_t;
static anchor_t anchors[MAX_ANCHOR];
static int      nanchor;

static void anchor_add(const tapster_clock_t *c)
{
    if (nanchor < MAX_ANCHOR)
        anchors[nanchor++] = (anchor_t){c->ref_dev_us, c->ref_host_ns};
}

static uint64_t dev_to_host(const tapster_clock_t *last, uint32_t dev32)
{
    if (nanchor < 2)
        return tapster_clock_to_host_ns(last, dev32);
    // extend to 64 bit around the first anchor (valid +-35 min)
    uint64_t d = anchors[0].dev_us + (uint64_t)(int64_t)(int32_t)(dev32 - (uint32_t)anchors[0].dev_us);
    int k = 0;
    while (k < nanchor - 2 && d >= anchors[k + 1].dev_us)
        k++;
    const anchor_t *a = &anchors[k], *b = &anchors[k + 1];
    double rate = (double)(int64_t)(b->host_ns - a->host_ns) / (double)(int64_t)(b->dev_us - a->dev_us);
    return a->host_ns + (uint64_t)(int64_t)((double)(int64_t)(d - a->dev_us) * rate);
}

static void sleep_ms(double ms)
{
    struct timespec ts = {(time_t)(ms / 1000), (long)(fmod(ms, 1000.0) * 1e6)};
    while (nanosleep(&ts, &ts) && errno == EINTR) {
    }
}

static const char *sched_desc(void)
{
    static char buf[64];
    int pol = sched_getscheduler(0);
    struct sched_param sp;
    sched_getparam(0, &sp);
    errno = 0;
    int nice_v = getpriority(PRIO_PROCESS, 0);
    if (pol == SCHED_FIFO || pol == SCHED_RR)
        snprintf(buf, sizeof(buf), "%s prio %d", pol == SCHED_FIFO ? "SCHED_FIFO" : "SCHED_RR",
                 sp.sched_priority);
    else
        snprintf(buf, sizeof(buf), "SCHED_OTHER nice %d", nice_v);
    return buf;
}

static int cmp_dbl(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static void stats(const char *name, double *v, int n)
{
    if (n == 0) {
        printf("%-26s no samples\n", name);
        return;
    }
    double sum = 0, sq = 0;
    for (int i = 0; i < n; i++)
        sum += v[i];
    double mean = sum / n;
    for (int i = 0; i < n; i++)
        sq += (v[i] - mean) * (v[i] - mean);
    double *s = malloc(sizeof(double) * (size_t)n);
    memcpy(s, v, sizeof(double) * (size_t)n);
    qsort(s, (size_t)n, sizeof(double), cmp_dbl);
    printf("%-26s min %7.2f  median %7.2f  mean %7.2f  p95 %7.2f  max %7.2f  sd %5.2f ms\n",
           name, s[0], s[n / 2], mean, s[(int)(0.95 * (n - 1))], s[n - 1], sqrt(sq / n));
    free(s);
}

int cmd_latency(tapster_t *t, const latency_opts_t *o)
{
    int fd = open(o->evdev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "tapsterctl: %s: %s\n", o->evdev, strerror(errno));
        return 1;
    }
    int clk_id = CLOCK_MONOTONIC;
    if (ioctl(fd, EVIOCSCLOCKID, &clk_id) < 0) {
        fprintf(stderr, "tapsterctl: EVIOCSCLOCKID: %s\n", strerror(errno));
        close(fd);
        return 1;
    }
    char name[128] = "?";
    ioctl(fd, EVIOCGNAME(sizeof(name)), name);

    uint32_t *down_us = calloc((size_t)o->count, sizeof(uint32_t));
    uint32_t *up_us = calloc((size_t)o->count, sizeof(uint32_t));
    int *got = calloc((size_t)o->count, sizeof(int));
    tapster_clock_t clk = {0};
    int e = tapster_clock_sync(t, 200, &clk, 0);
    nanchor = 0;
    anchor_add(&clk);
    uint64_t last_sync = tapster_host_ns();
    if (e) {
        fprintf(stderr, "tapsterctl: sync: %s\n", tapster_strerror(e));
        close(fd);
        return 1;
    }
    if (o->driver_trace) {
        ndrv = drv_lost = drv_off = 0;
        if (driver_trace_read(o->driver_trace, 1) < 0) {
            fprintf(stderr, "tapsterctl: %s: %s\n", o->driver_trace, strerror(errno));
            close(fd);
            return 1;
        }
        if (drv_off)
            fprintf(stderr, "tapsterctl: warning: driver trace is off (echo 1 > "
                            "/sys/module/<module>/parameters/latency_trace)\n");
    }
    srand((unsigned)tapster_host_ns());
    evdev_drain(fd);
    atomic_store(&ntouch, 0);
    atomic_store(&stop_reader, 0);
    pthread_t rd_thread;
    if (pthread_create(&rd_thread, NULL, reader, &fd) != 0) {
        fprintf(stderr, "tapsterctl: cannot start evdev reader thread\n");
        close(fd);
        return 1;
    }
    printf("scheduling: %s (evdev reader thread inherits it)\n", sched_desc());
    printf("latency: %d taps of %.1f ms on tip mask 0x%02x, gap %.0f + 0..%.0f ms, touches from "
           "%s (%s)\n",
           o->count, o->width_ms, o->tips, o->gap_ms, o->jitter_ms, o->evdev, name);

    uint32_t width_us = (uint32_t)(o->width_ms * 1000 + 0.5);
    for (int i = 0; i < o->count; i++) {
        uint8_t seq;
        e = tapster_pulse(t, o->tips, width_us, width_us * 2, 1, &seq);
        if (e) {
            fprintf(stderr, "tapsterctl: tap %d: %s\n", i, tapster_strerror(e));
            break;
        }
        uint64_t deadline = tapster_host_ns() + (uint64_t)(o->width_ms + 1000) * 1000000u;
        for (;;) {
            tapster_event_t ev;
            int r = tapster_next_event(t, &ev, 5);
            if (r == TAPSTER_OK && ev.seq == seq) {
                if (ev.type == TP_EV_EDGE && ev.u.edge.level)
                    down_us[i] = ev.u.edge.time_us, got[i] |= 1;
                else if (ev.type == TP_EV_EDGE)
                    up_us[i] = ev.u.edge.time_us, got[i] |= 2;
                else if (ev.type == TP_EV_PULSE_DONE)
                    break;
            } else if (r != TAPSTER_OK && r != TAPSTER_E_TIMEOUT) {
                fprintf(stderr, "tapsterctl: %s\n", tapster_strerror(r));
                goto out;
            }
            if (tapster_host_ns() > deadline) {
                fprintf(stderr, "tapsterctl: tap %d: no PULSE_DONE\n", i);
                goto out;
            }
        }
        double gap = o->gap_ms + o->jitter_ms * (rand() / (double)RAND_MAX);
        sleep_ms(gap);
        if (tapster_host_ns() - last_sync > RESYNC_NS) {
            tapster_clock_t c2 = clk;
            if (tapster_clock_sync(t, 100, &c2, 1) == 0) {
                clk = c2;
                anchor_add(&clk);
            }
            last_sync = tapster_host_ns();
        }
        if (o->driver_trace && (i + 1) % 20 == 0)
            driver_trace_read(o->driver_trace, 0); // drain before the ring fills
        if (!o->quiet && (i + 1) % 10 == 0) {
            printf("  %d/%d\r", i + 1, o->count);
            fflush(stdout);
        }
    }
out:
    sleep_ms(300); // late release events
    atomic_store(&stop_reader, 1);
    pthread_join(rd_thread, NULL);
    if (o->driver_trace)
        driver_trace_read(o->driver_trace, 0);
    {
        tapster_clock_t c2 = clk;
        if (tapster_clock_sync(t, 200, &c2, 1) == 0) {
            clk = c2;
            anchor_add(&clk);
        }
    }
    close(fd);

    // Match: each tap edge to the first touch event of the same kind after it.
    double *ld = malloc(sizeof(double) * (size_t)o->count);
    double *lu = malloc(sizeof(double) * (size_t)o->count);
    double *held = malloc(sizeof(double) * (size_t)o->count);
    double *rdl = malloc(sizeof(double) * (size_t)o->count);
    double *app = malloc(sizeof(double) * (size_t)o->count);
    int nd = 0, nu = 0, nh = 0, nr = 0, missed = 0, used = 0, ns = 0;
    double *s_int = malloc(sizeof(double) * (size_t)o->count);
    double *s_thr = malloc(sizeof(double) * (size_t)o->count);
    double *s_rd = malloc(sizeof(double) * (size_t)o->count);
    double *s_rep = malloc(sizeof(double) * (size_t)o->count);
    FILE *csv = o->csv ? fopen(o->csv, "w") : NULL;
    if (o->csv && !csv)
        fprintf(stderr, "tapsterctl: %s: %s\n", o->csv, strerror(errno));
    if (csv)
        fprintf(csv, "tap,tip_down_ns,tip_up_ns,touch_down_ns,touch_up_ns,down_ms,up_ms,x,y\n");
    for (int i = 0; i < o->count; i++) {
        if (got[i] != 3)
            continue;
        uint64_t hd = dev_to_host(&clk, down_us[i]);
        uint64_t hu = dev_to_host(&clk, up_us[i]);
        // A touch belongs to this tap only if it comes before the next tap:
        // otherwise a missed tap would borrow the next tap's touch.
        uint64_t end_d = hd + MATCH_WINDOW_NS, end_u = hu + MATCH_WINDOW_NS;
        for (int j = i + 1; j < o->count; j++) {
            if (got[j] != 3)
                continue;
            uint64_t nd = dev_to_host(&clk, down_us[j]);
            if (nd < end_d)
                end_d = nd;
            if (nd < end_u)
                end_u = nd;
            break;
        }
        const touch_t *td = NULL, *tu = NULL;
        for (int k = 0; k < ntouch; k++) {
            if (!td && touches[k].down && touches[k].t_ns > hd && touches[k].t_ns < end_d)
                td = &touches[k];
            if (!tu && !touches[k].down && touches[k].t_ns > hu && touches[k].t_ns < end_u)
                tu = &touches[k];
        }
        if (!td)
            tu = NULL; // a release without a press is not this tap's
        if (!td) {
            missed++;
            if (o->verbose)
                printf("tap %3d: no touch\n", i);
        } else {
            used++;
            ld[nd++] = (double)(td->t_ns - hd) / 1e6;
            const drv_rec_t *dr = o->driver_trace ? driver_trace_find(td->t_ns) : NULL;
            if (dr && dr->irq && dr->irq > hd) {
                s_int[ns] = (double)(dr->irq - hd) / 1e6;
                s_thr[ns] = (double)(dr->thread - dr->irq) / 1e6;
                s_rd[ns] = (double)(dr->read - dr->thread) / 1e6;
                s_rep[ns++] = (double)(dr->post - dr->read) / 1e6;
            }
            rdl[nr] = (double)(td->rd_ns - td->t_ns) / 1e6;
            app[nr++] = (double)(td->rd_ns - hd) / 1e6;
        }
        if (tu)
            lu[nu++] = (double)(tu->t_ns - hu) / 1e6;
        if (td && tu && tu->t_ns > td->t_ns)
            held[nh++] = (double)(tu->t_ns - td->t_ns) / 1e6;
        if (o->verbose && td)
            printf("tap %3d: down %7.2f ms  up %7.2f ms  at (%d,%d)\n", i,
                   (double)(td->t_ns - hd) / 1e6, tu ? (double)(tu->t_ns - hu) / 1e6 : NAN,
                   td->x, td->y);
        if (csv)
            fprintf(csv, "%d,%llu,%llu,%llu,%llu,%.3f,%.3f,%d,%d\n", i, (unsigned long long)hd,
                    (unsigned long long)hu, td ? (unsigned long long)td->t_ns : 0ull,
                    tu ? (unsigned long long)tu->t_ns : 0ull,
                    td ? (double)(td->t_ns - hd) / 1e6 : NAN,
                    tu ? (double)(tu->t_ns - hu) / 1e6 : NAN, td ? td->x : -1, td ? td->y : -1);
    }
    if (csv)
        fclose(csv);
    int downs = 0;
    for (int k = 0; k < ntouch; k++)
        downs += touches[k].down;

    double dmin = 1e9, dmax = -1e9;
    for (int k = 1; k < nanchor; k++) {
        double el = (double)(anchors[k].dev_us - anchors[k - 1].dev_us);
        double ppm = (el - (double)(anchors[k].host_ns - anchors[k - 1].host_ns) / 1000.0) / el * 1e6;
        dmin = ppm < dmin ? ppm : dmin;
        dmax = ppm > dmax ? ppm : dmax;
    }
    printf("clock: TIME_TX %s, spread %.1f us, %d sync points, drift %+.1f..%+.1f ppm; evdev: %s\n",
           clk.precise ? "yes" : "no (midpoint, +-0.5 ms)", clk.spread_us, nanchor,
           nanchor > 1 ? dmin : 0.0, nanchor > 1 ? dmax : 0.0,
           have_btn_touch ? "BTN_TOUCH" : "ABS_MT_TRACKING_ID");
    printf("taps %d, touches matched %d, missed %d, other touch-downs %d\n", o->count, used,
           missed, downs - used);
    stats("tip down -> touch down", ld, nd);
    stats("tip up   -> touch up", lu, nu);
    stats("touch held (evdev)", held, nh);
    stats("kernel event -> app read", rdl, nr);
    stats("tip down -> app read", app, nr);
    if (o->driver_trace) {
        printf("driver stages (%s, %d of %d touches matched, %d records%s):\n", o->driver_trace,
               ns, used, ndrv, drv_lost ? ", some LOST" : "");
        stats("  tip down -> INT", s_int, ns);
        stats("  INT -> IRQ thread", s_thr, ns);
        stats("  thread -> I2C read done", s_rd, ns);
        stats("  read -> input_sync", s_rep, ns);
    }
    free(s_int), free(s_thr), free(s_rd), free(s_rep), free(drv);
    drv = NULL;
    free(ld), free(lu), free(held), free(rdl), free(app), free(down_us), free(up_us), free(got);
    return missed ? 2 : 0;
}

#else

#include <stdio.h>

int cmd_latency(tapster_t *t, const latency_opts_t *o)
{
    (void)t;
    (void)o;
    fprintf(stderr, "tapsterctl: latency needs Linux evdev\n");
    return 1;
}

#endif
