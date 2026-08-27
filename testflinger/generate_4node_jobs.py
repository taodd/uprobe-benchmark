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
        "queue": "hp-elitebook-665-16-inch-g11-notebook-pc-c34122",
        "distro": "jammy",
        "name": "Zen4_Kernel_5.15",
        "kernel_setup": "# Base 5.15 kernel on Jammy\nuname -a\n"
    },
    {
        "filename": "job_zen4_6.17.yaml",
        "queue": "advanced-amd-custom-build-for-bullwinkle-c38596",
        "distro": "noble",
        "name": "Zen4_Kernel_6.17",
        "kernel_setup": "# Noble kernel\nuname -a\n"
    },
    {
        "filename": "job_zen3_5.15.yaml",
        "queue": "hp-probook-445-g9-notebook-pc-c29667",
        "distro": "jammy",
        "name": "Zen3_Kernel_5.15",
        "kernel_setup": "# Base 5.15 kernel on Jammy\nuname -a\n"
    },
    {
        "filename": "job_zen3_6.17.yaml",
        "queue": "hp-probook-445-g9-c29680",
        "distro": "noble",
        "name": "Zen3_Kernel_6.17",
        "kernel_setup": "# Noble kernel\nuname -a\n"
    }
]

for j in jobs:
    test_cmds = f"""set -x
echo "=== TARGET NODE: {j['name']} ==="
{j['kernel_setup']}

# Execute Benchmark Payload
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

