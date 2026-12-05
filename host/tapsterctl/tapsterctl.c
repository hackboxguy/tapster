// SPDX-License-Identifier: GPL-2.0-or-later
//
// tapsterctl — command-line control of tapster USB touch actuators.

#define _POSIX_C_SOURCE 200809L

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "latency.h"
#include "tapster.h"

static const char *device;
static uint8_t tips = 0x01;
static double width_ms = 50, period_ms = 200;
static int count = 1;
static int timeout_s = 20;
static int quiet;
static int host_time;
static int sync_samples = 200;
static double drift_s = 0;
static latency_opts_t lat = {.gap_ms = 250, .jitter_ms = 50};
static int count_set, width_set;
static int host_timeout_ms = 2000;
static volatile sig_atomic_t stop_req;

static void usage(void)
{
    puts("usage: tapsterctl [options] <command> [args]\n"
         "\n"
         "commands:\n"
         "  list                       list attached tapster devices\n"
         "  info                       device capabilities\n"
         "  status                     busy / armed / alive tip masks\n"
         "  init                       arm tips (ON -> PLAY, verified via MCU_PULSE)\n"
         "  tap                        pulse tips and print the edge timestamps\n"
         "  abort                      stop pulses / init on tips\n"
         "  level <pulse|on|play> <0|1>  set a tip signal by hand (debug); 1 stays\n"
         "                             in the foreground until Ctrl-C when the\n"
         "                             firmware has the host keep-alive\n"
         "  probe <off|mirror N|low|high>  scope probe output\n"
         "  time                       read the device clock (round trip)\n"
         "  sync                       sync the device clock to CLOCK_MONOTONIC and\n"
         "                             print offset quality (--drift-s=S: resync\n"
         "                             after S seconds to measure drift)\n"
"  latency --evdev=DEV         tap -> touch event latency (Linux, same host):\n"
         "                             single taps with random gaps, matched to\n"
         "                             evdev touch down / up (default 100 x 50 ms)\n"
         "  bootloader                 reboot into the UF2 bootloader (tips are\n"
         "                             switched off first)\n"
         "\n"
         "options:\n"
         "  -d, --device=PATH|SERIAL   device (default: first found)\n"
         "  -t, --tips=LIST            tips, e.g. 0 or 0,2 (default 0)\n"
         "  -w, --width-ms=MS          pulse width (default 50, 0.1 ms steps)\n"
         "  -p, --period-ms=MS         pulse period (default 200)\n"
         "  -n, --count=N              pulses, 1..255, 0 = until Ctrl-C / abort (default 1)\n"
         "      --host-timeout=MS      keep-alive for -n 0 and 'level ... 1': the\n"
         "                             device stops if tapsterctl dies (default 2000,\n"
         "                             200..60000, 0 = off: run on until 'abort')\n"
         "      --timeout=S            init / tap timeout (default 20)\n"
         "  -H, --host-time            tap: print edges in host CLOCK_MONOTONIC\n"
         "                             seconds (synced before and after the run)\n"
         "      --samples=N            TIME exchanges per sync (default 200)\n"
         "      --drift-s=S            sync: resync after S seconds\n"
         "  -q, --quiet                less output\n"
         "  latency options: --evdev=/dev/input/eventN, --gap-ms=MS (250),\n"
         "      --jitter-ms=MS (50, random extra gap), --csv=FILE, -v (per tap),\n"
         "      --driver-trace=/proc/himax_mmi_latency (driver stage breakdown)\n");
}

static int parse_tips(const char *s, uint8_t *mask)
{
    uint8_t m = 0;
    char *copy = strdup(s), *save = NULL;
    for (char *tok = strtok_r(copy, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        char *end;
        long v = strtol(tok, &end, 10);
        if (*end || v < 0 || v >= TP_MAX_TIPS) {
            free(copy);
            return -1;
        }
        m |= (uint8_t)(1u << v);
    }
    free(copy);
    if (!m)
        return -1;
    *mask = m;
    return 0;
}

static void print_mask(const char *label, uint8_t m)
{
    // "armed: tip 0", "armed: tips 0,2", "armed: none"
    char lbl[16];
    snprintf(lbl, sizeof lbl, "%s:", label);
    printf("  %-7s", lbl);
    if (!m) {
        printf(" none\n");
        return;
    }
    printf(" %s", (m & (m - 1)) ? "tips " : "tip ");
    const char *sep = "";
    for (int i = 0; i < TP_MAX_TIPS; i++)
        if (m & (1u << i)) {
            printf("%s%d", sep, i);
            sep = ",";
        }
    printf("\n");
}

static int fail(const char *what, int e)
{
    fprintf(stderr, "tapsterctl: %s: %s\n", what, tapster_strerror(e));
    return 1;
}

static int cmd_list(void)
{
    tapster_devinfo_t l[16];
    int n = tapster_enumerate(l, 16);
    if (n < 0)
        return fail("enumerate", n);
    if (n == 0) {
        fprintf(stderr, "no tapster devices found\n");
        return 1;
    }
    for (int i = 0; i < n && i < 16; i++)
        printf("%s  %04x:%04x  serial %s  %s\n", l[i].path, l[i].vid, l[i].pid, l[i].serial,
               l[i].product);
    return 0;
}

static int cmd_info(tapster_t *t)
{
    tapster_caps_t c;
    int e = tapster_info(t, &c);
    if (e)
        return fail("info", e);
    static const char *variants[] = {"?", "rp2040-zero", "digispark-attiny85"};
    static const char *feats[] = {"edge-timestamps", "time-sync", "multi-tip", "sequence",
                                  "probe-out", "capture-int", "capture-mcu-pulse", "tip-power",
                                  "photodiode", "bootloader-cmd", "tip-readback", "time-tx",
                                  "host-timeout"};
    printf("variant:   %s (%d)\n", c.variant < 3 ? variants[c.variant] : "?", c.variant);
    printf("firmware:  %d.%d.%d (build %d)\n", c.fw_major, c.fw_minor, c.fw_patch, c.fw_build);
    printf("protocol:  %d.%d, %d-byte reports\n", c.proto_major, c.proto_minor, c.report_size);
    printf("features: ");
    for (unsigned b = 0; b < sizeof(feats) / sizeof(feats[0]); b++)
        if (c.features & (1u << b))
            printf(" %s", feats[b]);
    printf("\ntips:      %d\n", c.ntips);
    for (int i = 0; i < c.ntips; i++) {
        uint8_t s = c.tip[i].signals;
        printf("  tip %d: %s%s%s%s press %d ms, settle %d ms\n", i,
               s & TP_TIPSIG_PULSE ? "PULSE " : "", s & TP_TIPSIG_ON ? "ON " : "",
               s & TP_TIPSIG_PLAY ? "PLAY " : "", s & TP_TIPSIG_MCU_PULSE ? "MCU_PULSE " : "",
               c.tip[i].press_ms, c.tip[i].settle_ms);
    }
    return 0;
}

static int cmd_status(tapster_t *t)
{
    tapster_status_t s;
    int e = tapster_status(t, &s);
    if (e)
        return fail("status", e);
    print_mask("busy", s.busy);
    print_mask("armed", s.armed);
    print_mask("alive", s.alive);
    if (s.flags & TP_STATUS_INIT_RUNNING)
        printf("  TIP_INIT running\n");
    return 0;
}

static int cmd_init(tapster_t *t)
{
    uint8_t ok = 0, ver = 0;
    if (!quiet)
        printf("arming tips (up to ~10 s)...\n");
    int e = tapster_tip_init(t, tips, timeout_s * 1000, &ok, &ver);
    if (e)
        return fail("init", e);
    for (int i = 0; i < TP_MAX_TIPS; i++)
        if (tips & (1u << i))
            printf("tip %d: %s%s\n", i, ok & (1u << i) ? "armed" : "FAILED",
                   ok & (1u << i) ? (ver & (1u << i) ? " (verified)" : " (not verified)") : "");
    return (ok & tips) == tips ? 0 : 2;
}

static void print_clock(const tapster_clock_t *c)
{
    printf("sync: %d samples, %s, min round trip %.3f ms, spread %.1f us",
           c->samples, c->precise ? "TIME_TX (precise)" : "midpoint (+-0.5 ms)",
           c->min_rtt_us / 1000.0, c->spread_us);
    if (c->drift_ppm != 0)
        printf(", drift %+.2f ppm", c->drift_ppm);
    printf("\n");
}

static int cmd_sync(tapster_t *t)
{
    tapster_clock_t c = {0};
    int e = tapster_clock_sync(t, sync_samples, &c, 0);
    if (e)
        return fail("sync", e);
    print_clock(&c);
    printf("device %llu us == host %.6f s\n", (unsigned long long)c.ref_dev_us,
           c.ref_host_ns / 1e9);
    if (drift_s > 0) {
        struct timespec ts = {(time_t)drift_s, (long)((drift_s - (time_t)drift_s) * 1e9)};
        nanosleep(&ts, NULL);
        tapster_clock_t old = c;
        if ((e = tapster_clock_sync(t, sync_samples, &c, 1)))
            return fail("sync", e);
        double err = ((double)(int64_t)(tapster_clock_to_host_ns(&old, (uint32_t)c.ref_dev_us) -
                                        c.ref_host_ns)) / 1000.0;
        print_clock(&c);
        printf("without drift correction the old sync would be off by %.1f us after %.1f s\n",
               err, drift_s);
    }
    return 0;
}

// ---- Host keep-alive ---------------------------------------------------------

static void on_signal(int s)
{
    (void)s;
    stop_req = 1;
}

// Switch the device's host timeout on for open-ended activity. Returns 1 when
// the keep-alive is active, 0 when off or not supported (old behaviour), -1 on
// error (already reported).
static int keep_alive_start(tapster_t *t)
{
    if (host_timeout_ms == 0) {
        // A killed tapsterctl leaves its timeout set on the device: switch it
        // off explicitly, or this run-until-abort activity would be released.
        int e = tapster_set_host_timeout(t, 0, NULL);
        if (e && e != TAPSTER_E_UNSUPPORTED)
            return fail("host-timeout", e), -1;
        return 0;
    }
    tapster_caps_t c;
    int e = tapster_info(t, &c);
    if (e)
        return fail("info", e), -1;
    if (!(c.features & TP_FEAT_HOST_TIMEOUT)) {
        fprintf(stderr, "note: firmware %d.%d.%d has no host keep-alive; the activity "
                "continues after tapsterctl exits (stop it with 'tapsterctl abort')\n",
                c.fw_major, c.fw_minor, c.fw_patch);
        return 0;
    }
    if (host_timeout_ms < (int)TP_HOST_TIMEOUT_MIN || host_timeout_ms > (int)TP_HOST_TIMEOUT_MAX) {
        fprintf(stderr, "tapsterctl: --host-timeout must be 0 or %u..%u\n",
                TP_HOST_TIMEOUT_MIN, TP_HOST_TIMEOUT_MAX);
        return -1;
    }
    if ((e = tapster_set_host_timeout(t, (uint16_t)host_timeout_ms, NULL)))
        return fail("host-timeout", e), -1;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal; // no SA_RESTART: wake the sleep at once
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    return 1;
}

// Keep the activity alive until Ctrl-C/SIGTERM, a SAFETY release, or (trains)
// the tips are no longer busy. On a signal: stop the activity (ABORT or level
// 0), then switch the host timeout off. sig < 0 = pulse train.
static int keep_alive_loop(tapster_t *t, int sig)
{
    static const char *reasons[] = {"?", "max press", "USB", "watchdog", "host timeout"};
    int interval_ms = host_timeout_ms / 4 < 500 ? host_timeout_ms / 4 : 500;
    int rc = 0;
    while (!stop_req) {
        struct timespec ts = {interval_ms / 1000, (long)(interval_ms % 1000) * 1000000L};
        nanosleep(&ts, NULL);
        if (stop_req)
            break;
        tapster_status_t s;
        int e = tapster_status(t, &s); // the keep-alive message
        if (e) {
            if (stop_req)
                break; // interrupted by the signal
            return fail("keep-alive", e);
        }
        if (sig < 0 && !(s.busy & tips)) {
            printf("train ended (aborted elsewhere)\n");
            goto off;
        }
        tapster_event_t ev;
        while (tapster_next_event(t, &ev, 0) == TAPSTER_OK) {
            if (ev.type == TP_EV_SAFETY && (ev.u.safety.tips & tips)) {
                uint8_t r = ev.u.safety.reason;
                printf("released by the device: %s\n", r < 5 ? reasons[r] : "?");
                rc = 2;
                goto off;
            }
        }
    }
    {
        int e = sig < 0 ? tapster_abort(t, tips) : tapster_set_level(t, tips, (uint8_t)sig, 0);
        if (e)
            rc = fail("stop", e);
        else
            printf("stopped\n");
    }
off:
    tapster_set_host_timeout(t, 0, NULL);
    return rc;
}

typedef struct { uint8_t tip, level; uint32_t dev_us; } edge_t;

static int cmd_tap(tapster_t *t)
{
    uint8_t seq;
    tapster_clock_t clk = {0};
    edge_t *edges = NULL;
    int nedges = 0;
    if (count < 0 || count > 255)
        return fail("tap", TAPSTER_E_ARG);
    if (host_time) {
        if (count == 0)
            return fail("--host-time needs a bounded --count", TAPSTER_E_ARG);
        int e = tapster_clock_sync(t, sync_samples, &clk, 0);
        if (e)
            return fail("sync", e);
        edges = calloc((size_t)count * 2 * 8, sizeof(edge_t));
        if (!edges)
            return 1;
    }
    int ka = 0;
    if (count == 0 && (ka = keep_alive_start(t)) < 0)
        return 1;
    int e = tapster_pulse(t, tips, (uint32_t)(width_ms * 1000 + 0.5),
                          (uint32_t)(period_ms * 1000 + 0.5), (uint8_t)count, &seq);
    if (e) {
        if (ka)
            tapster_set_host_timeout(t, 0, NULL);
        return fail("tap", e);
    }
    if (count == 0) {
        if (!ka) {
            printf("pulsing until 'tapsterctl abort'\n");
            return 0;
        }
        printf("pulsing until Ctrl-C (host keep-alive %d ms)\n", host_timeout_ms);
        fflush(stdout);
        return keep_alive_loop(t, -1);
    }
    tapster_event_t ev;
    uint32_t first = 0;
    int have_first = 0;
    for (;;) {
        e = tapster_next_event(t, &ev, timeout_s * 1000);
        if (e)
            return fail("waiting for pulses", e);
        if (ev.seq != seq)
            continue;
        if (ev.type == TP_EV_EDGE && host_time) {
            if (nedges < count * 2 * 8)
                edges[nedges++] = (edge_t){ev.u.edge.tip, ev.u.edge.level, ev.u.edge.time_us};
        } else if (ev.type == TP_EV_EDGE && !quiet) {
            if (!have_first) {
                first = ev.u.edge.time_us;
                have_first = 1;
            }
            printf("tip %d %s  t=%10u us  (+%.3f ms)\n", ev.u.edge.tip,
                   ev.u.edge.level ? "down" : "up  ", ev.u.edge.time_us,
                   (uint32_t)(ev.u.edge.time_us - first) / 1000.0);
        } else if (ev.type == TP_EV_PULSE_DONE) {
            if (host_time) {
                // second sync: corrects drift over the run
                tapster_clock_t c2 = clk;
                if (tapster_clock_sync(t, sync_samples, &c2, 1) == 0)
                    clk = c2;
                if (!quiet)
                    print_clock(&clk);
                for (int i = 0; i < nedges; i++)
                    printf("tip %d %s host=%.6f\n", edges[i].tip, edges[i].level ? "down" : "up  ",
                           tapster_clock_to_host_ns(&clk, edges[i].dev_us) / 1e9);
                free(edges);
            }
            printf("done: %d pulse(s)\n", ev.u.pulse_done.pulses);
            return 0;
        }
    }
}

static int cmd_time(tapster_t *t)
{
    uint64_t d, t1, t2;
    int e = tapster_time(t, &d, &t1, &t2);
    if (e)
        return fail("time", e);
    printf("device %llu us, round trip %.3f ms\n", (unsigned long long)d, (t2 - t1) / 1e6);
    return 0;
}

int main(int argc, char **argv)
{
    static const struct option opts[] = {
        {"device", required_argument, 0, 'd'}, {"tips", required_argument, 0, 't'},
        {"width-ms", required_argument, 0, 'w'}, {"period-ms", required_argument, 0, 'p'},
        {"count", required_argument, 0, 'n'}, {"timeout", required_argument, 0, 'T'},
        {"quiet", no_argument, 0, 'q'}, {"host-time", no_argument, 0, 'H'},
        {"evdev", required_argument, 0, 'E'}, {"gap-ms", required_argument, 0, 'G'},
        {"jitter-ms", required_argument, 0, 'J'}, {"csv", required_argument, 0, 'C'},
        {"verbose", no_argument, 0, 'v'}, {"driver-trace", required_argument, 0, 'R'},
        {"samples", required_argument, 0, 'S'}, {"drift-s", required_argument, 0, 'D'},
        {"host-timeout", required_argument, 0, 'K'}, {"help", no_argument, 0, 'h'}, {0, 0, 0, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "d:t:w:p:n:qhHv", opts, NULL)) != -1) {
        switch (c) {
        case 'd': device = optarg; break;
        case 't':
            if (parse_tips(optarg, &tips)) {
                fprintf(stderr, "bad --tips '%s'\n", optarg);
                return 1;
            }
            break;
        case 'w': width_ms = atof(optarg); width_set = 1; break;
        case 'p': period_ms = atof(optarg); break;
        case 'n': count = atoi(optarg); count_set = 1; break;
        case 'T': timeout_s = atoi(optarg); break;
        case 'q': quiet = 1; break;
        case 'H': host_time = 1; break;
        case 'E': lat.evdev = optarg; break;
        case 'G': lat.gap_ms = atof(optarg); break;
        case 'J': lat.jitter_ms = atof(optarg); break;
        case 'C': lat.csv = optarg; break;
        case 'R': lat.driver_trace = optarg; break;
        case 'v': lat.verbose = 1; break;
        case 'S': sync_samples = atoi(optarg); break;
        case 'D': drift_s = atof(optarg); break;
        case 'K': host_timeout_ms = atoi(optarg); break;
        default: usage(); return c == 'h' ? 0 : 1;
        }
    }
    if (optind >= argc) {
        usage();
        return 1;
    }
    const char *cmd = argv[optind];
    if (!strcmp(cmd, "list"))
        return cmd_list();

    int e;
    tapster_t *t = tapster_open(device, &e);
    if (!t)
        return fail("open", e);

    int rc;
    if (!strcmp(cmd, "info")) {
        rc = cmd_info(t);
    } else if (!strcmp(cmd, "status")) {
        rc = cmd_status(t);
    } else if (!strcmp(cmd, "init")) {
        rc = cmd_init(t);
    } else if (!strcmp(cmd, "tap")) {
        rc = cmd_tap(t);
    } else if (!strcmp(cmd, "abort")) {
        e = tapster_abort(t, tips);
        rc = e ? fail("abort", e) : 0;
    } else if (!strcmp(cmd, "level") && optind + 2 < argc) {
        const char *s = argv[optind + 1];
        int sig = !strcmp(s, "pulse") ? TP_SIG_PULSE : !strcmp(s, "on") ? TP_SIG_ON :
                  !strcmp(s, "play") ? TP_SIG_PLAY : -1;
        if (sig < 0) {
            usage();
            rc = 1;
        } else {
            int level = atoi(argv[optind + 2]);
            int ka = level ? keep_alive_start(t) : 0;
            if (ka < 0) {
                rc = 1;
            } else {
                e = tapster_set_level(t, tips, (uint8_t)sig, (uint8_t)level);
                if (e) {
                    if (ka)
                        tapster_set_host_timeout(t, 0, NULL);
                    rc = fail("level", e);
                } else if (ka) {
                    printf("%s held until Ctrl-C (host keep-alive %d ms, max press applies)\n", s,
                           host_timeout_ms);
                    fflush(stdout);
                    rc = keep_alive_loop(t, sig);
                } else {
                    rc = 0;
                }
            }
        }
    } else if (!strcmp(cmd, "probe") && optind + 1 < argc) {
        const char *m = argv[optind + 1];
        if (!strcmp(m, "off"))
            e = tapster_set_probe(t, TP_PROBE_OFF, 0);
        else if (!strcmp(m, "low") || !strcmp(m, "high"))
            e = tapster_set_probe(t, TP_PROBE_MANUAL, !strcmp(m, "high"));
        else if (!strcmp(m, "mirror") && optind + 2 < argc)
            e = tapster_set_probe(t, TP_PROBE_MIRROR, (uint8_t)atoi(argv[optind + 2]));
        else
            e = TAPSTER_E_ARG;
        rc = e ? fail("probe", e) : 0;
    } else if (!strcmp(cmd, "latency")) {
        if (!lat.evdev) {
            fprintf(stderr, "tapsterctl: latency needs --evdev=/dev/input/eventN\n");
            rc = 1;
        } else {
            lat.tips = tips;
            lat.count = count_set ? count : 100;
            lat.width_ms = width_set ? width_ms : 50;
            lat.quiet = quiet;
            rc = lat.count > 0 ? cmd_latency(t, &lat) : 1;
        }
    } else if (!strcmp(cmd, "sync")) {
        rc = cmd_sync(t);
    } else if (!strcmp(cmd, "time")) {
        rc = cmd_time(t);
    } else if (!strcmp(cmd, "bootloader")) {
        e = tapster_bootloader(t);
        rc = e ? fail("bootloader", e) : 0;
        if (!rc)
            printf("rebooting into the bootloader (RPI-RP2 drive)\n");
    } else {
        usage();
        rc = 1;
    }
    tapster_close(t);
    return rc;
}
