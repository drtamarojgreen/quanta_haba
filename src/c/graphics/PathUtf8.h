// PathUtf8.h - all engine paths are UTF-8. On Windows, narrow std::fstream paths use the
// ANSI code page, so non-ASCII names would fail; std::filesystem::u8path fixes that.
#pragma once
#include <filesystem>
#include <string>
#include <system_error>

namespace hg {
inline std::filesystem::path u8(const std::string& utf8) { return std::filesystem::u8path(utf8); }

// Replaces `to` with `from` (overwriting on every platform).
inline bool replaceFile(const std::string& from, const std::string& to) {
    std::error_code ec;
    std::filesystem::rename(u8(from), u8(to), ec);
    if (!ec) return true;
    std::filesystem::remove(u8(to), ec);
    std::filesystem::rename(u8(from), u8(to), ec);
    return !ec;
}
}  // namespace hg
