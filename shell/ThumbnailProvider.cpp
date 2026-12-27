// Page 1 as the file's picture in Explorer.
#include "PreviewHandler.h"

#include "PreviewRender.h"

#include <thumbcache.h>

#include <algorithm>
#include <cstring>
#include <new>

namespace pdffix {

namespace {

class ThumbnailProvider final : public IThumbnailProvider, public IInitializeWithStream {
public:
    ThumbnailProvider() { InterlockedIncrement(&g_references); }

    IFACEMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        if (iid == IID_IUnknown || iid == IID_IThumbnailProvider)
            *object = static_cast<IThumbnailProvider*>(this);
        else if (iid == IID_IInitializeWithStream)
            *object = static_cast<IInitializeWithStream*>(this);
        else {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&count_); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const ULONG left = InterlockedDecrement(&count_);
        if (left == 0) delete this;
        return left;
    }

    IFACEMETHODIMP Initialize(IStream* stream, DWORD) override {
        if (!stream) return E_INVALIDARG;
        if (initialized_) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        try {
            std::vector<std::uint8_t> bytes;
            const HRESULT hr = readPdfStream(stream, bytes);
            if (FAILED(hr)) return hr;
            status_ = document_.load(std::move(bytes));
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
        initialized_ = true;
        return S_OK;
    }

    // A failure leaves Explorer's ordinary file icon.
    IFACEMETHODIMP GetThumbnail(UINT size, HBITMAP* result, WTS_ALPHATYPE* alpha) override {
        if (!result || !alpha) return E_POINTER;
        *result = nullptr;
        *alpha = WTSAT_UNKNOWN;
        if (!initialized_) return E_UNEXPECTED;
        if (status_ != PreviewStatus::Ok) return E_FAIL;
        const int side = static_cast<int>(std::min<UINT>(size, 4096));
        PreviewBitmap bitmap;
        try {
            if (document_.render(side, side, bitmap) != PreviewStatus::Ok) return E_FAIL;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        }
        if (bitmap.bgra.empty()) return E_FAIL;

        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = bitmap.width;
        info.bmiHeader.biHeight = -bitmap.height;  // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* pixels = nullptr;
        const HBITMAP section =
            CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!section) return E_OUTOFMEMORY;
        std::memcpy(pixels, bitmap.bgra.data(), bitmap.bgra.size());
        *result = section;  // Explorer deletes it
        *alpha = WTSAT_RGB;
        return S_OK;
    }

private:
    ~ThumbnailProvider() { InterlockedDecrement(&g_references); }

    LONG count_ = 1;
    bool initialized_ = false;
    PreviewStatus status_ = PreviewStatus::NotLoaded;
    PreviewDocument document_;
};

}  // namespace

HRESULT createThumbnailProvider(REFIID iid, void** object) {
    auto* provider = new (std::nothrow) ThumbnailProvider();
    if (!provider) return E_OUTOFMEMORY;
    const HRESULT hr = provider->QueryInterface(iid, object);
    provider->Release();
    return hr;
}

}  // namespace pdffix
