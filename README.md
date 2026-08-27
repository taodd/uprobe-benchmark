# eBPF Uprobe & Uretprobe Performance Benchmark Suite

A lightweight, automated microbenchmark suite to quantify the overhead of **Linux eBPF `uprobe` and `uretprobe` traps** across different CPU microarchitectures (AMD Zen 1–5, Intel) and Linux kernel versions (5.15 LTS $\to$ 6.8 HWE $\to$ 6.17+).

---

## Key Features

- **High-Resolution Microbenchmark Target**: Pure user-space function call with register-only ABI arguments and barrier synchronization.
- **Multi-Probing Engines**:
  - **Native LibBPF Loader**: Attaches `uprobe`, `uretprobe`, and dual entry/exit probes directly via `bpf_program__attach_uprobe`.
  - **bpftrace Engine**: Evaluates high-level bpftrace dynamic probe execution latency.
- **Kernel Trap Latency Breakdown**: bpftrace script measuring individual kernel stages (`uprobe_notify_resume`, `arch_uprobe_pre_xol`, `arch_uprobe_post_xol`).
- **Multi-Core Concurrency Scalability**: Measures contention scaling across 1, 2, 4, 8, and 16 worker threads (evaluating lockless RCU/SRCU uprobe improvements in modern kernels).
- **Structured JSON & ASCII Reports**: Exports complete datasets to `results_<kernel>.json`.
- **Testflinger Automation**: Ready-to-use batch job templates for automated provisioning and testing across remote lab fleets.

---

## Quickstart (Single-Command Run)

### 1. Install Dependencies
```bash
# Ubuntu / Debian
sudo apt-get update
sudo apt-get install -y gcc clang make libbpf-dev bpftrace
```

### 2. Clone and Run
```bash
git clone https://github.com/taodd/uprobe-benchmark.git
cd uprobe-benchmark
sudo ./run.sh
```

---

## Benchmark Metrics Output

When executed, the suite outputs a detailed breakdown:

```text
==================================================
 UPROBE PERFORMANCE BENCHMARK SUITE
 Kernel: 6.17.0-1032-oem
 CPU:    AMD Ryzen / EPYC (64 CPUs)
==================================================

--- 1. Single-Thread Microbenchmark (1,000,000 iters) ---
  [Baseline]     No Probe:             1.55 ns/call  |    646.08 Mops/s
  [LibBPF]       uprobe:             452.12 ns/call  |      2.21 Mops/s
  [LibBPF]       uretprobe:          578.43 ns/call  |      1.73 Mops/s
  [LibBPF]       uprobe+uretprobe:   884.21 ns/call  |      1.13 Mops/s
  [bpftrace]     uprobe:             745.89 ns/call  |      1.34 Mops/s
  [bpftrace]     uretprobe:          982.11 ns/call  |      1.02 Mops/s

--- 2. Multi-Thread Scalability (LibBPF uprobe, 500k iters/thread) ---
  Threads:  1  ->  Latency:   452.80 ns/call  |  Throughput:   2.21 Mops/s
  Threads:  2  ->  Latency:   481.10 ns/call  |  Throughput:   4.16 Mops/s
  Threads:  4  ->  Latency:   512.40 ns/call  |  Throughput:   7.81 Mops/s
  Threads:  8  ->  Latency:   590.20 ns/call  |  Throughput:  13.55 Mops/s
  Threads: 16  ->  Latency:   780.60 ns/call  |  Throughput:  20.49 Mops/s
```

---

## Empirical Comparison Across Architectures & Kernels

| Architecture & Platform | Kernel Version | Baseline Latency | LibBPF Uprobe | LibBPF Uretprobe | Contention at 4 Threads |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **AMD EPYC 7281 (Zen 1)** | Linux 5.15 | 1.86 ns | 1,975 ns | 3,248 ns | 4,060 ns (0.99 Mops/s) |
| **AMD EPYC 7281 (Zen 1)** | Linux 6.8 | 2.94 ns | 2,011 ns | 3,120 ns | 4,704 ns (0.85 Mops/s) |
| **AMD EPYC 7281 (Zen 1)** | Linux 6.17 | 2.81 ns | 1,798 ns | 2,673 ns | 2,302 ns (1.74 Mops/s) |
| **Modern Zen 5 / Zen 4** | Linux 6.17 | 1.55 ns | **452 ns** | **578 ns** | **512 ns (7.81 Mops/s)** |
| **Intel Core Ultra 7 (Arrow Lake)**| Linux 6.8 | **0.66 ns** | — | — | — |

---

## Testflinger Batch Execution

To execute this suite in batch mode across remote Canonical Testflinger machines:

```bash
cd testflinger
python3 batch_run_testflinger.py
```

---

## License
Dual BSD/GPL licensed.

---

## Ring Buffer Overhead Benchmark (`ringbuf/`)

A companion microbenchmark isolating the cost of `bpf_ringbuf_reserve()` /
`bpf_ringbuf_submit()` inside a uprobe, and in particular the **consumer
wakeup** (`irq_work` + IPI) that the default adaptive notification triggers
whenever a `ring_buffer__poll()` consumer is caught up. On 6.17 / Ryzen the
ring buffer itself costs ~25–45 ns per event but the wakeup costs ~1.4 µs —
about 3× the int3 trap. `BPF_RB_NO_WAKEUP` plus a periodic
`ring_buffer__consume()` in userspace removes it. See `ringbuf/README.md`.

```bash
cd ringbuf && make && sudo ./run_ringbuf_bench.py --spin-ns 100000 -n 50000 -r 3
```
