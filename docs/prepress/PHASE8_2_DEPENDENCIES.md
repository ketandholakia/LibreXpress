# Phase 8.2 dependencies: libtiff (production)

Status 2026-12-10. This is the only new production dependency of Phase 8.2.

## 1. What is adopted

| item | value |
|---|---|
| library | libtiff **4.7.2** (static, `tiff.lib`) |
| archive | `tiff-4.7.2.tar.gz` from `download.osgeo.org/libtiff/` |
| archive SHA-256 | `672bd7d10aee4606171afb864f3570b83340f6a33e2c186dc0512f7145ffdf6a` (pinned in `scripts/provision_libtiff.bat` and `CMakeLists.txt`) |
| detached signature | `tiff-4.7.2.tar.gz.sig`, **verified** (see section 2) |
| signer fingerprint (pinned) | `B1FA7D81EEB8E66399178B9733EBBFC47B3DD87D` |
| codecs compiled in | LZW, PackBits, Deflate (zlib). Everything else is **off**: JPEG, JBIG, LERC, LZMA, ZSTD, WebP, libdeflate, CCITT, old-JPEG, ThunderScan, NeXT, LogLuv |
| zlib | **MuPDF's bundled zlib** (`libthirdparty.lib`); libtiff defines no zlib symbols itself, so there is no second zlib in the process |
| CRT | `/MD`, the same as the rest of the project (MSVC 14.44) |
| license | libtiff licence (permissive, BSD-style: Sam Leffler / Silicon Graphics, 1988-1997), plus the Berkeley-style notice carried by `tif_lzw.c`. AGPL-compatible. Texts are reproduced in `THIRD_PARTY_NOTICES.md` |

## 2. Provenance and signature status (honest statement)

The provisioning script downloads (only when `/download` is passed), checks the SHA-256 against the pinned value **and** verifies the PGP
detached signature with the MSYS `gpg` that ships with Git for Windows, in a throw-away `GNUPGHOME` that is deleted afterwards (the user's own
keyring is never touched). The signature must be a `VALIDSIG` whose primary-key fingerprint equals the pinned fingerprint, otherwise the
script exits 4 and builds nothing. A checksum mismatch exits 3.

Result of the real run (log: `spikes/evidence/phase8_2/libtiff_provision_run.log`):

* checksum matches the pinned value;
* signature: `VALIDSIG` for `B1FA7D81EEB8E66399178B9733EBBFC47B3DD87D` (a 2015 RSA-2048 key belonging to Even Rouault, a libtiff maintainer).

How the *identity of that key* was established, and what this does **not** prove:

* the public key was fetched from `keys.openpgp.org` and cross-checked against the maintainer's own GitHub key list
  (`github.com/rouault.gpg`) and against the author of the `v4.7.2` tag in the project's GitLab repository; all three agree on the fingerprint;
* there is **no web-of-trust path** to this key and **no out-of-band confirmation from the libtiff project's own website** (the project
  publishes no fingerprint page that we could find); therefore the signature establishes "this archive was signed by the holder of this key, and
  that key is consistently attributed to a libtiff maintainer by three independent public services". It does **not** establish the holder's
  identity beyond those public attributions;
* a matching checksum is recorded as integrity evidence only; it is never treated as publisher authentication.

Negative tests of the script (both recorded in the run log): a corrupted archive exits 3, a corrupted signature exits 4.

## 3. Fresh-checkout behaviour

* `build.bat` / CMake **never download anything**. `PDFFIX_LIBTIFF_ROOT` is accepted only if `<root>\PROVENANCE.txt` exists and its version and
  archive SHA-256 match the pins in `CMakeLists.txt`; a wrong stamp is a `FATAL_ERROR`.
* Without a provisioned libtiff the build still succeeds: the core compiles `TiffWriter`/`TiffExportBackend` as stubs, the backend reports
  `unsupported.no_libtiff`, and `tiff_composite_export_test` is not registered (CMake says so; it is not silently "passed").
* To provision: `scripts\provision_libtiff.bat <dir-with-archive> /download /signature` (or place the archive and `.sig` there yourself), then
  run `build.bat`; it picks up `%PDFFIX_DEPS%\libtiff_prod\install` automatically.

## 4. Link and symbol evidence

* `spikes/evidence/phase8_2/libtiff_symbol_audit.txt`: `tiff.lib` defines 0 zlib symbols; its only unresolved zlib references are
  `deflate*`/`inflate*`, satisfied by MuPDF's zlib. Default libraries are `MSVCRT`, `OLDNAMES`, `uuid.lib` (consistent with `/MD`).
* `spikes/evidence/phase8_2/link_check.txt`: no `LNK4006`/`LNK2005`/`LNK4098` in the link of `pdffix_core` consumers.

## 5. What is still pending

* Owner decision on whether to require the out-of-band key confirmation (for example by the owner contacting the libtiff maintainers) before a
  public release. Until then every release note must carry the statement in section 2.
* Redistribution of **any ICC profile** (including MuPDF/Artifex built-in profiles) is still unresolved and nothing is bundled: Phase 8.2 only
  embeds a profile that the *document itself* carries (its OutputIntent) or that the user supplies.
* Interoperability with third-party RIPs and prepress tools (Acrobat, Photoshop, Preps, Harlequin/Esko) has not been tested: see
  `PHASE8_2_NOTES.md` section "Interoperability".
