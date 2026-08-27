#!/usr/bin/env python3
import subprocess
import os
import sys
import time
import json
import re

BATCH_DIR = os.path.dirname(os.path.abspath(__file__))

JOBS = [
    {"name": "Zen4_Kernel_5.15", "file": os.path.join(BATCH_DIR, "job_zen4_5.15.yaml"), "kernel": "5.15"},
    {"name": "Zen4_Kernel_6.8",  "file": os.path.join(BATCH_DIR, "job_zen4_6.8.yaml"),  "kernel": "6.8"},
    {"name": "Zen4_Kernel_6.17", "file": os.path.join(BATCH_DIR, "job_zen4_6.17.yaml"), "kernel": "6.17"},
]

def submit_job(yaml_path):
    cmd = ["testflinger-cli", "submit", "--wait-for-available-agents", yaml_path]
    print(f"[*] Submitting {os.path.basename(yaml_path)}...")
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if p.returncode != 0:
        print(f"[-] Submission failed: {p.stderr}")
        return None
    # Parse job ID
    # output typically: <job_id>
    out = p.stdout.strip()
    match = re.search(r"([a-f0-9\-]{36})", out)
    if match:
        job_id = match.group(1)
        print(f"[+] Job submitted successfully! ID: {job_id}")
        return job_id
    else:
        print(f"[?] Raw output: {out}")
        return out

def get_job_status(job_id):
    cmd = ["testflinger-cli", "status", job_id]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if p.returncode == 0:
        return p.stdout.strip()
    return "unknown"

def get_job_results(job_id):
    cmd = ["testflinger-cli", "results", job_id]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if p.returncode == 0:
        return p.stdout
    return ""

def main():
    print("==========================================================")
    print(" Testflinger Batch Runner: Uprobe Validation across Zen 4")
    print(" Kernels: 5.15 | 6.8 | 6.17")
    print("==========================================================\n")

    active_jobs = {}
    for job in JOBS:
        jid = submit_job(job["file"])
        if jid:
            active_jobs[jid] = job
            active_jobs[jid]["status"] = "submitted"
            active_jobs[jid]["id"] = jid

    if not active_jobs:
        print("[-] No jobs were submitted.")
        return

    print(f"\n[+] Tracking {len(active_jobs)} active Testflinger jobs...")
    completed = set()

    while len(completed) < len(active_jobs):
        print(f"\n--- Status Update ({time.strftime('%H:%M:%S')}) ---")
        for jid, info in active_jobs.items():
            if jid in completed:
                print(f"  [{info['name']}] ID: {jid} -> COMPLETE")
                continue
            st = get_job_status(jid)
            info["status"] = st
            print(f"  [{info['name']}] ID: {jid} -> {st}")
            if st.lower() in ["complete", "failed", "cancelled"]:
                completed.add(jid)
        if len(completed) < len(active_jobs):
            time.sleep(30)

    print("\n==========================================================")
    print(" All Batch Jobs Completed! Fetching Results...")
    print("==========================================================\n")

    for jid, info in active_jobs.items():
        res = get_job_results(jid)
        log_path = os.path.join(BATCH_DIR, f"result_{info['name']}_{jid}.log")
        with open(log_path, "w") as f:
            f.write(res)
        print(f"[+] Saved {info['name']} output to {log_path}")

if __name__ == "__main__":
    main()
