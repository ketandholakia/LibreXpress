"""Small deterministic OE-1 scanner fixture; refuses to overwrite existing files."""
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "object_editing"))
from generate_fixtures import pdf, stream

def main():
    dest = Path(sys.argv[1])
    if dest.exists() and any(dest.iterdir()):
        raise SystemExit("Refusing to overwrite fixtures")
    dest.mkdir(parents=True, exist_ok=True)
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [100 200 340 440] "
        b"/CropBox [120 220 320 420] /Rotate 90 /UserUnit 2 "
        b"/Resources << /ExtGState << /Split 5 0 R >> >> /Contents 4 0 R >>",
        stream(b"q /Split gs 0 0 0 1 k 0 0 0 1 K "
               b"140 240 30 30 re f 200 240 30 30 re S "
               b"140 300 30 30 re B Q"),
        b"<< /Type /ExtGState /OP true /op false /OPM 1 >>",
    ]
    (dest / "oe1_op_rotated.pdf").write_bytes(pdf(objects))

if __name__ == "__main__":
    main()
