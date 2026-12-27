#include "PreviewHandler.h"

#include "PreviewRender.h"

#include <algorithm>
#include <cstdint>
#include <new>
#include <vector>

namespace pdffix {

HINSTANCE g_module = nullptr;
LONG g_references = 0;

// Reads the whole stream; one Read may return only part of it. Stops one byte
// past the limit, which is enough to know the file is too large.
HRESULT readPdfStream(IStream* stream, std::vector<std::uint8_t>& bytes) {
    constexpr ULONG kChunk = 1u << 20;
    bytes.clear();
    for (;;) {
        const std::size_t used = bytes.size();
        if (used > kPreviewMaxBytes) return S_OK;
        const ULONG wanted = static_cast<ULONG>(
            std::min<std::size_t>(kChunk, kPreviewMaxBytes + 1 - used));
        bytes.resize(used + wanted);
        ULONG got = 0;
        const HRESULT hr = stream->Read(bytes.data() + used, wanted, &got);
        bytes.resize(used + std::min(got, wanted));
        if (FAILED(hr)) return hr;
        if (got == 0) return S_OK;
    }
}

namespace {

constexpr wchar_t kWindowClass[] = L"LibreXpressPdfPreview";

const wchar_t* messageFor(PreviewStatus status) {
    switch (status) {
    case PreviewStatus::TooLarge:
        return L"This PDF is larger than 100 MB and is not previewed.";
    case PreviewStatus::Encrypted:
        return L"This PDF needs a password and cannot be previewed.";
    default:
        return L"This PDF cannot be previewed.";
    }
}

class PreviewHandler final : public IPreviewHandler,
                             public IInitializeWithStream,
                             public IOleWindow,
                             public IObjectWithSite {
public:
    PreviewHandler() { InterlockedIncrement(&g_references); }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        if (iid == IID_IUnknown || iid == IID_IPreviewHandler)
            *object = static_cast<IPreviewHandler*>(this);
        else if (iid == IID_IInitializeWithStream)
            *object = static_cast<IInitializeWithStream*>(this);
        else if (iid == IID_IOleWindow)
            *object = static_cast<IOleWindow*>(this);
        else if (iid == IID_IObjectWithSite)
            *object = static_cast<IObjectWithSite*>(this);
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

    // IInitializeWithStream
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

    // IPreviewHandler
    IFACEMETHODIMP SetWindow(HWND parent, const RECT* area) override {
        if (!parent || !area) return E_INVALIDARG;
        parent_ = parent;
        area_ = *area;
        if (window_) SetParent(window_, parent_);
        place();
        return S_OK;
    }
    IFACEMETHODIMP SetRect(const RECT* area) override {
        if (!area) return E_INVALIDARG;
        area_ = *area;
        place();
        return S_OK;
    }
    IFACEMETHODIMP DoPreview() override {
        if (!initialized_ || !parent_) return E_UNEXPECTED;
        if (window_) return S_OK;
        if (!registerWindowClass()) return HRESULT_FROM_WIN32(GetLastError());
        window_ = CreateWindowExW(0, kWindowClass, nullptr,
                                  WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                  area_.left, area_.top,
                                  area_.right - area_.left, area_.bottom - area_.top,
                                  parent_, nullptr, g_module, this);
        if (!window_) return HRESULT_FROM_WIN32(GetLastError());
        return S_OK;
    }
    IFACEMETHODIMP Unload() override {
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
        parent_ = nullptr;
        document_.close();
        bitmap_ = PreviewBitmap{};
        drawnWidth_ = drawnHeight_ = -1;
        status_ = PreviewStatus::NotLoaded;
        initialized_ = false;
        return S_OK;
    }
    IFACEMETHODIMP SetFocus() override {
        if (!window_) return S_FALSE;
        ::SetFocus(window_);
        return S_OK;
    }
    IFACEMETHODIMP QueryFocus(HWND* focus) override {
        if (!focus) return E_POINTER;
        *focus = GetFocus();
        return *focus ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    }
    IFACEMETHODIMP TranslateAccelerator(MSG* message) override {
        // Keys the preview does not use go back to Explorer.
        IPreviewHandlerFrame* frame = nullptr;
        if (!site_ || FAILED(site_->QueryInterface(IID_PPV_ARGS(&frame)))) return S_FALSE;
        const HRESULT hr = frame->TranslateAccelerator(message);
        frame->Release();
        return hr;
    }

    // IOleWindow
    IFACEMETHODIMP GetWindow(HWND* window) override {
        if (!window) return E_POINTER;
        *window = parent_;
        return S_OK;
    }
    IFACEMETHODIMP ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }

    // IObjectWithSite
    IFACEMETHODIMP SetSite(IUnknown* site) override {
        if (site) site->AddRef();
        if (site_) site_->Release();
        site_ = site;
        return S_OK;
    }
    IFACEMETHODIMP GetSite(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        return site_ ? site_->QueryInterface(iid, object) : E_FAIL;
    }

private:
    ~PreviewHandler() {
        Unload();
        SetSite(nullptr);
        InterlockedDecrement(&g_references);
    }

    void place() {
        if (!window_) return;
        SetWindowPos(window_, nullptr, area_.left, area_.top,
                     area_.right - area_.left, area_.bottom - area_.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(window_, nullptr, FALSE);
    }

    static bool registerWindowClass() {
        WNDCLASSEXW existing = {sizeof(existing)};
        if (GetClassInfoExW(g_module, kWindowClass, &existing)) return true;
        WNDCLASSEXW description = {sizeof(description)};
        description.style = CS_HREDRAW | CS_VREDRAW;
        description.lpfnWndProc = windowProc;
        description.hInstance = g_module;
        description.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        description.lpszClassName = kWindowClass;
        return RegisterClassExW(&description) != 0;
    }

    // Draws the whole client area; the page is re-rendered when the size changed.
    void paint(HDC dc) {
        RECT client = {};
        GetClientRect(window_, &client);
        const int width = client.right;
        const int height = client.bottom;
        const int margin = 8;

        if (status_ == PreviewStatus::Ok &&
            (width != drawnWidth_ || height != drawnHeight_)) {
            drawnWidth_ = width;
            drawnHeight_ = height;
            try {
                status_ = document_.render(width - 2 * margin, height - 2 * margin, bitmap_);
            } catch (const std::bad_alloc&) {
                status_ = PreviewStatus::Unreadable;
            }
        }

        FillRect(dc, &client, GetSysColorBrush(COLOR_APPWORKSPACE));
        if (status_ != PreviewStatus::Ok) {
            FillRect(dc, &client, GetSysColorBrush(COLOR_WINDOW));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            const HGDIOBJ old = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            RECT text = client;
            InflateRect(&text, -margin, -margin);
            DrawTextW(dc, messageFor(status_), -1, &text,
                      DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, old);
            return;
        }
        if (bitmap_.bgra.empty()) return;

        BITMAPINFO info = {};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = bitmap_.width;
        info.bmiHeader.biHeight = -bitmap_.height;  // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(dc,
                          (width - bitmap_.width) / 2, (height - bitmap_.height) / 2,
                          bitmap_.width, bitmap_.height, 0, 0, 0, bitmap_.height,
                          bitmap_.bgra.data(), &info, DIB_RGB_COLORS);
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(l);
            auto* handler = static_cast<PreviewHandler*>(create->lpCreateParams);
            handler->window_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(handler));
        }
        auto* handler = reinterpret_cast<PreviewHandler*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (handler) {
            switch (message) {
            case WM_ERASEBKGND:
                return 1;  // paint() covers everything
            case WM_PAINT: {
                PAINTSTRUCT ps = {};
                const HDC dc = BeginPaint(window, &ps);
                handler->paint(dc);
                EndPaint(window, &ps);
                return 0;
            }
            case WM_PRINTCLIENT:
                handler->paint(reinterpret_cast<HDC>(w));
                return 0;
            case WM_NCDESTROY:
                SetWindowLongPtrW(window, GWLP_USERDATA, 0);
                handler->window_ = nullptr;  // Explorer may destroy the parent first
                break;
            }
        }
        return DefWindowProcW(window, message, w, l);
    }

    LONG count_ = 1;
    HWND parent_ = nullptr;
    HWND window_ = nullptr;
    RECT area_ = {};
    IUnknown* site_ = nullptr;
    bool initialized_ = false;
    PreviewStatus status_ = PreviewStatus::NotLoaded;
    PreviewDocument document_;
    PreviewBitmap bitmap_;
    int drawnWidth_ = -1;
    int drawnHeight_ = -1;
};

}  // namespace

HRESULT createPreviewHandler(REFIID iid, void** object) {
    auto* handler = new (std::nothrow) PreviewHandler();
    if (!handler) return E_OUTOFMEMORY;
    const HRESULT hr = handler->QueryInterface(iid, object);
    handler->Release();
    return hr;
}

void unregisterPreviewWindowClass() {
    UnregisterClassW(kWindowClass, g_module);
}

}  // namespace pdffix
