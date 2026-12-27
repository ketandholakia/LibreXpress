// Drives the built DLL through COM as Explorer does, without registering it.
#include <initguid.h>

#include "PreviewHandler.h"

#include <thumbcache.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

static int failures = 0;
#define CHECK(condition)                                                   \
    do {                                                                   \
        if (!(condition)) {                                                \
            std::printf("FAIL line %d: %s\n", __LINE__, #condition);       \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

// Hands out a few bytes per Read, as a slow source may.
class TrickleStream final : public IStream {
public:
    explicit TrickleStream(std::string data) : data_(std::move(data)) {}

    IFACEMETHODIMP QueryInterface(REFIID, void** object) override {
        *object = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }  // lives on the stack
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }
    IFACEMETHODIMP Read(void* buffer, ULONG wanted, ULONG* got) override {
        const ULONG n = static_cast<ULONG>(
            std::min<std::size_t>({wanted, 7u, data_.size() - at_}));
        std::memcpy(buffer, data_.data() + at_, n);
        at_ += n;
        if (got) *got = n;
        return S_OK;
    }
    IFACEMETHODIMP Write(const void*, ULONG, ULONG*) override { return E_NOTIMPL; }
    IFACEMETHODIMP Seek(LARGE_INTEGER, DWORD, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    IFACEMETHODIMP SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    IFACEMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP Commit(DWORD) override { return E_NOTIMPL; }
    IFACEMETHODIMP Revert() override { return E_NOTIMPL; }
    IFACEMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    IFACEMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP Stat(STATSTG*, DWORD) override { return E_NOTIMPL; }
    IFACEMETHODIMP Clone(IStream**) override { return E_NOTIMPL; }

private:
    std::string data_;
    std::size_t at_ = 0;
};

// A black square in the middle of a white page. No xref: MuPDF rebuilds it.
static const char* kPdf =
    "%PDF-1.7\n"
    "1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n"
    "2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n"
    "3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 100 100]/Contents 4 0 R>>endobj\n"
    "4 0 obj<</Length 21>>stream\n0 g 25 25 50 50 re f\nendstream endobj\n"
    "trailer<</Root 1 0 R>>\n%%EOF\n";

// Paints the handler's window into memory and returns one pixel.
static COLORREF painted(HWND window, int width, int height, int x, int y) {
    const HDC screen = GetDC(nullptr);
    const HDC dc = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    const HGDIOBJ old = SelectObject(dc, bitmap);
    SendMessageW(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    const COLORREF color = GetPixel(dc, x, y);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return color;
}

int main() {
    const HMODULE module = LoadLibraryW(PDFFIX_PREVIEW_DLL);
    CHECK(module != nullptr);
    if (!module) return 1;
    const auto getClassObject = reinterpret_cast<HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**)>(
        GetProcAddress(module, "DllGetClassObject"));
    const auto canUnload = reinterpret_cast<HRESULT(STDAPICALLTYPE*)()>(
        GetProcAddress(module, "DllCanUnloadNow"));
    CHECK(getClassObject && canUnload);
    if (!getClassObject || !canUnload) return 1;

    IClassFactory* factory = nullptr;
    CHECK(SUCCEEDED(getClassObject(pdffix::kPreviewHandlerClsid, IID_PPV_ARGS(&factory))));
    IPreviewHandler* handler = nullptr;
    CHECK(factory && SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&handler))));
    if (!handler) return 1;
    IInitializeWithStream* initialize = nullptr;
    CHECK(SUCCEEDED(handler->QueryInterface(IID_PPV_ARGS(&initialize))));
    IOleWindow* oleWindow = nullptr;
    CHECK(SUCCEEDED(handler->QueryInterface(IID_PPV_ARGS(&oleWindow))));
    if (!initialize || !oleWindow) return 1;

    const HWND parent = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 400, 400,
                                        nullptr, nullptr, nullptr, nullptr);
    CHECK(parent != nullptr);

    // Twice through, as when Explorer reuses a handler.
    for (int pass = 0; pass < 2; ++pass) {
        TrickleStream stream(kPdf);
        CHECK(SUCCEEDED(initialize->Initialize(&stream, STGM_READ)));
        CHECK(FAILED(initialize->Initialize(&stream, STGM_READ)));
        RECT area = {0, 0, 200, 200};
        CHECK(SUCCEEDED(handler->SetWindow(parent, &area)));
        CHECK(SUCCEEDED(handler->DoPreview()));
        CHECK(SUCCEEDED(handler->DoPreview()));
        const HWND child = GetWindow(parent, GW_CHILD);
        CHECK(child != nullptr);
        CHECK(painted(child, 200, 200, 100, 100) == RGB(0, 0, 0));
        CHECK(painted(child, 200, 200, 20, 20) == RGB(255, 255, 255));

        area = {0, 0, 300, 150};
        CHECK(SUCCEEDED(handler->SetRect(&area)));
        RECT client = {};
        GetClientRect(child, &client);
        CHECK(client.right == 300 && client.bottom == 150);
        CHECK(painted(child, 300, 150, 150, 75) == RGB(0, 0, 0));

        CHECK(SUCCEEDED(handler->Unload()));
        CHECK(GetWindow(parent, GW_CHILD) == nullptr);
    }

    {  // A damaged file still gets a window, with a message.
        TrickleStream stream("not a PDF");
        CHECK(SUCCEEDED(initialize->Initialize(&stream, STGM_READ)));
        RECT area = {0, 0, 200, 200};
        CHECK(SUCCEEDED(handler->SetWindow(parent, &area)));
        CHECK(SUCCEEDED(handler->DoPreview()));
        const HWND child = GetWindow(parent, GW_CHILD);
        CHECK(child != nullptr);
        painted(child, 200, 200, 0, 0);
        // Explorer may destroy its window before it unloads the handler.
        DestroyWindow(parent);
        CHECK(SUCCEEDED(handler->Unload()));
    }

    {  // Thumbnails: page 1 at the size asked for; none for a damaged file.
        IClassFactory* thumbnails = nullptr;
        CHECK(SUCCEEDED(getClassObject(pdffix::kThumbnailClsid, IID_PPV_ARGS(&thumbnails))));
        for (const char* data : {kPdf, "not a PDF"}) {
            IThumbnailProvider* provider = nullptr;
            IInitializeWithStream* input = nullptr;
            CHECK(thumbnails &&
                  SUCCEEDED(thumbnails->CreateInstance(nullptr, IID_PPV_ARGS(&provider))));
            if (!provider) break;
            CHECK(SUCCEEDED(provider->QueryInterface(IID_PPV_ARGS(&input))));
            TrickleStream stream(data);
            CHECK(input && SUCCEEDED(input->Initialize(&stream, STGM_READ)));
            HBITMAP picture = nullptr;
            WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
            const HRESULT hr = provider->GetThumbnail(96, &picture, &alpha);
            if (data == kPdf) {
                CHECK(SUCCEEDED(hr) && picture && alpha == WTSAT_RGB);
                DIBSECTION section = {};
                if (picture && GetObjectW(picture, sizeof(section), &section)) {
                    CHECK(section.dsBm.bmWidth == 96 && section.dsBm.bmHeight == 96);
                    const HDC dc = CreateCompatibleDC(nullptr);
                    const HGDIOBJ old = SelectObject(dc, picture);
                    CHECK(GetPixel(dc, 48, 48) == RGB(0, 0, 0));
                    CHECK(GetPixel(dc, 4, 4) == RGB(255, 255, 255));
                    SelectObject(dc, old);
                    DeleteDC(dc);
                } else {
                    CHECK(!"no bitmap");
                }
            } else {
                CHECK(FAILED(hr) && !picture);
            }
            if (picture) DeleteObject(picture);
            if (input) input->Release();
            provider->Release();
        }
        if (thumbnails) thumbnails->Release();
    }

    oleWindow->Release();
    initialize->Release();
    handler->Release();
    factory->Release();
    CHECK(canUnload() == S_OK);
    CHECK(FreeLibrary(module));

    std::printf(failures ? "%d check(s) failed\n" : "preview_handler_test passed\n", failures);
    return failures ? 1 : 0;
}
