// The COM classes Explorer uses: the preview handler (run in prevhost.exe) and
// the thumbnail provider.
#pragma once

#include <windows.h>
#include <shobjidl.h>

#include <cstdint>
#include <vector>

namespace pdffix {

// {7D109BEA-2B41-4F8F-A771-FF045083B822}; also in scripts/LibreXpress.iss.
inline constexpr CLSID kPreviewHandlerClsid = {
    0x7D109BEA, 0x2B41, 0x4F8F, {0xA7, 0x71, 0xFF, 0x04, 0x50, 0x83, 0xB8, 0x22}};

// {C1994656-9FE8-4D40-8B21-E1D9FA6EA488}; also in scripts/LibreXpress.iss.
inline constexpr CLSID kThumbnailClsid = {0xC1994656, 0x9FE8, 0x4D40, {0x8B, 0x21, 0xE1, 0xD9, 0xFA, 0x6E, 0xA4, 0x88}};

// A new object with one reference.
HRESULT createPreviewHandler(REFIID iid, void** object);
HRESULT createThumbnailProvider(REFIID iid, void** object);

// Reads the whole stream, stopping one byte past kPreviewMaxBytes.
HRESULT readPdfStream(IStream* stream, std::vector<std::uint8_t>& bytes);

// Set by DllMain; counts live objects and locks for DllCanUnloadNow.
extern HINSTANCE g_module;
extern LONG g_references;

void unregisterPreviewWindowClass();

}  // namespace pdffix
