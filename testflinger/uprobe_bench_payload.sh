#!/bin/bash
set -x

echo "=== System Info ==="
uname -a
lscpu | grep "Model name\|CPU(s):"

WORKDIR=/tmp/uprobe_bench
mkdir -p "$WORKDIR"
cd "$WORKDIR"

# Mount tracing filesystems
sudo mount -t debugfs none /sys/kernel/debug 2>/dev/null || true
sudo mount -t tracefs nodev /sys/kernel/tracing 2>/dev/null || true
sudo mount -t tracefs nodev /sys/kernel/debug/tracing 2>/dev/null || true
sudo chmod 777 /sys/kernel/debug/tracing 2>/dev/null || true
sudo chmod 777 /sys/kernel/tracing 2>/dev/null || true

# Install build dependencies
sudo apt-get update
sudo apt-get install -y gcc make bpftrace binutils

# Write target benchmark C source
cat << 'TARGET_EOF' > uprobe_target.c
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
#include <getopt.h>

__attribute__((noinline))
unsigned long benchmark_target_func(unsigned long a, unsigned long b) {
    asm volatile("" : "+r"(a), "+r"(b));
    return a + b;
}

static inline uint64_t get_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

typedef struct {
    int thread_id;
    uint64_t iterations;
    pthread_barrier_t *barrier;
    uint64_t completed_iters;
    uint64_t elapsed_ns;
} thread_data_t;

void *worker_func(void *arg) {
    thread_data_t *data = (thread_data_t *)arg;
    unsigned long a = 1, b = 2;
    pthread_barrier_wait(data->barrier);
    uint64_t start = get_time_ns();
    for (uint64_t i = 0; i < data->iterations; i++) {
        benchmark_target_func(a, b);
    }
    uint64_t end = get_time_ns();
    data->completed_iters = data->iterations;
    data->elapsed_ns = end - start;
    return NULL;
}

int main(int argc, char *argv[]) {
    int num_threads = 1;
    uint64_t iterations = 1000000;
    int opt;
    while ((opt = getopt(argc, argv, "t:n:")) != -1) {
        switch (opt) {
            case 't': num_threads = atoi(optarg); break;
            case 'n': iterations = strtoull(optarg, NULL, 10); break;
        }
    }
    pthread_t threads[num_threads];
    thread_data_t tdata[num_threads];
    pthread_barrier_t barrier;
    pthread_barrier_init(&barrier, NULL, num_threads);

    for (int i = 0; i < num_threads; i++) {
        tdata[i].thread_id = i;
        tdata[i].iterations = iterations;
        tdata[i].barrier = &barrier;
        tdata[i].completed_iters = 0;
        tdata[i].elapsed_ns = 0;
        pthread_create(&threads[i], NULL, worker_func, &tdata[i]);
    }
    uint64_t total_iters = 0, max_elapsed = 0;
    for (int i = 0; i < num_threads; i++) {
        pthread_join(threads[i], NULL);
        total_iters += tdata[i].completed_iters;
        if (tdata[i].elapsed_ns > max_elapsed) max_elapsed = tdata[i].elapsed_ns;
    }
    pthread_barrier_destroy(&barrier);
    double total_sec = (double)max_elapsed / 1e9;
    double throughput = (double)total_iters / total_sec;
    double avg_lat_ns = (double)max_elapsed / (double)(total_iters / num_threads);
    printf("[RESULT] Total calls: %lu, Elapsed: %.6f s\n", total_iters, total_sec);
    printf("[RESULT] Throughput: %.2f ops/sec (%.2f Mops/s)\n", throughput, throughput / 1e6);
    printf("[RESULT] Avg Latency: %.2f ns/call\n", avg_lat_ns);
    return 0;
}
TARGET_EOF

gcc -O2 uprobe_target.c -o uprobe_target -lpthread

echo "=== 1. Running Baseline (No Probing) ==="
./uprobe_target -t 1 -n 10000000

TARGET_PATH=$(readlink -f ./uprobe_target)

echo "=== 2. Running bpftrace Uprobe (Entry) ==="
sudo bpftrace -e "uprobe:$TARGET_PATH:benchmark_target_func { @c = count(); }" -c "$TARGET_PATH -t 1 -n 1000000"

echo "=== 3. Running bpftrace Uretprobe (Exit) ==="
sudo bpftrace -e "uretprobe:$TARGET_PATH:benchmark_target_func { @c = count(); }" -c "$TARGET_PATH -t 1 -n 1000000"

echo "=== 4. Running bpftrace Uprobe + Uretprobe (Both) ==="
sudo bpftrace -e "uprobe:$TARGET_PATH:benchmark_target_func { @c = count(); } uretprobe:$TARGET_PATH:benchmark_target_func { @r = count(); }" -c "$TARGET_PATH -t 1 -n 1000000"

echo "=== 5. Running Multi-Thread Scalability (2 Threads) ==="
sudo bpftrace -e "uprobe:$TARGET_PATH:benchmark_target_func { @c = count(); }" -c "$TARGET_PATH -t 2 -n 500000"

echo "=== 6. Running Multi-Thread Scalability (4 Threads) ==="
sudo bpftrace -e "uprobe:$TARGET_PATH:benchmark_target_func { @c = count(); }" -c "$TARGET_PATH -t 4 -n 500000"

echo "=== 7. Running Multi-Thread Scalability (8 Threads) ==="
sudo bpftrace -e "uprobe:$TARGET_PATH:benchmark_target_func { @c = count(); }" -c "$TARGET_PATH -t 8 -n 500000"

echo "=== BENCHMARK SUITE COMPLETE ==="
