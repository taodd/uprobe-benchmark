#include <linux/bpf.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>

char LICENSE[] SEC("license") = "Dual BSD/GPL";

SEC("uprobe/bench_uprobe_entry")
int bench_uprobe_entry(struct pt_regs *ctx)
{
    return 0;
}

SEC("uretprobe/bench_uretprobe_exit")
int bench_uretprobe_exit(struct pt_regs *ctx)
{
    return 0;
}
