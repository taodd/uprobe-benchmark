# BPF ring buffer overhead on a uprobe

Isolated microbenchmark answering one question: how much of a uprobe's cost is
`bpf_ringbuf_reserve()` / `bpf_ringbuf_submit()`, and how much of *that* is the
consumer wakeup?

- `ringbuf_target.c` — hot loop calling `benchmark_target_func` (the attach
  point), optional busy-wait between calls to emulate a realistic event rate.
- `ringbuf_bench.bpf.c` — one uprobe program per strategy: noop, reserve+discard,
  reserve+submit with flags `0` / `BPF_RB_NO_WAKEUP` / `BPF_RB_FORCE_WAKEUP`,
  `bpf_ringbuf_output`; 64-byte and 888-byte (`sizeof(struct op_v)`) records.
- `ringbuf_loader.c` — attaches one program, runs an optional consumer
  (`none`, `poll` = epoll-driven `ring_buffer__poll`, `consume:<ms>` = periodic
  `ring_buffer__consume`), reports in-kernel BPF run time via `BPF_ENABLE_STATS`.
- `run_ringbuf_bench.py` — runs the matrix, writes `results_<kernel>*.json`.

```
make                       # needs libbpf-dev, clang
sudo ./run_ringbuf_bench.py --spin-ns 100000 -n 50000 -r 3 --cpu 4
```

## Cache eviction between hits (`--thrash-mb`, `-t`)

A hot loop keeps the whole uprobe path (kernel text, uprobe/utask/XOL state,
JIT'd program, ring buffer metadata) in L1/L2, which is the best case a real
process never sees.  `--thrash-mb N` writes an N MB buffer between calls with
one ordinary store per cache line (not `memset()`, whose non-temporal stores
bypass L2 and evict nothing), so a buffer larger than L2 evicts L1/L2 and one
larger than L3 evicts L3 as well.  `-t N` runs N producer threads so the
probe's write-shared state migrates between cores.  `ns_per_call` is timed
around the probed call only, so the eviction work does not enter the number.

Uprobe with an empty BPF program, one thread pinned to a Zen 5 core
(L2 1 MB, L3 16 MB), Linux 6.17, median of 3:

| evicted before each hit | uprobe cost / hit | L1->L2 fills | L2->L3 fills | DRAM fills | i-fetch L2 misses |
|---|---:|---:|---:|---:|---:|
| nothing (hot loop) | 424 ns | 2 | 0 | 0 | 0 |
| 1 MB | 578 ns | 48 | 30 | 0 | 23 |
| 4 MB (L1/L2 gone, L3 intact) | 663 ns | 2 | 74 | 0 | 50 |
| 64 MB (L3 gone) | 2,779 ns | 2 | 52 | 25 | 57 |

(fill counts per hit inside `handle_swbp`, AMD `ls_any_fills_from_sys`)

L1/L2 misses alone add ~0.25 us; once the path also misses L3 the hit costs
~2.8 us - about what the same uprobe costs on a busy multi-threaded Ceph OSD,
where cross-core sharing of the uprobe state adds what single-threaded
eviction cannot reproduce.

    sudo ./run_ringbuf_bench.py --thrash-mb 4  -n 3000 -r 3 --cpu 0 --progs rb_noop --consumers none
    sudo ./run_ringbuf_bench.py --thrash-mb 64 -n 300  -r 3 --cpu 0 --progs rb_noop --consumers none
    sudo ./run_ringbuf_bench.py -t 8 --spin-ns 100000 -n 20000 --cpu 0,2,4,6,8,10,12,14 --progs rb_noop,rb_submit_nowakeup_888 --consumers consume:10

## Results — 6.17.0-1032-oem, AMD Ryzen AI 7 PRO 350, ~10k events/s, median of 3

BPF body ns = in-kernel program run time per hit (bpf_stats). Overhead = wall
ns/call minus the no-probe baseline, as seen by the traced thread (noisy to
±150 ns because the baseline includes a 100 µs busy-wait).

| program                    | consumer   | overhead ns | BPF body ns | dropped |
|----------------------------|------------|------------:|------------:|--------:|
| rb_noop                    | none       |         497 |          18 |       - |
| rb_submit_888              | none       |         548 |          25 |       - |
| rb_submit_888              | poll       |        1868 |      **1410** |     0 |
| rb_submit_888              | consume:10 |         619 |          56 |       0 |
| rb_submit_nowakeup_888     | consume:10 |         590 |          45 |       0 |
| rb_submit_forcewakeup_888  | consume:10 |        1332 |         888 |       0 |
| rb_discard_888             | poll       |        1858 |        1459 |       - |
| rb_submit_64               | poll       |        1857 |        1403 |       0 |
| rb_submit_nowakeup_64      | consume:10 |         557 |          45 |       0 |
| rb_output_64               | consume:10 |         652 |          54 |       0 |

Takeaways:

- Reserve + write + commit itself is ~25–45 ns. Record size (64 vs 888 B)
  barely matters.
- The consumer **wakeup** costs ~1.35 µs per event when a `ring_buffer__poll()`
  consumer is sleeping in epoll (irq_work + IPI + waking the task), i.e. 3× the
  int3 trap. It fires even on `bpf_ringbuf_discard`, because commit checks the
  consumer position regardless.
- With default flags and a periodic `consume` loop the wakeup mostly doesn't
  fire (consumer rarely caught up), but that is timing-dependent;
  `BPF_RB_NO_WAKEUP` makes it deterministic.
- `BPF_RB_NO_WAKEUP` + periodic `ring_buffer__consume()` in userspace removes
  the cost entirely: 45 ns body. The consumer must drain faster than the ring
  fills — 256 KiB holds ~290 `op_v` records, so at 10 ms drain that is ~29k
  events/s of headroom for 888-byte records.
- At a 2M events/s producer rate (no `--spin-ns`) the same picture holds
  (466 ns body with poll vs 24 ns NO_WAKEUP) but the ring overflows within a
  drain interval; the `dropped` column shows it.
