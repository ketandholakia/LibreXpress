// First-page rendering for the Explorer preview handler. No Qt and no COM
// (see docs/prepress/PREVIEW_HANDLER_SPEC.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct fz_context;
struct pdf_document;

namespace pdffix {

// Larger files get a message instead of a preview.
constexpr std::size_t kPreviewMaxBytes = 100u * 1024u * 1024u;

enum class PreviewStatus {
    Ok,
    NotLoaded,
    TooLarge,
    Encrypted,
    Unreadable
};

// An opaque top-down BGRA image, 4 bytes per pixel.
struct PreviewBitmap {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> bgra;
};

class PreviewDocument {
public:
    PreviewDocument() = default;
    ~PreviewDocument();
    PreviewDocument(const PreviewDocument&) = delete;
    PreviewDocument& operator=(const PreviewDocument&) = delete;

    // Takes the file's bytes. Any document loaded before is closed.
    PreviewStatus load(std::vector<std::uint8_t> bytes);

    // Draws page 1 on white, as large as fits in maxWidth x maxHeight.
    PreviewStatus render(int maxWidth, int maxHeight, PreviewBitmap& out);

    void close();

private:
    std::vector<std::uint8_t> bytes_;
    fz_context* ctx_ = nullptr;
    pdf_document* doc_ = nullptr;
};

}  // namespace pdffix
