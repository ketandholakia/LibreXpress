"""Phase 7.4 JPX concurrency crash: isolated-process scenario driver.

Runs build/phase7_4_jpx_repro.exe one scenario per child process with a timeout, records the raw
exit code of every run (0 = finished; anything else, including negative codes on Windows for
0xC0000005-class terminations, is evidence), and repeats each scenario to estimate reproduction
frequency. Never runs the scenarios in-process.

usage: python -I spikes/phase7_4_jpx_repro.py <exe> <testdataDir> <reps-per-scenario> [scenario ...]
"""

import subprocess
import sys
import tempfile
import os

TIMEOUT_S = 60


def run_one(exe, scenario, threads, reps, testdata, tempdir):
    cmd = [exe, scenario, str(threads), str(reps), testdata, tempdir]
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=TIMEOUT_S)
        return p.returncode, p.stdout.strip(), p.stderr.strip()
    except subprocess.TimeoutExpired:
        return None, "", "TIMEOUT"


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    exe, testdata, rounds = sys.argv[1], sys.argv[2], int(sys.argv[3])
    scenarios = sys.argv[4:]
    if not scenarios:
        scenarios = ["single", "shared-engine", "cloned-raw", "same-engines", "wide-engines",
                     "diff-engines", "render-vs-scan", "valid-vs-broken", "preflight-vs-scan",
                     "text-engines"]

    tempdir = tempfile.mkdtemp(prefix="phase7_4_jpx_")
    crashes = 0
    total = 0
    for scenario in scenarios:
        # Concurrent candidate scenarios: 8 threads, many short runs. Controls: fewer, longer runs.
        candidates = {"same-engines", "wide-engines", "diff-engines", "render-vs-scan",
                      "valid-vs-broken", "preflight-vs-scan", "text-engines"}
        threads, reps, rounds_for = (8, 25, rounds) if scenario in candidates else (4, 40, max(1, rounds // 2))
        results = []
        for _ in range(rounds_for):
            rc, out, err = run_one(exe, scenario, threads, reps, testdata, tempdir)
            total += 1
            crashed = rc is None or (rc not in (0, 1, 2, 3))
            crashed = crashed and rc != 3  # 3 = clean setup failure, report separately
            if rc == 3:
                results.append("setup-fail")
            elif crashed:
                crashes += 1
                results.append(f"CRASH(rc={rc})")
            else:
                results.append(f"ok(rc={rc})")
            tail = (out or err or "").strip().splitlines()
            if tail:
                print(f"  [{scenario}] {tail[-1]}")
        print(f"scenario {scenario}: {results}")

    print(f"summary: {total} child runs, {crashes} crashed/abnormal terminations")
    return 0


if __name__ == "__main__":
    os.environ.setdefault("TEMP", os.path.expanduser("~/AppData/Local/Temp"))
    os.environ.setdefault("TMP", os.environ["TEMP"])
    sys.exit(main())
