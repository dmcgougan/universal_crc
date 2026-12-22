#ifndef PERF_CLOCK_H
#define PERF_CLOCK_H

/* Include this header before system headers in both timing drivers. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

/* A thread-local hardware count follows the benchmark across context switches. */
struct counter {
    uint64_t cycles, enabled, running;
};

struct timing {
    double seconds;
    double cycles;  /* Zero means unavailable. */
};

static int require_cycles;
#ifdef SYS_perf_event_open
static int cycle_fd = -1;
#endif

static void open_counter(void)
{
    const char *mode = getenv("PERF_CYCLES");
    if (mode && !strcmp(mode, "off")) return;
    require_cycles = mode && !strcmp(mode, "required");
    if (mode && !require_cycles && strcmp(mode, "auto")) {
        fprintf(stderr, "PERF_CYCLES must be auto, off or required\n");
        exit(1);
    }
#ifdef SYS_perf_event_open
    struct perf_event_attr attr = {
        .size = sizeof(attr),
        .type = PERF_TYPE_HARDWARE,
        .config = PERF_COUNT_HW_CPU_CYCLES,
        .exclude_kernel = 1,
        .exclude_hv = 1,
        .pinned = 1,
        .read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING
    };
    cycle_fd = (int)syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
    if (cycle_fd >= 0) return;
    if (require_cycles) perror("perf_event_open");
#endif
    if (require_cycles) {
        fprintf(stderr, "Hardware cycle counter unavailable\n");
        exit(1);
    }
}

static struct counter read_counter(void)
{
#ifdef SYS_perf_event_open
    struct counter c;
    if (cycle_fd >= 0 && read(cycle_fd, &c, sizeof(c)) == sizeof(c)) return c;
#endif
    return (struct counter){0};
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* Read counters outside the wall-clock interval, once per batch of calls. */
static struct timing finish(double start, struct counter before)
{
    struct timing t = {now() - start, 0};
    struct counter after = read_counter();
    /* Never extrapolate a partially scheduled count. */
    if (before.running && after.running > before.running && after.cycles > before.cycles &&
        after.running - before.running == after.enabled - before.enabled) {
        t.cycles = (double)(after.cycles - before.cycles);
    } else if (require_cycles) {
        fprintf(stderr, "Incomplete hardware cycle count\n");
        exit(1);
    }
    return t;
}

#endif
