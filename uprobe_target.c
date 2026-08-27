#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>
#include <getopt.h>
#include <sys/syscall.h>

/* Target function that will be attached with uprobe/uretprobe */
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
    uint64_t duration_sec;
    pthread_barrier_t *barrier;
    volatile int *stop_flag;
    uint64_t completed_iters;
    uint64_t elapsed_ns;
} thread_data_t;

void *worker_func(void *arg) {
    thread_data_t *data = (thread_data_t *)arg;
    uint64_t count = 0;
    unsigned long a = 1, b = 2;

    /* Synchronize start across all threads */
    pthread_barrier_wait(data->barrier);

    uint64_t start = get_time_ns();

    if (data->duration_sec > 0) {
        while (!(*data->stop_flag)) {
            benchmark_target_func(a, b);
            count++;
        }
    } else {
        uint64_t target = data->iterations;
        for (uint64_t i = 0; i < target; i++) {
            benchmark_target_func(a, b);
        }
        count = target;
    }

    uint64_t end = get_time_ns();
    data->completed_iters = count;
    data->elapsed_ns = end - start;

    return NULL;
}

int main(int argc, char *argv[]) {
    int num_threads = 1;
    uint64_t iterations = 5000000;
    uint64_t duration_sec = 0;
    int wait_mode = 0;

    static struct option long_options[] = {
        {"threads", required_argument, 0, 't'},
        {"iters", required_argument, 0, 'n'},
        {"duration", required_argument, 0, 'd'},
        {"wait", no_argument, 0, 'w'},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "t:n:d:wh", long_options, NULL)) != -1) {
        switch (opt) {
            case 't':
                num_threads = atoi(optarg);
                if (num_threads < 1) num_threads = 1;
                break;
            case 'n':
                iterations = strtoull(optarg, NULL, 10);
                break;
            case 'd':
                duration_sec = strtoull(optarg, NULL, 10);
                break;
            case 'w':
                wait_mode = 1;
                break;
            case 'h':
            default:
                printf("Usage: %s [-t threads] [-n iterations] [-d duration_sec] [-w (wait for enter)]\n", argv[0]);
                return 0;
        }
    }

    printf("[TARGET] PID: %d, Target function addr: %p\n", getpid(), (void*)benchmark_target_func);
    printf("[TARGET] Threads: %d, Mode: %s (%lu %s)\n",
           num_threads,
           duration_sec > 0 ? "duration" : "fixed-iterations",
           duration_sec > 0 ? duration_sec : iterations,
           duration_sec > 0 ? "seconds" : "iters/thread");

    if (wait_mode) {
        printf("[TARGET] Press Enter to start benchmark (or attach probe now)...");
        fflush(stdout);
        getchar();
    }

    pthread_t threads[num_threads];
    thread_data_t tdata[num_threads];
    pthread_barrier_t barrier;
    volatile int stop_flag = 0;

    pthread_barrier_init(&barrier, NULL, num_threads);

    for (int i = 0; i < num_threads; i++) {
        tdata[i].thread_id = i;
        tdata[i].iterations = iterations;
        tdata[i].duration_sec = duration_sec;
        tdata[i].barrier = &barrier;
        tdata[i].stop_flag = &stop_flag;
        tdata[i].completed_iters = 0;
        tdata[i].elapsed_ns = 0;
        pthread_create(&threads[i], NULL, worker_func, &tdata[i]);
    }

    if (duration_sec > 0) {
        sleep(duration_sec);
        stop_flag = 1;
    }

    uint64_t total_iters = 0;
    uint64_t max_elapsed = 0;

    for (int i = 0; i < num_threads; i++) {
        pthread_join(threads[i], NULL);
        total_iters += tdata[i].completed_iters;
        if (tdata[i].elapsed_ns > max_elapsed) {
            max_elapsed = tdata[i].elapsed_ns;
        }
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
