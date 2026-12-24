"""Apply the Phase 8.2 pixel-fidelity gate to the measured band comparison.

The CTest exercises the export implementation and records the comparison, but
currently permits a known image mismatch. This separate gate reports the
acceptance result without changing expected pixels or weakening a fixture.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path


LINE = re.compile(
    r"^(?P<kind>[a-z_]+)\s+band=(?P<band>\d+)\s+overlap=(?P<overlap>\d+)"
    r"\s+changedPx=(?P<changed>\d+)\s+of\s+(?P<total>\d+)"
    r"\s+maxDiff=(?P<maxdiff>\d+)"
)
EXACT = {"flat", "spot", "overprint"}
CONTINUOUS = {"gradient", "transparency", "softmask_group", "images", "image_axis_interp", "image_rotated", "pattern"}
EXPECTED = EXACT | CONTINUOUS
EDGE_CLASSES = {"hairline", "text"}


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_composite_band_fidelity.py band_tolerance_measurements.txt", file=sys.stderr)
        return 2
    path = Path(sys.argv[1])
    seen: set[str] = set()
    failures: list[str] = []
    checked = 0
    edge_max: dict[str, int] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        m = LINE.match(line)
        if not m or int(m["overlap"]) != 16:
            continue
        if m["kind"] in EDGE_CLASSES:
            edge_max[m["kind"]] = max(edge_max.get(m["kind"], 0), int(m["maxdiff"]))
            continue
        if m["kind"] not in EXPECTED:
            continue
        seen.add(m["kind"])
        checked += 1
        changed = int(m["changed"])
        diff = int(m["maxdiff"])
        if m["kind"] in EXACT and (changed != 0 or diff != 0):
            failures.append(line)
        elif m["kind"] in CONTINUOUS and diff > 2:
            failures.append(line)
    if seen != EXPECTED:
        print("Missing classes: " + ", ".join(sorted(EXPECTED - seen)), file=sys.stderr)
        return 2
    print(f"Phase 8.2 band fidelity: {checked} comparisons, {len(failures)} violations")
    print("Edge classes (reported separately): " + ", ".join(f"{k} maxDiff={v}" for k, v in sorted(edge_max.items())))
    for line in failures:
        print("FAIL " + line)
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
