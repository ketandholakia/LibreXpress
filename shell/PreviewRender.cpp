#include "PreviewRender.h"

#include "MupdfContext.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace pdffix {

namespace {

constexpr std::size_t kStoreBytes = 64u * 1024u * 1024u;
constexpr int kMaxSide = 8192;

// prevhost.exe has no console; MuPDF's messages have nowhere to go.
void discardMessage(void*, const char*) {}

}  // namespace

PreviewDocument::~PreviewDocument() {
    close();
}

void PreviewDocument::close() {
    if (ctx_) {
        if (doc_) pdf_drop_document(ctx_, doc_);
        fz_drop_context(ctx_);
    }
    doc_ = nullptr;
    ctx_ = nullptr;
    bytes_.clear();
    bytes_.shrink_to_fit();
}

PreviewStatus PreviewDocument::load(std::vector<std::uint8_t> bytes) {
    close();
    if (bytes.size() > kPreviewMaxBytes) return PreviewStatus::TooLarge;
    if (bytes.empty()) return PreviewStatus::Unreadable;
    bytes_ = std::move(bytes);

    ctx_ = newMupdfContext(kStoreBytes);
    if (!ctx_) return PreviewStatus::Unreadable;
    fz_set_warning_callback(ctx_, discardMessage, nullptr);
    fz_set_error_callback(ctx_, discardMessage, nullptr);

    fz_stream* stream = nullptr;
    PreviewStatus status = PreviewStatus::Ok;
    fz_var(stream);
    fz_var(status);
    fz_try(ctx_) {
        stream = fz_open_memory(ctx_, bytes_.data(), bytes_.size());
        doc_ = pdf_open_document_with_stream(ctx_, stream);
        if (pdf_needs_password(ctx_, doc_))
            status = PreviewStatus::Encrypted;
        else if (pdf_count_pages(ctx_, doc_) < 1)
            status = PreviewStatus::Unreadable;
    }
    fz_always(ctx_) {
        fz_drop_stream(ctx_, stream);  // the document keeps its own reference
    }
    fz_catch(ctx_) {
        status = PreviewStatus::Unreadable;
    }
    if (status != PreviewStatus::Ok) close();
    return status;
}

PreviewStatus PreviewDocument::render(int maxWidth, int maxHeight, PreviewBitmap& out) {
    out = PreviewBitmap{};
    if (!doc_) return PreviewStatus::NotLoaded;
    maxWidth = std::min(maxWidth, kMaxSide);
    maxHeight = std::min(maxHeight, kMaxSide);
    if (maxWidth <= 0 || maxHeight <= 0) return PreviewStatus::Ok;  // nothing to draw

    fz_page* page = nullptr;
    fz_pixmap* pixmap = nullptr;
    fz_device* device = nullptr;
    PreviewStatus status = PreviewStatus::Ok;
    fz_var(page);
    fz_var(pixmap);
    fz_var(device);
    fz_var(status);
    fz_try(ctx_) {
        page = fz_load_page(ctx_, &doc_->super, 0);
        const fz_rect bounds = fz_bound_page(ctx_, page);
        const float pageWidth = bounds.x1 - bounds.x0;
        const float pageHeight = bounds.y1 - bounds.y0;
        if (!(pageWidth > 0) || !(pageHeight > 0))
            fz_throw(ctx_, FZ_ERROR_FORMAT, "page has no size");

        const float scale = std::min(maxWidth / pageWidth, maxHeight / pageHeight);
        const fz_matrix ctm = fz_scale(scale, scale);
        fz_irect box = fz_round_rect(fz_transform_rect(bounds, ctm));
        // Rounding outwards may add a pixel; a very thin page still gets one.
        box.x1 = box.x0 + std::max(1, std::min(box.x1 - box.x0, maxWidth));
        box.y1 = box.y0 + std::max(1, std::min(box.y1 - box.y0, maxHeight));

        // Paper is white: a transparent pixmap would reach GDI as black.
        pixmap = fz_new_pixmap_with_bbox(ctx_, fz_device_bgr(ctx_), box, nullptr, 1);
        fz_clear_pixmap_with_value(ctx_, pixmap, 0xFF);
        device = fz_new_draw_device(ctx_, fz_identity, pixmap);
        fz_run_page(ctx_, page, device, ctm, nullptr);
        fz_close_device(ctx_, device);

        const int width = fz_pixmap_width(ctx_, pixmap);
        const int height = fz_pixmap_height(ctx_, pixmap);
        const std::size_t row = static_cast<std::size_t>(width) * 4;
        const std::size_t stride = static_cast<std::size_t>(fz_pixmap_stride(ctx_, pixmap));
        const unsigned char* samples = fz_pixmap_samples(ctx_, pixmap);
        bool copied = true;
        try {
            out.bgra.resize(row * height);
        } catch (...) {
            copied = false;  // no C++ exception may cross fz_try
        }
        if (!copied) fz_throw(ctx_, FZ_ERROR_SYSTEM, "out of memory");
        for (int y = 0; y < height; ++y)
            std::memcpy(out.bgra.data() + row * y, samples + stride * y, row);
        out.width = width;
        out.height = height;
    }
    fz_always(ctx_) {
        fz_drop_device(ctx_, device);
        fz_drop_pixmap(ctx_, pixmap);
        fz_drop_page(ctx_, page);
    }
    fz_catch(ctx_) {
        status = PreviewStatus::Unreadable;
    }
    if (status != PreviewStatus::Ok) out = PreviewBitmap{};
    return status;
}

}  // namespace pdffix
