#!/usr/bin/env python3
import subprocess
import time
import os
import sys
import json
import re
import signal

BENCH_DIR = os.path.dirname(os.path.abspath(__file__))
TARGET_BIN = os.path.join(BENCH_DIR, "uprobe_target")
LOADER_BIN = os.path.join(BENCH_DIR, "uprobe_loader")
BPF_OBJ = os.path.join(BENCH_DIR, "uprobe_bpf.bpf.o")

def cleanup_probes():
    subprocess.run("killall -9 uprobe_loader 2>/dev/null || true", shell=True)
    subprocess.run("killall -9 bpftrace 2>/dev/null || true", shell=True)
    time.sleep(0.5)

def get_symbol_offset(bin_path, symbol_name):
    out = subprocess.check_output(f"nm {bin_path} | grep ' {symbol_name}'", shell=True).decode()
    offset_hex = out.split()[0]
    return offset_hex

def run_target(threads, iters):
    cmd = [TARGET_BIN, "-t", str(threads), "-n", str(iters)]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    res = {}
    for line in p.stdout.splitlines():
        if "Throughput:" in line:
            m = re.search(r"Throughput:\s+([\d\.]+)\s+ops/sec\s+\(([\d\.]+)\s+Mops/s\)", line)
            if m:
                res["throughput_ops"] = float(m.group(1))
                res["throughput_mops"] = float(m.group(2))
        elif "Avg Latency:" in line:
            m = re.search(r"Avg Latency:\s+([\d\.]+)\s+ns/call", line)
            if m:
                res["latency_ns"] = float(m.group(1))
        elif "Elapsed:" in line:
            m = re.search(r"Elapsed:\s+([\d\.]+)\s+s", line)
            if m:
                res["elapsed_sec"] = float(m.group(1))
    return res

def run_with_libbpf(mode, threads, iters):
    cleanup_probes()
    offset = get_symbol_offset(TARGET_BIN, "benchmark_target_func")
    loader_cmd = [LOADER_BIN, BPF_OBJ, TARGET_BIN, offset, mode]
    loader_p = subprocess.Popen(loader_cmd, cwd=BENCH_DIR, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    
    ready = False
    while True:
        line = loader_p.stdout.readline()
        if not line:
            break
        if "Ready." in line:
            ready = True
            break
    
    if not ready:
        err = loader_p.stderr.read()
        raise RuntimeError(f"Loader failed to start: {err}")
    
    res = run_target(threads, iters)
    
    loader_p.send_signal(signal.SIGINT)
    try:
        loader_p.wait(timeout=2)
    except Exception:
        loader_p.kill()
    cleanup_probes()
    return res

def run_with_bpftrace(probe_type, threads, iters):
    cleanup_probes()
    if probe_type == "uprobe":
        bt_expr = f"uprobe:{TARGET_BIN}:benchmark_target_func {{ @count++; }}"
    elif probe_type == "uretprobe":
        bt_expr = f"uretprobe:{TARGET_BIN}:benchmark_target_func {{ @count++; }}"
    elif probe_type == "both":
        bt_expr = f"uprobe:{TARGET_BIN}:benchmark_target_func {{ @u++; }} uretprobe:{TARGET_BIN}:benchmark_target_func {{ @r++; }}"
    else:
        raise ValueError("Invalid probe type")
    
    cmd = ["bpftrace", "-e", bt_expr, "-c", f"{TARGET_BIN} -t {threads} -n {iters}"]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    res = {}
    for line in p.stdout.splitlines():
        if "Throughput:" in line:
            m = re.search(r"Throughput:\s+([\d\.]+)\s+ops/sec\s+\(([\d\.]+)\s+Mops/s\)", line)
            if m:
                res["throughput_ops"] = float(m.group(1))
                res["throughput_mops"] = float(m.group(2))
        elif "Avg Latency:" in line:
            m = re.search(r"Avg Latency:\s+([\d\.]+)\s+ns/call", line)
            if m:
                res["latency_ns"] = float(m.group(1))
        elif "Elapsed:" in line:
            m = re.search(r"Elapsed:\s+([\d\.]+)\s+s", line)
            if m:
                res["elapsed_sec"] = float(m.group(1))
    cleanup_probes()
    return res

def main():
    uname = subprocess.check_output("uname -r", shell=True).decode().strip()
    cpu_model = subprocess.check_output("lscpu | grep 'Model name:' | head -n1", shell=True).decode().strip()
    num_cpus = subprocess.check_output("nproc", shell=True).decode().strip()

    print(f"==================================================")
    print(f" UPROBE PERFORMANCE BENCHMARK SUITE")
    print(f" Kernel: {uname}")
    print(f" CPU:    {cpu_model} ({num_cpus} CPUs)")
    print(f"==================================================\n")

    cleanup_probes()

    results = {
        "kernel": uname,
        "cpu": cpu_model,
        "nproc": int(num_cpus),
        "single_thread": {},
        "multi_thread_libbpf_uprobe": {},
        "multi_thread_bpftrace_uprobe": {}
    }

    # 1. Single-threaded tests
    print("--- 1. Single-Thread Microbenchmark (1,000,000 iters) ---")
    st_iters = 1000000
    
    base_res = run_target(1, 10000000)
    print(f"  [Baseline]     No Probe:         {base_res.get('latency_ns', 0):8.2f} ns/call  |  {base_res.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["baseline"] = base_res

    libbpf_up = run_with_libbpf("uprobe", 1, st_iters)
    print(f"  [LibBPF]       uprobe:           {libbpf_up.get('latency_ns', 0):8.2f} ns/call  |  {libbpf_up.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["libbpf_uprobe"] = libbpf_up

    libbpf_uret = run_with_libbpf("uretprobe", 1, st_iters)
    print(f"  [LibBPF]       uretprobe:        {libbpf_uret.get('latency_ns', 0):8.2f} ns/call  |  {libbpf_uret.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["libbpf_uretprobe"] = libbpf_uret

    libbpf_both = run_with_libbpf("both", 1, st_iters)
    print(f"  [LibBPF]       uprobe+uretprobe: {libbpf_both.get('latency_ns', 0):8.2f} ns/call  |  {libbpf_both.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["libbpf_both"] = libbpf_both

    bpf_up = run_with_bpftrace("uprobe", 1, st_iters)
    print(f"  [bpftrace]     uprobe:           {bpf_up.get('latency_ns', 0):8.2f} ns/call  |  {bpf_up.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["bpftrace_uprobe"] = bpf_up

    bpf_uret = run_with_bpftrace("uretprobe", 1, st_iters)
    print(f"  [bpftrace]     uretprobe:        {bpf_uret.get('latency_ns', 0):8.2f} ns/call  |  {bpf_uret.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["bpftrace_uretprobe"] = bpf_uret

    bpf_both = run_with_bpftrace("both", 1, st_iters)
    print(f"  [bpftrace]     uprobe+uretprobe: {bpf_both.get('latency_ns', 0):8.2f} ns/call  |  {bpf_both.get('throughput_mops', 0):8.2f} Mops/s")
    results["single_thread"]["bpftrace_both"] = bpf_both

    # 2. Multi-thread scaling tests (1, 2, 4, 8, 16 threads)
    thread_counts = [1, 2, 4, 8, 16]
    mt_iters_per_thread = 500000
    print("\n--- 2. Multi-Thread Scalability (LibBPF uprobe, 500k iters/thread) ---")
    for tc in thread_counts:
        r = run_with_libbpf("uprobe", tc, mt_iters_per_thread)
        print(f"  Threads: {tc:2d}  ->  Latency: {r.get('latency_ns', 0):8.2f} ns/call  |  Throughput: {r.get('throughput_mops', 0):6.2f} Mops/s")
        results["multi_thread_libbpf_uprobe"][str(tc)] = r

    print("\n--- 3. Multi-Thread Scalability (bpftrace uprobe, 500k iters/thread) ---")
    for tc in thread_counts:
        r = run_with_bpftrace("uprobe", tc, mt_iters_per_thread)
        print(f"  Threads: {tc:2d}  ->  Latency: {r.get('latency_ns', 0):8.2f} ns/call  |  Throughput: {r.get('throughput_mops', 0):6.2f} Mops/s")
        results["multi_thread_bpftrace_uprobe"][str(tc)] = r

    outfile = os.path.join(BENCH_DIR, f"results_{uname}.json")
    with open(outfile, "w") as f:
        json.dump(results, f, indent=2)
    print(f"\n[+] Results saved to {outfile}\n")

if __name__ == "__main__":
    main()
