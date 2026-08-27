#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>
#include <sys/resource.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>

static volatile int stop = 0;
static void sig_handler(int signo) {
    stop = 1;
}

static void bump_memlock(void) {
    struct rlimit rlim_new = {
        .rlim_cur = RLIM_INFINITY,
        .rlim_max = RLIM_INFINITY,
    };
    setrlimit(RLIMIT_MEMLOCK, &rlim_new);
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "Usage: %s <bpf_obj_path> <binary_path> <func_offset_hex> <mode: uprobe|uretprobe|both> [pid]\n", argv[0]);
        return 1;
    }

    bump_memlock();

    const char *bpf_obj_path = argv[1];
    const char *binary_path = argv[2];
    size_t func_offset = strtoull(argv[3], NULL, 16);
    const char *mode = argv[4];
    int pid = (argc > 5) ? atoi(argv[5]) : -1;

    signal(SIGINT, sig_handler);
    signal(SIGTERM, sig_handler);

    struct bpf_object *obj = bpf_object__open_file(bpf_obj_path, NULL);
    if (!obj) {
        fprintf(stderr, "Failed to open BPF object %s\n", bpf_obj_path);
        return 1;
    }

    if (bpf_object__load(obj)) {
        fprintf(stderr, "Failed to load BPF object %s\n", bpf_obj_path);
        bpf_object__close(obj);
        return 1;
    }

    struct bpf_link *link_entry = NULL;
    struct bpf_link *link_exit = NULL;

    if (strcmp(mode, "uprobe") == 0 || strcmp(mode, "both") == 0) {
        struct bpf_program *prog_entry = bpf_object__find_program_by_name(obj, "bench_uprobe_entry");
        if (!prog_entry) {
            fprintf(stderr, "Failed to find bench_uprobe_entry program\n");
            return 1;
        }
        link_entry = bpf_program__attach_uprobe(prog_entry, false, pid, binary_path, func_offset);
        if (!link_entry) {
            fprintf(stderr, "Failed to attach uprobe to %s:0x%lx\n", binary_path, func_offset);
            return 1;
        }
        printf("[LOADER] Attached uprobe to %s:0x%lx (pid: %d)\n", binary_path, func_offset, pid);
    }

    if (strcmp(mode, "uretprobe") == 0 || strcmp(mode, "both") == 0) {
        struct bpf_program *prog_exit = bpf_object__find_program_by_name(obj, "bench_uretprobe_exit");
        if (!prog_exit) {
            fprintf(stderr, "Failed to find bench_uretprobe_exit program\n");
            return 1;
        }
        link_exit = bpf_program__attach_uprobe(prog_exit, true, pid, binary_path, func_offset);
        if (!link_exit) {
            fprintf(stderr, "Failed to attach uretprobe to %s:0x%lx\n", binary_path, func_offset);
            return 1;
        }
        printf("[LOADER] Attached uretprobe to %s:0x%lx (pid: %d)\n", binary_path, func_offset, pid);
    }

    printf("[LOADER] Probes attached successfully. Ready.\n");
    fflush(stdout);

    while (!stop) {
        sleep(1);
    }

    printf("[LOADER] Detaching and exiting...\n");
    if (link_entry) bpf_link__destroy(link_entry);
    if (link_exit) bpf_link__destroy(link_exit);
    bpf_object__close(obj);
    return 0;
}
