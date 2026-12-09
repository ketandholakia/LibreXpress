"""Phase 7.3 performance fixtures (generated, not committed): high-reuse and many-distinct-resources documents.
usage: python -I spikes/phase7_3_perf_fixtures.py <out dir>"""
import sys
import zlib
from pathlib import Path

out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)


def build(path, pages, per_page, distinct):
    objs = [b""]

    def add(b):
        objs.append(b if isinstance(b, bytes) else b.encode("latin-1"))
        return len(objs) - 1

    pages_obj = add(b"")
    root = add(f"<< /Type /Catalog /Pages {pages_obj} 0 R >>")
    imgs = []
    for k in range(distinct):
        data = zlib.compress(bytes((k * 7 + i) & 255 for i in range(4 * 4 * 3)), 6)
        imgs.append(add(b"<< /Type /XObject /Subtype /Image /Width 4 /Height 4 /ColorSpace /DeviceRGB /BitsPerComponent 8 "
                        b"/Filter /FlateDecode /Length %d >>\nstream\n" % len(data) + data + b"\nendstream"))
    kids = []
    for p in range(pages):
        names, ops = [], []
        for j in range(per_page):
            x = imgs[(p * per_page + j) % distinct]
            names.append(f"/I{j} {x} 0 R")
            ops.append(f"q 8 0 0 8 {10 + (j % 20) * 9} {10 + (j // 20) * 9} cm /I{j} Do Q")
        c = "\n".join(ops).encode()
        cid = add(b"<< /Length %d >>\nstream\n" % len(c) + c + b"\nendstream")
        kids.append(add(f"<< /Type /Page /Parent {pages_obj} 0 R /MediaBox [0 0 200 200] /Resources << /XObject << {' '.join(names)} >> >> /Contents {cid} 0 R >>"))
    objs[pages_obj] = f"<< /Type /Pages /Kids [{' '.join(f'{k} 0 R' for k in kids)}] /Count {pages} >>".encode()
    buf = bytearray(b"%PDF-1.7\n")
    offs = [0]
    for i in range(1, len(objs)):
        offs.append(len(buf))
        buf += f"{i} 0 obj\n".encode() + objs[i] + b"\nendobj\n"
    x = len(buf)
    buf += f"xref\n0 {len(objs)}\n0000000000 65535 f \n".encode()
    for i in range(1, len(objs)):
        buf += f"{offs[i]:010d} 00000 n \n".encode()
    buf += f"trailer\n<< /Size {len(objs)} /Root {root} 0 R >>\nstartxref\n{x}\n%%EOF\n".encode()
    path.write_bytes(bytes(buf))


build(out / "phase7_3_high_reuse.pdf", 100, 50, 4)          # 5000 paints, 4 resources
build(out / "phase7_3_many_distinct.pdf", 100, 50, 5000)    # 5000 paints, 5000 resources
build(out / "phase7_3_no_images.pdf", 100, 0, 0)
print("wrote 3 documents to", out)
