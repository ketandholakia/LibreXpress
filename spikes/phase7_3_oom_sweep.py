"""Sweep a failing allocation through a page render in an isolated child process (one process per index, with a
timeout). Reports how many indexes finished, failed cleanly (rc=1) or HUNG. Usage:
  python -I spikes/phase7_3_oom_sweep.py <probe.exe> <pdf> <page> [timeout_seconds]"""
import subprocess
import sys

exe, pdf, page = sys.argv[1], sys.argv[2], sys.argv[3]
timeout = float(sys.argv[4]) if len(sys.argv) > 4 else 20.0
total = int(subprocess.run([exe, pdf, page, "count"], capture_output=True, text=True, timeout=timeout).stdout.split()[0])
res = {"ok": 0, "caught": 0, "crash": 0, "hang": []}
for n in range(1, total + 1):
    try:
        r = subprocess.run([exe, pdf, page, str(n)], capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        res["hang"].append(n)
        continue
    if r.returncode == 0:
        res["ok"] += 1
    elif r.returncode == 1:
        res["caught"] += 1
    else:
        res["crash"] += 1
print(f"{pdf} page {page}: {total} allocations; finished {res['ok']}, error caught {res['caught']}, "
      f"crash/abort {res['crash']}, HANG {len(res['hang'])} {res['hang'][:10]}")
