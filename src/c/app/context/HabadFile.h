// HabadFile.h - .habad, the binary form of text documents (large texts and presentations). The format is
// described in docs/habad_format.md. Everything here throws std::runtime_error.
#pragma once
#include "Os.h"
#include "RichText.h"
#include <cstdint>
#include <fstream>
#include <string>

namespace haba {

enum class HabadKind : uint8_t { Text = 1, Presentation = 2 };

bool hasExtension(const std::string& path, const std::string& extension);  // ".habad"; ignores case
bool isHabadFile(const std::string& path);                                 // by its first bytes

// Writes the pages one after the other. The target is replaced by commit() only.
class HabadWriter {
public:
    // `formatted`: with the fonts and styles of the pages (version 2).
    HabadWriter(const std::string& path, HabadKind kind, size_t pages, uint64_t bytes, bool formatted = false);
    void page(const RichText& text);
    void commit();
private:
    os::AtomicFile file_;
    std::string out_;
    uint64_t pagesLeft_, bytesLeft_;
    bool formatted_;
};

class HabadReader {
public:
    explicit HabadReader(const std::string& path);
    HabadKind kind() const { return kind_; }
    bool next(RichText& page);  // false after the last page; a damaged file never gets that far
private:
    [[noreturn]] void damaged() const;
    std::string part(uint64_t most);
    std::string path_;
    std::ifstream in_;
    HabadKind kind_ = HabadKind::Text;
    uint64_t pagesLeft_ = 0, bytesLeft_ = 0;
    bool formatted_ = false;
};

// Whole documents, text only.
void writeHabad(const std::string& path, HabadKind kind, const std::string& text);
std::string readHabad(const std::string& path, HabadKind* kind = nullptr);

}  // namespace haba
