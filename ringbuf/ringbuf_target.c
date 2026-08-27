// Hot-loop target for the ringbuf uprobe benchmark.  benchmark_target_func is
// the uprobe attach point; the loop measures wall-clock ns per call.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

__attribute__((noinline))
unsigned long benchmark_target_func(unsigned long a, unsigned long b) {
    asm volatile("" : "+r"(a), "+r"(b));
    return a + b;
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

int main(int argc, char **argv) {
    uint64_t iters = argc > 1 ? strtoull(argv[1], NULL, 10) : 1000000;
    int wait = argc > 2 && argv[2][0] == 'w';
    /* optional busy-wait between calls, to emulate a realistic event rate
     * (an OSD emits ~10k events/s, not millions) */
    uint64_t spin_ns = argc > 3 ? strtoull(argv[3], NULL, 10) : 0;

    printf("[TARGET] pid=%d iters=%lu spin_ns=%lu\n", getpid(), iters, spin_ns);
    fflush(stdout);
    if (wait) getchar();   /* loader attaches, then sends a newline */

    unsigned long a = 1, b = 2;
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < iters; i++) {
        benchmark_target_func(a, b);
        if (spin_ns) {
            uint64_t until = now_ns() + spin_ns;
            while (now_ns() < until) ;
        }
    }
    uint64_t dt = now_ns() - t0;

    printf("[RESULT] calls=%lu elapsed_ns=%lu ns_per_call=%.2f\n",
           iters, dt, (double)dt / iters);
    return 0;
}
