"""Independent deterministic source truth for M1B, never overwrites fixtures."""
import hashlib
import json
from pathlib import Path
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "object_editing"))
from generate_fixtures import pdf, stream, fixture  # noqa: E402


def multi(parts, compress=False):
    count = len(parts)
    refs = b" ".join(f"{4+i} 0 R".encode() for i in range(count))
    objs = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 240 240] /Resources << >> /Contents [" + refs + b"] >>",
    ]
    for data in parts:
        objs.append(stream(zlib.compress(data), b"/Filter /FlateDecode ") if compress else stream(data))
    return pdf(objs)


CASES = {
    "single_fill": ([b"0 0 0 1 k 20 20 40 40 re f"], ["f"]),
    "single_stroke": ([b"0 0 0 1 K 20 20 40 40 re S"], ["S"]),
    "combined": ([b"0 0 0 1 k 0 0 0 1 K 20 20 40 40 re B"], ["B"]),
    "identical": ([b"0 0 0 1 k 20 20 40 40 re f 20 20 40 40 re f"], ["f", "f"]),
    "nested_state": ([b"q q 0 0 0 1 k 20 20 40 40 re f Q Q"], ["f"]),
    "colour_change": ([b"0 0 0 1 k 20 20 40 40 re f 1 0 0 0 k 80 20 40 40 re f"], ["f", "f"]),
    "comments": ([b"% f S B inline-image\n0\t0 0 1 k % comment B\n20 20 40 40 re\n f"], ["f"]),
    "multi": ([b"0 0 0 1 k 20 20 40 40 re f\n",
               b"0 0 0 1 K 80 20 40 40 re S\n"], ["f", "S"]),
    "compressed": ([b"0 0 0 1 k 20 20 40 40 re f"], ["f"]),
    "clip": ([b"0 0 0 1 k 10 10 100 100 re W n 20 20 40 40 re f"], []),
    "inline_image": ([b"0 0 0 1 k BI /W 1 /H 1 /BPC 8 /CS /DeviceGray ID f S B EI 20 20 40 40 re f"], []),
    "escaped_name": ([b"/f#20B 0 0 0 1 k 20 20 40 40 re f"], []),
    "string_tokens": ([b"(f S B) 0 0 0 1 k 20 20 40 40 re f"], []),
    "unclosed_save": ([b"q 0 0 0 1 k 20 20 40 40 re f"], []),
    "extra_restore": ([b"Q 0 0 0 1 k 20 20 40 40 re f"], []),
    "truncated": ([b"0 0 0 1 k 20 20 40 40 re f 30 30"], []),
    "malformed": ([b"0 0 0 1 k 20 20 xx 40 re f"], []),
    "cross_stream_state": ([b"0 0 0 1 k q ", b"20 20 40 40 re f Q"], []),
}


def main():
    root = Path(sys.argv[1])
    if root.exists() and any(root.iterdir()):
        raise SystemExit(f"Refusing overwrite: {root}")
    root.mkdir(parents=True, exist_ok=True)
    manifest = {}
    for name, (parts, expected) in sorted(CASES.items()):
        data = multi(parts, name == "compressed") if len(parts) > 1 or name == "compressed" else fixture(parts[0])
        (root / (name + ".pdf")).write_bytes(data)
        # Independently authored expected tokens, then locate each literal
        # standalone paint token in each decoded fixture stream.
        locations = []
        for member, part in enumerate(parts):
            for token in ("f", "S", "B"):
                for i in range(len(part)):
                    if part[i:i+len(token)] == token.encode() and (
                        i == 0 or part[i-1:i] in (b" ", b"\t", b"\n")) and (
                        i+len(token) == len(part) or part[i+len(token):i+len(token)+1] in (b" ", b"\t", b"\n")):
                        if token in expected and name not in ("comments",):
                            locations.append([member, i, i+len(token), token])
        if name == "comments":
            locations = [[0, parts[0].rfind(b"f"), len(parts[0]), "f"]]
        manifest[name + ".pdf"] = {
            "sha256": hashlib.sha256(data).hexdigest(),
            "decoded_sha256": [hashlib.sha256(p).hexdigest() for p in parts],
            "expected_tokens": sorted(locations),
            "expect_reject": not bool(expected),
        }
    (root / "truth.json").write_text(json.dumps(manifest, sort_keys=True, indent=2) + "\n")


if __name__ == "__main__":
    main()
