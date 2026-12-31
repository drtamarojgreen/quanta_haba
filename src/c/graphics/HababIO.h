// HababIO.h - reader/writer for the binary .habab format (see docs/graphics_design_plan.md §5).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace hg {

class Document;

struct HababHeaderInfo {
    uint16_t major = 0, minor = 0;
    uint8_t docType = 0;
    uint32_t chunkCount = 0;
};

class HababIO {
public:
    static constexpr uint16_t kMajor = 1;
    static constexpr uint16_t kMinor = 0;
    static const uint8_t kMagic[8];
    static constexpr uint32_t kMaxCanvas = 16384;     // pixels per side
    static constexpr int64_t kMaxFrameSpan = 1000000; // frames

    static bool writeToMemory(const Document& doc, std::vector<uint8_t>& out, std::string& err);
    static bool readFromMemory(const std::vector<uint8_t>& data, Document& doc, std::string& err);
    // Atomic save (temp file + rename).
    static bool save(const Document& doc, const std::string& path, std::string& err);
    static bool load(const std::string& path, Document& doc, std::string& err);
    static bool readHeader(const std::string& path, HababHeaderInfo& info, std::string& err);
    // Validates all chunk CRCs; fills a human-readable chunk listing.
    static bool validate(const std::string& path, std::vector<std::string>& report, std::string& err);
};

uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0);

} // namespace hg
