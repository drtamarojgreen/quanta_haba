#ifndef SORREL_SDD_UTIL_FACT_UTILS_H
#define SORREL_SDD_UTIL_FACT_UTILS_H

// Sorrel SDD card utilities (standard library only).
//
// A card reads its facts (tests/sdd/facts/*.facts, lines "Is <key> = <value>"), observes the
// system, and reports each observation with Card::result(). The fact with the same key holds
// the *expected* value; a card passes when every observation matches its fact, so known gaps
// are documented as facts ("Is x = false") instead of silently passing. Checkout evidence is
// appended to tests/sdd/checkouts/<name>.checkout; the process exit code is the number of
// mismatches (tests/sdd/run_cards.sh turns that into a suite result).

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace Sorrel::Sdd::Util {

inline std::string trim(const std::string& s) {
    auto start = s.begin();
    while (start != s.end() && std::isspace(static_cast<unsigned char>(*start))) {
        start++;
    }
    if (start == s.end()) return "";
    auto end = s.end();
    do {
        end--;
    } while (std::distance(start, end) > 0 && std::isspace(static_cast<unsigned char>(*end)));
    return std::string(start, end + 1);
}

// Repository root: $SORREL_REPO_ROOT, else the first parent of the working directory that
// contains src/c/CMakeLists.txt. Cards never depend on where they are started from.
inline fs::path repoRoot() {
    if (const char* env = std::getenv("SORREL_REPO_ROOT")) return fs::path(env);
    std::error_code ec;
    for (fs::path p = fs::current_path(ec); !p.empty(); p = p.parent_path()) {
        if (fs::exists(p / "src" / "c" / "CMakeLists.txt", ec)) return p;
        if (p == p.parent_path()) break;
    }
    return fs::current_path(ec);
}

inline fs::path repoPath(const std::string& relative) { return repoRoot() / fs::path(relative); }

// Whole file as a string ("" when missing).
inline std::string readSource(const std::string& relative) {
    std::ifstream in(repoPath(relative), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Concatenation of several source files (a feature may live in more than one front end).
inline std::string readSources(const std::vector<std::string>& relatives) {
    std::string all;
    for (const auto& r : relatives) all += readSource(r) + "\n";
    return all;
}

// All files directly inside a repository directory with one of the extensions, concatenated.
inline std::string readSourceDir(const std::string& relativeDir, const std::vector<std::string>& extensions) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(repoPath(relativeDir), ec))
        if (std::find(extensions.begin(), extensions.end(), e.path().extension().string()) != extensions.end())
            files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::string all;
    for (const auto& f : files) {
        std::ifstream in(f, std::ios::binary);
        all += std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()) + "\n";
    }
    return all;
}

inline bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

class FactReader {
public:
    static std::map<std::string, std::string> readFacts(const std::string& filename) {
        std::map<std::string, std::string> facts;

        std::string target_path = "";

        // 1. Environment variable
        const char* env_dir = std::getenv("SORREL_FACTS_DIR");
        if (env_dir) {
            fs::path p = fs::path(env_dir) / filename;
            if (fs::exists(p)) target_path = p.string();
        }

        // 2. The repository's facts directory, then paths relative to the working directory
        if (target_path.empty()) {
            std::vector<fs::path> search_dirs = {repoPath("tests/sdd/facts"), "facts", "../facts", "../../facts"};
            for (const auto& dir : search_dirs) {
                fs::path p = dir / filename;
                if (fs::exists(p)) {
                    target_path = p.string();
                    break;
                }
            }
        }

        // 3. Fallback to direct path if still empty
        if (target_path.empty()) target_path = filename;

        std::ifstream file(target_path);
        if (!file.is_open()) {
             std::cerr << "Error: Could not read facts for '" << filename << "' (checked: " << target_path << ")" << std::endl;
             std::cerr << "Current path: " << fs::current_path() << std::endl;
             return facts;
        }

        std::string line;
        while (std::getline(file, line)) {
            std::string trimmed = trim(line);
            if (trimmed.empty() || trimmed[0] == '#' || trimmed.find("Situation:") == 0) continue;

            size_t space_pos = trimmed.find(' ');
            if (space_pos == std::string::npos) continue;

            std::string rest = trim(trimmed.substr(space_pos + 1));
            size_t eq_pos = rest.find('=');
            if (eq_pos != std::string::npos) {
                std::string key = trim(rest.substr(0, eq_pos));
                std::string value = trim(rest.substr(eq_pos + 1));
                facts[key] = value;
            }
        }
        return facts;
    }
};

// Evidence ledger for one card binary.
class Card {
public:
    // factsFile: e.g. "parser_parity.facts"; checkout: basename of tests/sdd/checkouts/<checkout>.checkout
    Card(const std::string& factsFile, const std::string& checkout)
        : facts_(FactReader::readFacts(factsFile)), checkout_(checkout) {}

    const std::map<std::string, std::string>& facts() const { return facts_; }
    std::string fact(const std::string& key, const std::string& fallback = "") const {
        auto it = facts_.find(key);
        return it == facts_.end() ? fallback : it->second;
    }
    bool factTrue(const std::string& key, bool fallback = true) const {
        auto it = facts_.find(key);
        return it == facts_.end() ? fallback : (it->second == "true" || it->second == "1");
    }

    void begin(const std::string& cardName) { std::cout << "[SDD Card: " << cardName << "]" << std::endl; }

    // Reports an observation. The expected value is the fact with the same key (default: true).
    bool result(const std::string& key, bool observed) {
        bool expected = factTrue(key, true);
        bool ok = observed == expected;
        std::cout << key << " = " << (observed ? "true" : "false");
        if (!ok) std::cout << "   <-- MISMATCH (fact expects " << (expected ? "true" : "false") << ")";
        std::cout << std::endl;
        if (!ok) ++mismatches_;
        return ok;
    }

    // Numeric evidence (printed and written to the checkout, never compared).
    void measure(const std::string& key, long long value) {
        std::cout << key << " = " << value << std::endl;
        checkout(key, std::to_string(value));
    }

    void checkout(const std::string& key, const std::string& value) const {
        fs::path dir = repoPath("tests/sdd/checkouts");
        std::error_code ec;
        fs::create_directories(dir, ec);
        std::ofstream out(dir / (checkout_ + ".checkout"), std::ios::app);
        out << key << " = " << value << std::endl;
    }

    int mismatches() const { return mismatches_; }
    int exitCode() const { return mismatches_ > 255 ? 255 : mismatches_; }

private:
    std::map<std::string, std::string> facts_;
    std::string checkout_;
    int mismatches_ = 0;
};

} // namespace Sorrel::Sdd::Util

#endif // SORREL_SDD_UTIL_FACT_UTILS_H
