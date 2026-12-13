"""Compare accepted/current scanner-equivalence executables, serially.
Measures whole regression-program wall time and OS process peak working set,
not isolated scanner CPU, heap allocation peaks or a large-production-PDF SLA.
Does not write either source tree or alter any scanner/golden baseline.
"""
import ctypes
import json
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time


def peak_working_set(process):
    if os.name != "nt":
        return None

    class Counters(ctypes.Structure):
        _fields_ = [("cb", ctypes.c_ulong), ("faults", ctypes.c_ulong)] + [
            (name, ctypes.c_size_t) for name in
            ("peak", "working", "peak_paged", "paged", "peak_nonpaged", "nonpaged", "pagefile", "peak_pagefile")]

    counters = Counters()
    counters.cb = ctypes.sizeof(counters)
    query = ctypes.WinDLL("psapi").GetProcessMemoryInfo
    query.argtypes = [ctypes.c_void_p, ctypes.POINTER(Counters), ctypes.c_ulong]
    query.restype = ctypes.c_int
    if query(int(process._handle), ctypes.byref(counters), counters.cb):
        return counters.peak
    return None


def run(executable):
    start = time.perf_counter()
    p = subprocess.Popen([executable], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                         cwd=str(Path(executable).parent))
    stdout, stderr = p.communicate()
    elapsed = (time.perf_counter() - start) * 1000
    if p.returncode:
        raise RuntimeError(f"{executable}: {p.returncode}\n{stdout.decode(errors='replace')}\n{stderr.decode(errors='replace')}")
    return {"wall_ms": elapsed, "peak_working_set_bytes": peak_working_set(p),
            "output_tail": stdout.decode(errors="replace").splitlines()[-3:]}


def main():
    baseline, current, output = sys.argv[1:]
    result = {"metric": "whole scanner-equivalence regression workload, not scanner-only CPU",
              "baseline_executable": baseline, "current_executable": current,
              "baseline": [], "current": []}
    for _ in range(5):
        result["baseline"].append(run(baseline))
        result["current"].append(run(current))
    for kind in ("baseline", "current"):
        result[kind + "_median_wall_ms"] = statistics.median(r["wall_ms"] for r in result[kind])
        peaks = [r["peak_working_set_bytes"] for r in result[kind] if r["peak_working_set_bytes"] is not None]
        result[kind + "_median_peak_working_set_bytes"] = statistics.median(peaks) if peaks else None
    with Path(output).open("x", encoding="utf-8") as f:
        json.dump(result, f, indent=2)
        f.write("\n")
    print(json.dumps({k: v for k, v in result.items() if "median" in k}, indent=2))


if __name__ == "__main__":
    main()
