"""Development-only negative identity gate against pinned MuPDF source.

This is NOT a full M1 proof: it demonstrates that the existing Phase 7
form-xref-only identity aliases two independent source paint invocations
and that a combined path paint needs channel-aware correlation.
"""
import hashlib
import json
from pathlib import Path
import sys


def main():
    root = Path(__file__).resolve().parents[2]
    fixtures = Path(sys.argv[1]).resolve()
    manifest = json.loads((fixtures / "sha256.json").read_text(encoding="utf-8"))
    for name, expected in manifest.items():
        assert hashlib.sha256((fixtures / name).read_bytes()).hexdigest() == expected

    form = (fixtures / "same_form_twice.pdf").read_bytes()
    # A known fixture deliberately contains two `/Fm Do` instances and one
    # indirect Form resource. Existing formPath records only form xrefs.
    assert form.count(b"/Fm Do") == 2
    assert form.count(b"/Fm 5 0 R") == 1
    # Two distinct invocation locators (ordinal 1/2), same old xref path.
    identities = [(0, 5, ordinal) for ordinal in (1, 2)]
    old_paths = [(page, xref) for page, xref, _ in identities]
    assert len(set(old_paths)) == 1 and len(set(identities)) == 2

    combined = (fixtures / "path_fill_stroke.pdf").read_bytes()
    assert b" re B\n" in combined
    adapter = (root / "core/ImageIdentityAdapter.cpp").read_text(encoding="utf-8")
    scanner = (root / "core/ObjectScanner.cpp").read_text(encoding="utf-8")
    mupdf = Path(r"C:\src\mupdf\source\pdf\pdf-op-run.c").read_text(encoding="utf-8")
    assert "p.formPath.push_back(f.xref)" in adapter
    assert "o.kind = ObjKind::Path;" in scanner
    assert "pdf_show_path(ctx, pr, 0, 1, 1, 0)" in mupdf
    assert "fz_fill_path(ctx, pr->dev, path" in mupdf
    assert "fz_stroke_path(ctx, pr->dev, path" in mupdf
    print("M1 negative gate PASS: repeated Form xref paths alias; "
          "combined B paint invokes fill+stroke. Unique mapping NOT proven.")


if __name__ == "__main__":
    main()
