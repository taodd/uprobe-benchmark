#!/usr/bin/env python3
"""Isolated BPF ring-buffer overhead benchmark on a uprobe.

For each (BPF program, consumer strategy) cell:
  1. start ringbuf_target in wait mode
  2. start ringbuf_loader (attaches uprobe to the target pid, starts consumer)
  3. release the target, let it run N iterations
  4. stop the loader, collect in-kernel BPF ns/run (bpf_stats) and consumed count

Reports per-call overhead over the no-probe baseline as seen by the target
(trap + BPF + wakeup side effects), the in-kernel BPF body time, and how many
records reached userspace vs. were dropped (reserve failed: ring full).

Use --spin-ns 100000 for an OSD-like ~10k events/s; without it the target
emits millions of events/s and the 256 KiB ring overflows unless the consumer
keeps up.  Run as root.
"""
import argparse, json, os, platform, re, signal, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
TARGET = os.path.join(HERE, "ringbuf_target")
LOADER = os.path.join(HERE, "ringbuf_loader")
BPFOBJ = os.path.join(HERE, "ringbuf_bench.bpf.o")

PROGS = [
    "rb_noop",
    "rb_discard_64", "rb_submit_64", "rb_submit_nowakeup_64", "rb_submit_forcewakeup_64",
    "rb_output_64", "rb_output_nowakeup_64",
    "rb_discard_888", "rb_submit_888", "rb_submit_nowakeup_888", "rb_submit_forcewakeup_888",
]
CONSUMERS = ["none", "poll", "consume:10"]


def run_cell(prog, consumer, iters, cpu, spin, threads=1, thrash=0):
    pin = ["taskset", "-c", str(cpu)] if cpu is not None else []
    tgt = subprocess.Popen(pin + [TARGET, str(iters), "w", str(spin), str(threads), str(thrash)], stdin=subprocess.PIPE,
                           stdout=subprocess.PIPE, text=True)
    line = tgt.stdout.readline()
    pid = int(re.search(r"pid=(\d+)", line).group(1))

    ldr = subprocess.Popen([LOADER, BPFOBJ, TARGET, prog, consumer, str(pid)],
                           stdout=subprocess.PIPE, text=True)
    line = ldr.stdout.readline()
    if not line.startswith("ATTACHED"):
        tgt.kill(); ldr.kill()
        raise RuntimeError(f"loader failed: {line.strip()} {ldr.stdout.read()}")
    time.sleep(0.3)

    tgt.stdin.write("\n"); tgt.stdin.flush()
    out = tgt.stdout.read(); tgt.wait()
    m = re.search(r"ns_per_call=([\d.]+)", out)
    wall_ns = float(m.group(1))

    ldr.send_signal(signal.SIGINT)
    stats = ldr.stdout.read(); ldr.wait()
    s = dict(re.findall(r"(\w+)=([\d.]+)", stats))
    return {
        "prog": prog, "consumer": consumer, "iters": iters,
        "wall_ns_per_call": wall_ns,
        "bpf_run_cnt": int(s["run_cnt"]),
        "bpf_avg_ns": float(s["avg_bpf_ns"]),
        "consumed": int(s["consumed"]),
    }


def baseline(iters, cpu, spin, threads=1, thrash=0):
    pin = ["taskset", "-c", str(cpu)] if cpu is not None else []
    out = subprocess.check_output(pin + [TARGET, str(iters), "n", str(spin), str(threads), str(thrash)], text=True)
    return float(re.search(r"ns_per_call=([\d.]+)", out).group(1))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-n", "--iters", type=int, default=1_000_000)
    ap.add_argument("-r", "--runs", type=int, default=3, help="repeat each cell, report median")
    ap.add_argument("--cpu", type=str, default=None, help="pin target to this CPU list (taskset syntax)")
    ap.add_argument("-t", "--threads", type=int, default=1,
                    help="producer threads hitting the probe concurrently (OSD shard threads)")
    ap.add_argument("--thrash-mb", type=int, default=0,
                    help="write this many MB (one ordinary store per cache line) between calls: evicts the probe path from L1/L2 (>L2 size) or L3 (>L3 size)")
    ap.add_argument("--spin-ns", type=int, default=0,
                    help="busy-wait between calls; 100000 ~= 10k events/s like a busy OSD")
    ap.add_argument("--progs", default=",".join(PROGS))
    ap.add_argument("--consumers", default=",".join(CONSUMERS))
    ap.add_argument("-o", "--out", default=None)
    args = ap.parse_args()
    if os.geteuid() != 0:
        sys.exit("run as root")

    progs = args.progs.split(","); consumers = args.consumers.split(",")
    base = sorted(baseline(args.iters, args.cpu, args.spin_ns, args.threads, args.thrash_mb) for _ in range(args.runs))[args.runs // 2]
    print(f"baseline (no probe): {base:.2f} ns/call\n")

    results = []
    hdr = f"{'program':28s} {'consumer':11s} {'overhead ns':>12s} {'bpf body ns':>12s} {'consumed':>9s} {'dropped':>8s}"
    print(hdr); print("-" * len(hdr))
    for prog in progs:
        for cons in consumers:
            cells = [run_cell(prog, cons, args.iters, args.cpu, args.spin_ns, args.threads, args.thrash_mb) for _ in range(args.runs)]
            cells.sort(key=lambda c: c["wall_ns_per_call"])
            c = dict(cells[args.runs // 2])
            c["runs"] = cells
            results.append(c)
            c["overhead_ns"] = c["wall_ns_per_call"] - base
            emits = ("submit" in prog or "output" in prog) and cons != "none"
            c["dropped"] = (c["bpf_run_cnt"] - c["consumed"]) if emits else None
            dropped = str(c["dropped"]) if emits else "-"
            print(f"{prog:28s} {cons:11s} {c['overhead_ns']:12.1f} {c['bpf_avg_ns']:12.1f} {c['consumed']:9d} {dropped:>8s}")
            sys.stdout.flush()

    report = {
        "kernel": platform.release(),
        "cpu": next((l.split(":", 1)[1].strip() for l in open("/proc/cpuinfo") if l.startswith("model name")), "?"),
        "iters": args.iters, "runs": args.runs, "pin_cpu": args.cpu, "spin_ns": args.spin_ns, "threads": args.threads, "thrash_mb": args.thrash_mb,
        "baseline_ns": base, "results": results,
    }
    out = args.out or os.path.join(HERE, f"results_{platform.release()}.json")
    with open(out, "w") as f:
        json.dump(report, f, indent=2)
    print(f"\nwrote {out}")


if __name__ == "__main__":
    main()
