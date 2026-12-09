// Implementation of the shared-locks context factory. See MupdfContext.h for the full rationale.
#include "MupdfContext.h"

#include <mutex>
#include <new>

extern "C" {
#include <mupdf/fitz.h>
}

namespace pdffix {

namespace {

/** One real mutex per MuPDF lock index (FZ_LOCK_ALLOC, FZ_LOCK_FREETYPE, FZ_LOCK_GLYPHCACHE). */
struct SharedLocks {
    std::mutex mutexes[FZ_LOCK_MAX];

    fz_locks_context make() {
        fz_locks_context l;
        l.user = mutexes;
        l.lock = [](void* user, int lock) { static_cast<std::mutex*>(user)[lock].lock(); };
        l.unlock = [](void* user, int lock) { static_cast<std::mutex*>(user)[lock].unlock(); };
        return l;
    }
};

SharedLocks& sharedLocks() {
    static SharedLocks instance;  // function-local static: constructed before the first context
    return instance;
}

}  // namespace

fz_context* newMupdfContext(size_t storeBytes) {
    const fz_locks_context locks = sharedLocks().make();
    return fz_new_context(nullptr, &locks, storeBytes);
}

}  // namespace pdffix
