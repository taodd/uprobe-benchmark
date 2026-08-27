#!/usr/bin/env python3
import os
import yaml

BATCH_DIR = os.path.dirname(os.path.abspath(__file__))
PAYLOAD_FILE = os.path.join(BATCH_DIR, "uprobe_bench_payload.sh")

with open(PAYLOAD_FILE) as f:
    payload_content = f.read()

jobs = [
    {
        "filename": "job_zen4_5.15.yaml",
        "queue": "lenovo-thinkpad-p16s-gen-4-amd-c36887",
        "distro": "jammy",
        "kernel_cmd": "echo 'Testing on base 5.15 kernel'"
    },
    {
        "filename": "job_zen4_6.8.yaml",
        "queue": "lenovo-thinkpad-p16s-gen-4-amd-c36888",
        "distro": "jammy",
        "kernel_cmd": "echo 'Testing on 6.8 HWE kernel' && sudo apt-get update && sudo apt-get install -y linux-generic-hwe-22.04"
    },
    {
        "filename": "job_zen4_6.17.yaml",
        "queue": "lenovo-thinkpad-t16-gen-5-amd-c38695",
        "distro": "jammy",
        "kernel_cmd": "echo 'Testing on 6.8 OEM kernel' && sudo apt-get update && sudo apt-get install -y linux-image-oem-22.04d linux-headers-oem-22.04d"
    }
]

for j in jobs:
    test_cmds = f"""set -x
{j['kernel_cmd']}
uname -a

# Run benchmark payload
{payload_content}
"""
    doc = {
        "job_queue": j["queue"],
        "provision_data": {
            "distro": j["distro"]
        },
        "test_data": {
            "test_cmds": test_cmds
        }
    }
    out_path = os.path.join(BATCH_DIR, j["filename"])
    with open(out_path, "w") as f:
        yaml.dump(doc, f, sort_keys=False)
    print(f"Generated {out_path}")

