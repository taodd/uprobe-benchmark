// One uprobe program per ring-buffer strategy.  Every program does the same
// amount of non-ringbuf work (none) so the delta between them is purely the
// ringbuf reserve/submit path.  REC_SMALL mirrors a lean single-mode record;
// REC_LARGE is sizeof(struct op_v) in osdtrace (888 bytes).
#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

char LICENSE[] SEC("license") = "Dual BSD/GPL";

#define REC_SMALL 64
#define REC_LARGE 888

struct {
    __uint(type, BPF_MAP_TYPE_RINGBUF);
    __uint(max_entries, 256 * 1024);   /* same as osdtrace */
} rb SEC(".maps");

struct rec_small { __u64 ts; __u8 pad[REC_SMALL - 8]; };
struct rec_large { __u64 ts; __u8 pad[REC_LARGE - 8]; };

SEC("uprobe") int rb_noop(struct pt_regs *ctx) { return 0; }

#define DEFINE_RESERVE_DISCARD(name, type)                                   \
SEC("uprobe") int name(struct pt_regs *ctx) {                                \
    struct type *r = bpf_ringbuf_reserve(&rb, sizeof(*r), 0);                \
    if (!r) return 0;                                                        \
    bpf_ringbuf_discard(r, 0);                                               \
    return 0;                                                                \
}

#define DEFINE_RESERVE_SUBMIT(name, type, flags)                             \
SEC("uprobe") int name(struct pt_regs *ctx) {                                \
    struct type *r = bpf_ringbuf_reserve(&rb, sizeof(*r), 0);                \
    if (!r) return 0;                                                        \
    r->ts = bpf_ktime_get_boot_ns();                                         \
    bpf_ringbuf_submit(r, flags);                                            \
    return 0;                                                                \
}

// bpf_ringbuf_output needs the record on the BPF stack (512 B), so it is only
// defined for the small record -- the same reason osdtrace uses reserve/submit.
#define DEFINE_OUTPUT(name, type, flags)                                     \
SEC("uprobe") int name(struct pt_regs *ctx) {                                \
    struct type r = {};                                                      \
    r.ts = bpf_ktime_get_boot_ns();                                          \
    bpf_ringbuf_output(&rb, &r, sizeof(r), flags);                           \
    return 0;                                                                \
}

DEFINE_RESERVE_DISCARD(rb_discard_64,            rec_small)
DEFINE_RESERVE_SUBMIT (rb_submit_64,             rec_small, 0)
DEFINE_RESERVE_SUBMIT (rb_submit_nowakeup_64,    rec_small, BPF_RB_NO_WAKEUP)
DEFINE_RESERVE_SUBMIT (rb_submit_forcewakeup_64, rec_small, BPF_RB_FORCE_WAKEUP)
DEFINE_OUTPUT         (rb_output_64,             rec_small, 0)
DEFINE_OUTPUT         (rb_output_nowakeup_64,    rec_small, BPF_RB_NO_WAKEUP)

DEFINE_RESERVE_DISCARD(rb_discard_888,           rec_large)
DEFINE_RESERVE_SUBMIT (rb_submit_888,            rec_large, 0)
DEFINE_RESERVE_SUBMIT (rb_submit_nowakeup_888,   rec_large, BPF_RB_NO_WAKEUP)
DEFINE_RESERVE_SUBMIT (rb_submit_forcewakeup_888,rec_large, BPF_RB_FORCE_WAKEUP)
