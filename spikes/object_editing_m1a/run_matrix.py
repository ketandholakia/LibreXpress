"""Run the isolated M1A executable twice and retain failures as evidence."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def invoke(executable, fixture, expected, generation=1):
    return subprocess.run(
        [str(executable), str(fixture), expected, str(generation)],
        text=True, capture_output=True, timeout=90, check=False,
    )


def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: run_matrix.py PROBE_EXE FIXTURE_DIR NEW_OUTPUT_JSON")
    exe, fixtures, output = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve()
    if output.exists():
        raise SystemExit(f"Refusing to replace existing evidence: {output}")
    manifest = json.loads((fixtures / "sha256.json").read_text(encoding="utf-8"))
    results = {}
    for name, expected in sorted(manifest.items()):
        path = fixtures / name
        if sha(path) != expected:
            raise SystemExit(f"Input SHA mismatch: {name}")
        first = invoke(exe, path, expected)
        second = invoke(exe, path, expected)
        lines_a = [line for line in first.stdout.splitlines() if "/paintEvent" in line]
        lines_b = [line for line in second.stdout.splitlines() if "/paintEvent" in line]
        stable = lines_a == lines_b
        unchanged = sha(path) == expected
        results[name] = {
            "first_exit": first.returncode,
            "second_exit": second.returncode,
            "locators_stable": stable,
            "input_sha_unchanged": unchanged,
            "first_stdout": first.stdout,
            "first_stderr": first.stderr,
            "second_stdout": second.stdout,
            "second_stderr": second.stderr,
        }
        if not stable or not unchanged:
            raise SystemExit(f"Safety failure: {name} stable={stable} immutable={unchanged}")
        print(f"{name}: exit={first.returncode}/{second.returncode} stable={stable}")
    name, expected = next(iter(sorted(manifest.items())))
    stale = invoke(exe, fixtures / name, "0" * 64)
    results["_stale_sha"] = {"exit": stale.returncode, "stderr": stale.stderr}
    if stale.returncode == 0 or "stale locator" not in stale.stderr:
        raise SystemExit("Stale SHA was not rejected")
    changed_generation = invoke(exe, fixtures / name, expected, generation=2)
    old_locators = [line for line in results[name]["first_stdout"].splitlines()
                    if "/paintEvent" in line]
    new_locators = [line for line in changed_generation.stdout.splitlines()
                    if "/paintEvent" in line]
    results["_changed_generation"] = {
        "exit": changed_generation.returncode, "locator_changes": old_locators != new_locators,
    }
    if old_locators and old_locators == new_locators:
        raise SystemExit("Changed generation reused a stale locator")
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("x", encoding="utf-8") as f:
        json.dump(results, f, indent=2, sort_keys=True)
        f.write("\n")
    print(f"Evidence: {output}")


if __name__ == "__main__":
    main()
