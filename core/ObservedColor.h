#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pdffix {
// Runtime callback classification, NOT a claim about a PDF resource dictionary.
enum class ObservedSpaceClass {
    Unknown, DeviceCMYK, DeviceGray, DeviceRGB, Separation, DeviceN,
    NChannel, ICCBased, Lab, CalRGB, CalGray, Indexed, Pattern, Unsupported
};
struct ObservedColorSpace {
    ObservedSpaceClass classification = ObservedSpaceClass::Unknown;
    uint64_t identity = 0; // definition identity within one scan only
    int componentCount = 0;
    std::string description;
    std::vector<std::string> names; // exact decoded ordered colourant names
    bool complete = false;
};
} // namespace pdffix
