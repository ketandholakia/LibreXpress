# Explorer preview handler

Status: **stage 1 approved and implemented 2026-12-27.** Automated tests pass. Not yet checked in File
Explorer or on a clean PC (section 8, test 6). Thumbnails, from Stage 2, were approved and added the
same day; the rest of Stage 2 is not approved.

## 1. Purpose

Show the first page of a PDF in the Windows File Explorer preview pane (Alt+P), rendered by the
MuPDF that LibreXpress already ships, without opening the application.

## 2. Sources

Windows preview handler interfaces (`IPreviewHandler`, `IInitializeWithStream`) and MuPDF 1.28.7.
The starting point was a generic sample supplied by the owner; section 5 lists what must change.

## 3. Scope

| Feature | Stage 1 | Stage 2 |
|---|---|---|
| First page, fitted to the pane, redrawn on resize | Yes | Yes |
| Plain message for encrypted, damaged or oversized files | Yes | Yes |
| Other pages (scroll or page buttons) | No | If approved |
| Explorer thumbnails (`IThumbnailProvider`) | No | Implemented 2026-12-27 |
| Overprint and spot colour simulation as in the app | No | To be decided |

Stage 1 shows MuPDF's ordinary screen rendering. It is not a proof, and can differ from the
application's separation view for overprint and spot colours.

## 4. Structure

- New target `librexpress_preview` (MSVC, x64, DLL) in `shell/`, without Qt.
- It links the same static MuPDF libraries and creates its context with
  `pdffix::newMupdfContext`. It does not link the rest of `pdffix_core`.
- Rendering is a plain function (bytes and pane size in, opaque BGRA bitmap out) so it can be
  tested without COM or Explorer.
- COM code: class factory, `DllGetClassObject`, `DllCanUnloadNow`, and one handler class with
  `IPreviewHandler`, `IInitializeWithStream`, `IOleWindow` and `IObjectWithSite`.
- Windows runs it in `prevhost.exe` at low integrity. It reads only the stream it is given and
  writes no files.

## 5. Changes to the sample code

1. **Black pages.** `fz_new_pixmap_from_page(..., alpha=1)` clears to transparent and GDI ignores
   alpha. Fill the bitmap with white before drawing.
2. **Crash risk.** `fz_new_context(nullptr, nullptr, ...)` has no real locks. Use
   `newMupdfContext` (see `core/MupdfContext.h`).
3. **Wrong module handle.** The window class uses `GetModuleHandleW(nullptr)`, which is
   `prevhost.exe`. Use the DLL's own handle and unregister the class on unload.
4. **Short reads.** One `IStream::Read` may return part of the file. Read until the end.
5. **Build error.** Define `NOMINMAX` so `std::min` and `std::max` compile with `windows.h`.
6. **Empty pane.** Encrypted or unreadable files need a message; a page of zero size must not
   divide by zero.
7. **Repeated calls.** A second `Initialize` or `DoPreview` must not leak the first document.

## 6. Installation

- LibreXpress installs per user by default, so register under `HKCU\Software\Classes` and
  `HKCU\Software\Microsoft\Windows\CurrentVersion\PreviewHandlers`, or under `HKLM` for an
  all-users install. Per-user registration must be confirmed on a clean PC.
- An installer task, **unchecked by default**: "Use LibreXpress for the PDF preview pane". It
  replaces whatever previews PDFs now (Acrobat, Edge, PowerToys), so it is never silent.
- Before writing, save the previous value of `.pdf\shellex\{8895b1c6-b41f-4c1c-a562-0d564250836f}`
  and restore it on uninstall, if the value is still ours.
- The handler's `AppID` is `{6d2b5079-2f0b-48dd-ab7f-97cec514d30b}` (64-bit `prevhost.exe`).
- A default PDF application that registers its handler on its own ProgID may still take
  precedence. The installer does not edit other applications' keys.
- The portable ZIP does not register anything.

Thumbnails are a second installer task, unchecked by default, on
`.pdf\shellex\{e357fccd-a995-4576-b01f-234630154e96}`, with the same save and restore. Windows hosts
the provider in its own isolated process. A file that cannot be drawn keeps its ordinary icon.

## 7. Limits

- Files over 100 MB show a message instead of a preview.
- Rendering is on the handler's thread. A very complex page delays the pane; a time limit is
  Stage 2.

## 8. Acceptance tests

1. A white page with black text renders white with black text.
2. CMYK, spot and transparency test files render without error.
3. Encrypted, truncated, empty and zero-size-page files give a message, not a crash.
4. A stream that returns short reads gives the same result as a whole read.
5. Two contexts rendering on two threads do not crash.
6. Manual, on a clean PC: install with the task on, preview from a local folder, OneDrive and an
   Outlook attachment; uninstall and confirm the earlier preview handler is back.

## 9. Decisions for the owner

| # | Question | Proposal |
|---|---|---|
| 1 | Offer the installer task unchecked, or leave the handler unregistered and documented? | Unchecked task |
| 2 | Include thumbnails in Stage 1? | No |
| 3 | Order against other work | Decided: built now |

The owner approved these proposals on 2026-12-27.

## 10. Files to add or change

New: `shell/PreviewRender.{h,cpp}`, `shell/PreviewHandler.{h,cpp}`, `shell/ThumbnailProvider.cpp`, `shell/dllmain.cpp`,
`shell/preview.def`, `core/tests/preview_render_test.cpp`, `core/tests/preview_handler_test.cpp`.

Changed: `CMakeLists.txt`, `scripts/LibreXpress.iss`, `scripts/package_windows.bat`,
`scripts/audit_portable_package.ps1`, `CHANGELOG.md`, `docs/USER_GUIDE.md`, `docs/prepress/ROADMAP.md`.
