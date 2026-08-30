// Hot-loop target for the ringbuf uprobe benchmark.  benchmark_target_func is
// the uprobe attach point; the loop measures wall-clock ns per call.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <string.h>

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

struct worker { uint64_t iters, spin_ns, elapsed, call_ns; size_t thrash; char *buf; };

static void *worker_fn(void *arg) {
    struct worker *w = arg;
    unsigned long a = 1, b = 2;
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < w->iters; i++) {
        uint64_t c0 = now_ns();              /* time only the probed call */
        benchmark_target_func(a, b);
        w->call_ns += now_ns() - c0;
        if (w->thrash) {
            /* evict caches/TLB like a busy OSD would between two hits */
            /* one ordinary store per cache line: glibc memset() would use
             * non-temporal stores that bypass L2 and evict nothing */
            for (size_t off = 0; off < w->thrash; off += 64) ((volatile char *)w->buf)[off] = (char)i;
        } else if (w->spin_ns) {
            uint64_t until = now_ns() + w->spin_ns;
            while (now_ns() < until) ;
        }
    }
    w->elapsed = now_ns() - t0;
    return NULL;
}

int main(int argc, char **argv) {
    uint64_t iters = argc > 1 ? strtoull(argv[1], NULL, 10) : 1000000;
    int wait = argc > 2 && argv[2][0] == 'w';
    /* optional busy-wait between calls, to emulate a realistic event rate
     * (an OSD emits ~10k events/s, not millions) */
    uint64_t spin_ns = argc > 3 ? strtoull(argv[3], NULL, 10) : 0;
    /* producer threads: an OSD has many shard threads hitting the same
     * probe (and the same ring buffer) from different cores */
    int nthreads = argc > 4 ? atoi(argv[4]) : 1;
    if (nthreads < 1) nthreads = 1;
    /* optional: MB of memory to memset between calls (cold-cache emulation) */
    size_t thrash = argc > 5 ? strtoull(argv[5], NULL, 10) << 20 : 0;

    printf("[TARGET] pid=%d iters=%lu spin_ns=%lu threads=%d thrash_mb=%zu\n", getpid(), iters, spin_ns, nthreads, thrash >> 20);
    fflush(stdout);
    if (wait) getchar();   /* loader attaches, then sends a newline */

    pthread_t th[nthreads]; struct worker w[nthreads];
    for (int i = 0; i < nthreads; i++) {
        w[i].iters = iters; w[i].spin_ns = spin_ns; w[i].elapsed = 0; w[i].call_ns = 0;
        w[i].thrash = thrash; w[i].buf = thrash ? malloc(thrash) : NULL;
        pthread_create(&th[i], NULL, worker_fn, &w[i]);
    }
    uint64_t max_elapsed = 0, call_ns = 0;
    for (int i = 0; i < nthreads; i++) {
        pthread_join(th[i], NULL);
        if (w[i].elapsed > max_elapsed) max_elapsed = w[i].elapsed;
        call_ns += w[i].call_ns;
    }
    /* ns_per_call is per thread (slowest thread), i.e. per-hit latency */
    /* ns_per_call: the probed call only (excludes spin/thrash); ns_per_iter: whole loop body */
    printf("[RESULT] calls=%lu elapsed_ns=%lu ns_per_call=%.2f ns_per_iter=%.2f\n",
           iters * nthreads, call_ns, (double)call_ns / (iters * nthreads), (double)max_elapsed / iters);
    return 0;
}
