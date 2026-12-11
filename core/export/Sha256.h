// Sha256: small self-contained SHA-256 (FIPS 180-4) used to identify export source snapshots. No external dependency.
#pragma once

#include <cstdint>
#include <string>

namespace pdffix::pexport {

class Sha256 {
public:
    Sha256();
    void update(const void* data, size_t len);
    /** Finishes and returns lower-case hex. The object must not be reused afterwards. */
    std::string hexDigest();
    static std::string hashHex(const void* data, size_t len);
    /** Raw 32-byte digest without allocating (usable where no C++ object may be alive across a longjmp). */
    static void hash(const void* data, size_t len, std::uint8_t out[32]);

private:
    void block(const std::uint8_t* p);
    std::uint32_t h_[8];
    std::uint8_t buf_[64];
    size_t bufLen_ = 0;
    std::uint64_t total_ = 0;
};

}  // namespace pdffix::pexport
