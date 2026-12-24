"""Run isolated lexer twice and compare against independently generated truth."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

ORDINALS = {
    "single_fill.pdf": [3], "single_stroke.pdf": [3],
    "combined.pdf": [4], "identical.pdf": [3, 5],
    "nested_state.pdf": [5], "colour_change.pdf": [3, 6],
    "comments.pdf": [3], "multi.pdf": [3, 3],
    "compressed.pdf": [3],
}

def main():
    lexer, observer, fixtures, output = map(Path, sys.argv[1:5])
    truth = json.loads((fixtures / "truth.json").read_text())
    results = {}
    for filename, expected in sorted(truth.items()):
        path = fixtures / filename
        before = hashlib.sha256(path.read_bytes()).hexdigest()
        runs = [subprocess.run([str(lexer), str(path)], capture_output=True, text=True)
                for _ in range(2)]
        observed = subprocess.run([str(observer), str(path)], capture_output=True, text=True)
        lines = [line for line in runs[0].stdout.splitlines() if line.startswith("g1/")]
        found = []
        ordinals = []
        for line in lines:
            segments = line.split("/")
            stream = segments[3].removeprefix("stream")
            member = int(segments[4].removeprefix("member"))
            fingerprint = segments[5].removeprefix("decoded")
            op = segments[6].removeprefix("op")
            ordinal, rest = op.split(":", 1)
            token, address = rest.split("@", 1)
            start, end = map(int, address.split(".."))
            found.append([member, start, end, token])
            ordinals.append(int(ordinal))
            if stream != f"{4+member}:0" or fingerprint != expected["decoded_sha256"][member] or int(ordinal) < 1:
                raise AssertionError((filename, line))
        if expected["expect_reject"]:
            correct = all(run.returncode == 1 and "REJECT" in run.stdout for run in runs)
        else:
            correct = (all(run.returncode == 0 for run in runs) and
                       sorted(found) == expected["expected_tokens"] and
                       ordinals == ORDINALS[filename])
        stable = runs[0].returncode == runs[1].returncode and (
            [s for s in runs[0].stdout.splitlines() if s.startswith("g1/")] ==
            [s for s in runs[1].stdout.splitlines() if s.startswith("g1/")])
        results[filename] = {
            "lexer_exit": runs[0].returncode, "lexer_stdout": runs[0].stdout,
            "lexer_stderr": runs[0].stderr, "observer_exit": observed.returncode,
            "observer_stdout": observed.stdout, "observer_stderr": observed.stderr,
            "truth_match": correct, "stable": stable,
            "unchanged": before == expected["sha256"] == hashlib.sha256(path.read_bytes()).hexdigest(),
            "note": "Observer is independent; count agreement is NOT same-run scanner provenance",
        }
    output.write_text(json.dumps(results, indent=2, sort_keys=True) + "\n")
    print("cases", len(results), "truth_match", sum(v["truth_match"] for v in results.values()),
          "stable", sum(v["stable"] for v in results.values()),
          "unchanged", sum(v["unchanged"] for v in results.values()))
    if not all(v["truth_match"] and v["stable"] and v["unchanged"] for v in results.values()):
        sys.exit(1)


if __name__ == "__main__":
    main()
