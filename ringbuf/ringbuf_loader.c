// Attach one ringbuf benchmark program to benchmark_target_func in the target
// binary, run an optional consumer, and report in-kernel BPF run time
// (BPF_ENABLE_STATS) plus how many records userspace actually consumed.
//
//   ringbuf_loader <bpf.o> <target_bin> <prog_name> <consumer> [pid]
//     consumer: none            no userspace consumer at all
//               poll            ring_buffer__poll() loop (epoll, kernel wakeups)
//               consume:<ms>    ring_buffer__consume() every <ms> (no wakeups needed)
//
// Prints "ATTACHED" once the probe is live; on SIGINT/SIGTERM prints the stats
// and exits.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include <errno.h>
#include <sys/resource.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>

static volatile int stop;
static volatile unsigned long consumed;
static void on_sig(int s) { (void)s; stop = 1; }

static int on_event(void *ctx, void *data, size_t len) {
    (void)ctx; (void)data; (void)len;
    consumed++;
    return 0;
}

struct consumer_arg { struct ring_buffer *rb; int poll; int interval_ms; };

static void *consumer_thread(void *p) {
    struct consumer_arg *a = p;
    while (!stop) {
        if (a->poll) {
            ring_buffer__poll(a->rb, 100);
        } else {
            ring_buffer__consume(a->rb);
            usleep(a->interval_ms * 1000);
        }
    }
    ring_buffer__consume(a->rb);
    return NULL;
}

static int prog_stats(int fd, unsigned long *cnt, unsigned long *ns) {
    struct bpf_prog_info info = {};
    __u32 len = sizeof(info);
    if (bpf_obj_get_info_by_fd(fd, &info, &len)) return -1;
    *cnt = info.run_cnt; *ns = info.run_time_ns;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s <bpf.o> <target_bin> <prog> <none|poll|consume:ms> [pid]\n", argv[0]);
        return 1;
    }
    const char *obj_path = argv[1], *bin = argv[2], *prog_name = argv[3], *cons = argv[4];
    int pid = argc > 5 ? atoi(argv[5]) : -1;

    struct rlimit r = { RLIM_INFINITY, RLIM_INFINITY };
    setrlimit(RLIMIT_MEMLOCK, &r);
    libbpf_set_print(NULL);

    int stats_fd = bpf_enable_stats(BPF_STATS_RUN_TIME);
    if (stats_fd < 0) { perror("bpf_enable_stats"); return 1; }

    struct bpf_object *obj = bpf_object__open_file(obj_path, NULL);
    if (!obj) { fprintf(stderr, "open %s failed\n", obj_path); return 1; }
    struct bpf_program *p;
    bpf_object__for_each_program(p, obj)
        bpf_program__set_autoload(p, strcmp(bpf_program__name(p), prog_name) == 0);
    if (bpf_object__load(obj)) { fprintf(stderr, "load failed\n"); return 1; }
    struct bpf_program *prog = bpf_object__find_program_by_name(obj, prog_name);
    if (!prog) { fprintf(stderr, "no program %s\n", prog_name); return 1; }

    struct ring_buffer *rb = NULL;
    pthread_t tid; int have_thread = 0;
    struct consumer_arg carg = { NULL, 0, 10 };
    if (strcmp(cons, "none") != 0) {
        rb = ring_buffer__new(bpf_map__fd(bpf_object__find_map_by_name(obj, "rb")), on_event, NULL, NULL);
        if (!rb) { fprintf(stderr, "ring_buffer__new failed\n"); return 1; }
        carg.rb = rb;
        if (strcmp(cons, "poll") == 0) carg.poll = 1;
        else if (strncmp(cons, "consume:", 8) == 0) carg.interval_ms = atoi(cons + 8);
        else { fprintf(stderr, "bad consumer %s\n", cons); return 1; }
        pthread_create(&tid, NULL, consumer_thread, &carg);
        have_thread = 1;
    }

    LIBBPF_OPTS(bpf_uprobe_opts, uopts, .func_name = "benchmark_target_func");
    struct bpf_link *link = bpf_program__attach_uprobe_opts(prog, pid, bin, 0, &uopts);
    if (!link) { fprintf(stderr, "attach failed: %s\n", strerror(errno)); return 1; }

    unsigned long cnt0, ns0;
    prog_stats(bpf_program__fd(prog), &cnt0, &ns0);
    printf("ATTACHED prog=%s consumer=%s\n", prog_name, cons);
    fflush(stdout);

    signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    while (!stop) pause();

    bpf_link__destroy(link);
    unsigned long cnt1, ns1;
    prog_stats(bpf_program__fd(prog), &cnt1, &ns1);
    if (have_thread) pthread_join(tid, NULL);

    unsigned long dc = cnt1 - cnt0, dn = ns1 - ns0;
    printf("STATS run_cnt=%lu run_time_ns=%lu avg_bpf_ns=%.2f consumed=%lu\n",
           dc, dn, dc ? (double)dn / dc : 0.0, consumed);
    if (rb) ring_buffer__free(rb);
    bpf_object__close(obj);
    close(stats_fd);
    return 0;
}
