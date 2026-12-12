"""Additional deterministic M1A fixtures, no external dependencies or overwrites."""
import hashlib
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "object_editing"))
from generate_fixtures import pdf, stream, fixture  # noqa: E402


def custom(contents, forms=(), pages=1):
    # 1 catalog, 2 Pages, 3.. page dictionaries, then content streams, then Forms.
    content_start = 3 + pages
    form_start = content_start + len(contents)
    form_names = b" ".join(f"/F{i} {form_start+i} 0 R".encode() for i in range(len(forms)))
    resources = b"<< /XObject << " + form_names + b" >> >>"
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [" +
        b" ".join(f"{3+i} 0 R".encode() for i in range(pages)) +
        b"] /Count " + str(pages).encode() + b" >>",
    ]
    for i in range(pages):
        object_id = content_start + i
        # First page with multiple streams: last stream in list is shared by page 2.
        content_ref = (
            b"[" + b" ".join(f"{content_start+j} 0 R".encode() for j in range(len(contents))) + b"]"
            if pages == 1 and len(contents) > 1 else f"{object_id} 0 R".encode()
        )
        objects.append(
            b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 240 240] "
            b"/Resources " + resources + b" /Contents " + content_ref + b" >>"
        )
    objects += [stream(data) for data in contents]
    objects += [
        stream(data, b"/Type /XObject /Subtype /Form /BBox [0 0 100 100] /Resources " + resources + b" ")
        for data in forms
    ]
    return pdf(objects)


CASES = {
    "arbitrary_path": fixture(b"q 0 0 0 1 k 20 20 m 70 20 l 60 65 l h f Q"),
    "nested_state": fixture(b"q 1 0 0 1 40 0 cm q 0 0 0 1 k 10 10 30 30 re f Q Q"),
    "clip_excludes": fixture(b"q 10 10 10 10 re W n 80 80 20 20 re f Q"),
    "identical_geometry": fixture(b"0 0 0 1 k 20 20 40 40 re f 20 20 40 40 re f"),
    "multiple_streams": custom([
        b"0 0 0 1 k 10 10 30 30 re f\n",
        b"0 0 0 1 K 70 70 30 30 re S\n",
    ]),
    "nested_form": custom(
        [b"q 1 0 0 1 10 10 cm /F0 Do Q q 1 0 0 1 120 10 cm /F0 Do Q"],
        [b"/F1 Do", b"0 0 0 1 k 5 5 25 25 re f"],
    ),
    "shared_form_pages": custom(
        [b"/F0 Do\n", b"/F0 Do\n"],
        [b"0 0 0 1 k 10 10 30 30 re f"],
        pages=2,
    ),
    "text_fill_stroke": fixture(
        b"BT /F1 18 Tf 2 Tr 20 160 Td (Both) Tj ET"
    ),
    "text_clip": fixture(
        b"BT /F1 30 Tf 7 Tr 20 80 Td (Clip) Tj ET "
        b"0 0 0 1 k 0 0 200 200 re f"
    ),
    "truncated_stream": custom([b"0 0 0 1 k 10 10 30 30 re f q 20 20 30 30 re f /F0"]),
}


def main():
    dest = Path(sys.argv[1]).resolve()
    if dest.exists() and any(dest.iterdir()):
        raise SystemExit(f"Refusing overwrite: {dest}")
    dest.mkdir(parents=True, exist_ok=True)
    manifest = {}
    for name, data in sorted(CASES.items()):
        target = dest / (name + ".pdf")
        with target.open("xb") as output:
            output.write(data)
        manifest[target.name] = hashlib.sha256(data).hexdigest()
    with (dest / "sha256.json").open("x", encoding="utf-8") as output:
        json.dump(manifest, output, sort_keys=True, indent=2)
        output.write("\n")
    print(json.dumps(manifest, sort_keys=True, indent=2))


if __name__ == "__main__":
    main()
