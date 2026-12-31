// common.h - shared helpers for the step definitions.
#pragma once
#include "../bdd.h"
#include <filesystem>
#include <string>

#ifndef HABA_SOURCE_ROOT
#define HABA_SOURCE_ROOT "."
#endif

namespace steps {

inline std::filesystem::path repoPath(const std::string& relative) { return std::filesystem::path(HABA_SOURCE_ROOT) / relative; }

// A fresh empty directory for one scenario, removed when the scenario ends.
inline std::filesystem::path scratchDir(bdd::Context& ctx, const std::string& name) {
    static int counter = 0;
    auto dir = std::filesystem::temp_directory_path() / ("haba_bdd_" + name + "_" + std::to_string(++counter));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    ctx.onCleanup([dir] {
        std::error_code e2;
        std::filesystem::remove_all(dir, e2);
    });
    return dir;
}

inline size_t countLines(const std::string& s) {
    if (s.empty()) return 0;
    size_t n = 1;
    for (char c : s) if (c == '\n') ++n;
    return n;
}

// Status messages from the 3D and 2D editors share the "the status reads" step.
inline void recordStatus(bdd::Context& ctx, const std::string& status) {
    if (!status.empty()) ctx.set<std::string>("status", status);
}

}  // namespace steps
