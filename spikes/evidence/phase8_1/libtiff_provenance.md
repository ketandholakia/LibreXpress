# libtiff provenance (Phase 8.1 record; production adoption still requires the signature step below)

| Item | Value |
|---|---|
| Component | libtiff |
| Version | 4.7.2 |
| Official source | `tiff-4.7.2.tar.gz` from download.osgeo.org/libtiff (the official libtiff download site), with its detached `.sig` |
| Local copy (outside the repo) | `D:\ketan\github\pdffix_export_deps\downloads\tiff-4.7.2.tar.gz`, 4,083,368 bytes |
| SHA-256 (recomputed 2026-12-10) | `672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a` (identical to the value recorded in 8.0) |
| Signature file | `tiff-4.7.2.tar.gz.sig`, 310 bytes, made 2026-07-03 with RSA key `B1FA7D81EEB8E66399178B9733EBBFC47B3DD87D` |
| **Signature status** | **NOT VERIFIED.** `gpg --verify` in a throwaway keyring reports `Can't check signature: No public key`. The public key has not been obtained or trusted. |
| Licence | libtiff licence (Sam Leffler / Silicon Graphics): permissive; redistribution requires the copyright and permission notice in all copies and forbids using the authors' names in advertising. `tif_lzw.c` carries an additional Berkeley-derived notice that must also be kept (text in `LICENSE.md` of the tarball). |
| Build used in 8.0 | static, /MD, MSVC 14.44; zlib/LZW/PackBits/CCITT only; JPEG, JBIG, LERC, LZMA, ZSTD, WebP and libdeflate disabled; zlib is MuPDF's bundled 1.3.2 |

## What this does and does not establish

* The checksum is a record of exactly which bytes were tested. It was computed from our own download; **it was not compared with a value published by the project**, so on its own it proves integrity of our copy only.
* A matching checksum is **not** signature verification. Authenticity (that the tarball was published by the libtiff maintainers) is still **pending**.
* No key was fetched from a keyserver and nothing was added to any user keyring during this check.

## To close the item (owner or a later, approved step)

1. Obtain the maintainer's public key for fingerprint `B1FA 7D81 EEB8 E663 9917 8B97 33EB BFC4 7B3D D87D` from a source the owner trusts (for example the libtiff project's own page or the maintainer's published key), and confirm the fingerprint out of band.
2. `gpg --verify tiff-4.7.2.tar.gz.sig tiff-4.7.2.tar.gz` must report `Good signature` for that fingerprint.
3. Record the result here, then pin the checksum in the build script that fetches or builds libtiff.
