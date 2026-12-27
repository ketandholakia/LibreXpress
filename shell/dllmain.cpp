// DLL entry points and class factory for the preview handler and thumbnails.
#include <initguid.h>

#include "PreviewHandler.h"

#include <new>

namespace {

using Create = HRESULT (*)(REFIID, void**);

class ClassFactory final : public IClassFactory {
public:
    explicit ClassFactory(Create create) : create_(create) {
        InterlockedIncrement(&pdffix::g_references);
    }

    IFACEMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        if (iid != IID_IUnknown && iid != IID_IClassFactory) {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<IClassFactory*>(this);
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&count_); }
    IFACEMETHODIMP_(ULONG) Release() override {
        const ULONG left = InterlockedDecrement(&count_);
        if (left == 0) delete this;
        return left;
    }
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        return create_(iid, object);
    }
    IFACEMETHODIMP LockServer(BOOL lock) override {
        if (lock)
            InterlockedIncrement(&pdffix::g_references);
        else
            InterlockedDecrement(&pdffix::g_references);
        return S_OK;
    }

private:
    ~ClassFactory() { InterlockedDecrement(&pdffix::g_references); }
    LONG count_ = 1;
    const Create create_;
};

}  // namespace

BOOL APIENTRY DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        pdffix::g_module = module;
        DisableThreadLibraryCalls(module);
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        pdffix::unregisterPreviewWindowClass();
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    Create create = nullptr;
    if (clsid == pdffix::kPreviewHandlerClsid)
        create = pdffix::createPreviewHandler;
    else if (clsid == pdffix::kThumbnailClsid)
        create = pdffix::createThumbnailProvider;
    else
        return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) ClassFactory(create);
    if (!factory) return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(iid, object);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() {
    return pdffix::g_references == 0 ? S_OK : S_FALSE;
}
