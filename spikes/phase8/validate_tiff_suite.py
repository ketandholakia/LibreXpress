"""Phase 8.2A independent TIFF validation suite (uses tiff_check.py pure-Python decoder; no libtiff, no Pillow).

Exercises actual production exports from phase8_2_export_probe.exe and verifies:
  - CMYK, RGB, Grayscale samples and channel order
  - Classic TIFF and BigTIFF headers/IFDs
  - Compression + predictor variants (None, LZW, LZW+Predictor, Deflate, Deflate+Predictor, PackBits)
  - Matching decoded sample SHA-256 across lossless compression variants of the same raster
  - Tags: Photometric, Orientation, Resolution, ResolutionUnit, InkSet
  - Multi-page directory ordering with mixed dimensions
  - Corrupted-file rejection
"""
from __future__ import annotations

import hashlib
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))
import tiff_check  # noqa: E402


def run_probe(probe: Path, pdf: Path, out_dir: Path, dpi: int, comp: str, mode: str, cont: str = "auto") -> Path:
    cmd = [str(probe), str(pdf), str(out_dir), str(dpi), comp, mode, cont]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"probe failed ({r.returncode}): {r.stdout}\n{r.stderr}")
    tif = out_dir / "probe.tif"
    if not tif.exists():
        raise FileNotFoundError(f"missing {tif}")
    return tif


def main() -> int:
    probe = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build" / "phase8_2_export_probe.exe"
    if not probe.exists():
        print(f"ERROR: probe not found at {probe}", file=sys.stderr)
        return 2

    passed = 0
    failed = 0

    def check(name: str, cond: bool, detail: str = "") -> None:
        nonlocal passed, failed
        if cond:
            passed += 1
            print(f"PASS {name}" + (f" ({detail})" if detail else ""))
        else:
            failed += 1
            print(f"FAIL {name}" + (f" ({detail})" if detail else ""))

    with tempfile.TemporaryDirectory(prefix="lx82a_tiffval_") as td:
        tmp = Path(td)
        pdf_dir = tmp / "pdfs"
        subprocess.run([sys.executable, str(HERE / "make_phase8_2_perf_pdfs.py"), str(pdf_dir)], check=True)
        perf_a4 = pdf_dir / "perf_a4.pdf"
        perf_mixed = pdf_dir / "perf_mixed.pdf"

        # 1. Empty directory must be rejected by tiff_check.py
        empty_dir = tmp / "empty"
        empty_dir.mkdir()
        r_empty = subprocess.run([sys.executable, str(HERE / "tiff_check.py"), str(empty_dir)], capture_output=True, text=True)
        check("tiff_check_rejects_empty_input", r_empty.returncode != 0, f"exit={r_empty.returncode}")

        # 2. CMYK across all 6 lossless compression variants + Classic vs BigTIFF
        cmyk_hashes: list[tuple[str, str]] = []
        for idx, (comp, cont, exp_comp, exp_pred, exp_big) in enumerate([
            ("none", "classic", 1, 1, False),
            ("lzw", "classic", 5, 1, False),
            ("lzwp", "classic", 5, 2, False),
            ("deflate", "classic", 8, 1, False),
            ("deflatep", "classic", 8, 2, False),
            ("packbits", "classic", 32773, 1, False),
            ("lzw", "bigtiff", 5, 1, True),
        ]):
            tif = run_probe(probe, perf_a4, tmp / f"cmyk_{idx}_{comp}_{cont}", 150, comp, "cmyk", cont)
            big, info, pages = tiff_check.decode(str(tif))
            i0 = info[0]
            px = pages[0]
            sha = hashlib.sha256(px).hexdigest()
            cmyk_hashes.append((f"{comp}/{cont}", sha))
            tag_ok = (
                big == exp_big
                and len(pages) == 1
                and i0["bps"] == 8
                and i0["spp"] == 4
                and i0["comp"] == exp_comp
                and i0["pred"] == exp_pred
                and i0["photo"] == 5
                and i0["orient"] == 1
                and i0["inkset"] == 1
                and i0["resunit"] == 2
                and abs(i0["xres"] - 150.0) < 0.01
                and abs(i0["yres"] - 150.0) < 0.01
                and len(px) == i0["w"] * i0["h"] * 4
            )
            check(f"cmyk_{comp}_{cont}_tags_and_strips", tag_ok, f"{i0['w']}x{i0['h']} strips={i0['strips']} sha={sha[:12]}")
            if idx == 0:
                s = 150.0 / 72.0
                def at(xpt: float, ypt: float) -> tuple[int, ...]:
                    x = int(xpt * s)
                    y = int(i0["h"] - ypt * s)
                    o = (y * i0["w"] + x) * 4
                    return tuple(px[o:o + 4])
                check("cmyk_channel_order_cyan", at(30, 30) == (255, 0, 0, 0), f"got={at(30, 30)}")
                check("cmyk_channel_order_magenta", at(595.276 / 3 + 10, 30) == (0, 255, 0, 0), f"got={at(595.276 / 3 + 10, 30)}")
                check("cmyk_channel_order_paper", at(580, 830) == (0, 0, 0, 0), f"got={at(580, 830)}")

        base_cmyk_sha = cmyk_hashes[0][1]
        check("cmyk_lossless_hashes_match", all(h == base_cmyk_sha for _, h in cmyk_hashes), f"count={len(cmyk_hashes)}")

        # 3. RGB across compression variants
        rgb_hashes: list[str] = []
        for comp, exp_comp, exp_pred in [("lzw", 5, 1), ("deflatep", 8, 2)]:
            tif = run_probe(probe, perf_a4, tmp / f"rgb_{comp}", 150, comp, "rgb", "classic")
            big, info, pages = tiff_check.decode(str(tif))
            i0 = info[0]
            px = pages[0]
            rgb_hashes.append(hashlib.sha256(px).hexdigest())
            ok = (
                not big and len(pages) == 1 and i0["bps"] == 8 and i0["spp"] == 3
                and i0["comp"] == exp_comp and i0["pred"] == exp_pred and i0["photo"] == 2
                and i0["orient"] == 1 and i0["resunit"] == 2 and abs(i0["xres"] - 150.0) < 0.01
                and len(px) == i0["w"] * i0["h"] * 3
            )
            check(f"rgb_{comp}_tags_and_strips", ok, f"{i0['w']}x{i0['h']} strips={i0['strips']}")
        check("rgb_lossless_hashes_match", len(set(rgb_hashes)) == 1, f"sha={rgb_hashes[0][:12]}")

        # 4. Grayscale across compression variants
        gray_hashes: list[str] = []
        for comp, exp_comp in [("none", 1), ("lzw", 5)]:
            tif = run_probe(probe, perf_a4, tmp / f"gray_{comp}", 150, comp, "gray", "classic")
            big, info, pages = tiff_check.decode(str(tif))
            i0 = info[0]
            px = pages[0]
            gray_hashes.append(hashlib.sha256(px).hexdigest())
            ok = (
                not big and len(pages) == 1 and i0["bps"] == 8 and i0["spp"] == 1
                and i0["comp"] == exp_comp and i0["photo"] == 1
                and i0["orient"] == 1 and i0["resunit"] == 2 and abs(i0["xres"] - 150.0) < 0.01
                and len(px) == i0["w"] * i0["h"]
            )
            check(f"gray_{comp}_tags_and_strips", ok, f"{i0['w']}x{i0['h']} strips={i0['strips']}")
        check("gray_lossless_hashes_match", len(set(gray_hashes)) == 1, f"sha={gray_hashes[0][:12]}")

        # 5. Multi-page directory ordering (mixed sizes: A4 portrait, A3 landscape, A0)
        mp_tif = run_probe(probe, perf_mixed, tmp / "mixed_mp", 100, "lzw", "cmyk", "classic")
        big, info, pages = tiff_check.decode(str(mp_tif))
        mp_ok = (
            not big
            and len(pages) == 3
            and info[0]["w"] < info[0]["h"]  # A4 portrait
            and info[1]["w"] > info[1]["h"]  # A3 landscape
            and info[2]["w"] > info[1]["w"]  # A0 wider than A3
            and all(len(pages[i]) == info[i]["w"] * info[i]["h"] * 4 for i in range(3))
        )
        check("multipage_directory_ordering", mp_ok, ", ".join(f"{i['w']}x{i['h']}" for i in info))

        # 6. Corrupted-file rejection (truncated file & corrupted strip data)
        src_bytes = bytearray((tmp / "cmyk_1_lzw_classic" / "probe.tif").read_bytes())
        trunc_path = tmp / "corrupt_trunc.tif"
        trunc_path.write_bytes(src_bytes[:len(src_bytes) // 2])
        trunc_rejected = False
        try:
            tiff_check.decode(str(trunc_path))
        except Exception:
            trunc_rejected = True
        check("corrupt_truncated_file_rejected", trunc_rejected)

        bad_strip = bytearray(src_bytes)
        bad_strip[128:256] = b"\xff" * 128
        bad_path = tmp / "corrupt_strip.tif"
        bad_path.write_bytes(bad_strip)
        strip_rejected = False
        try:
            _, _, bad_pages = tiff_check.decode(str(bad_path))
            strip_rejected = hashlib.sha256(bad_pages[0]).hexdigest() != base_cmyk_sha
        except Exception:
            strip_rejected = True
        check("corrupt_strip_data_rejected_or_detected", strip_rejected)

    print(f"SUMMARY executed={passed + failed} pass={passed} fail={failed}")
    return 1 if (passed + failed == 0 or failed > 0) else 0


if __name__ == "__main__":
    raise SystemExit(main())
