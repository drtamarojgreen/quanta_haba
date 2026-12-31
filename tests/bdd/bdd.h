// bdd.h - a small behaviour-driven test runner for native C++ (C++17 standard library only).
//
// Features are plain Gherkin files (tests/bdd/features/*.feature):
//
//   @tag
//   Feature: ...
//     Background:
//       Given ...
//     Scenario: ...
//       Given a step with {int} and "strings"
//       And a table:
//         | name | value |
//         | a    | 1     |
//       And a doc string:
//         """
//         text
//         """
//     Scenario Outline: ... <placeholder> ...
//       When ... <placeholder>
//       Examples:
//         | placeholder |
//         | 1           |
//
// Step definitions are C++ lambdas registered with BDD_STEP(pattern, body). A pattern is a
// Cucumber expression ({int}, {float}, {string}, {word}, {} and literal text) or, when it starts
// with '^', a std::regex. Given/When/Then/And/But all look up the same registry. Every scenario
// gets a fresh bdd::Context (typed per-scenario state plus cleanup hooks).
#pragma once

#include <algorithm>
#include <any>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace bdd {

// ------------------------------------------------------------------ failures & expectations
struct Failure : std::exception {
    std::string message;
    explicit Failure(std::string m) : message(std::move(m)) {}
    const char* what() const noexcept override { return message.c_str(); }
};

template <class T>
std::string show(const T& v) {
    std::ostringstream o;
    if constexpr (std::is_same_v<T, bool>) o << (v ? "true" : "false");
    else if constexpr (std::is_same_v<T, std::string>) o << '"' << v << '"';
    else o << v;
    return o.str();
}

inline void fail(const std::string& message) { throw Failure(message); }

#define BDD_EXPECT(cond)                                                                                              \
    do {                                                                                                              \
        if (!(cond)) ::bdd::fail(std::string("expected ") + #cond + "  (" + __FILE__ + ":" + std::to_string(__LINE__) + ")"); \
    } while (0)

template <class A, class B>
void expectEq(const A& actual, const B& expected, const std::string& what) {
    if (!(actual == expected)) fail(what + ": expected " + show(expected) + ", got " + show(actual));
}

inline void expectNear(double actual, double expected, double tolerance, const std::string& what) {
    if (!(std::fabs(actual - expected) <= tolerance))
        fail(what + ": expected " + show(expected) + " ± " + show(tolerance) + ", got " + show(actual));
}

// ------------------------------------------------------------------ step data
using Table = std::vector<std::vector<std::string>>;

struct Args {
    std::vector<std::string> values;
    const std::string& s(size_t i) const {
        if (i >= values.size()) fail("step argument " + std::to_string(i) + " is missing");
        return values[i];
    }
    int i(size_t k) const { return std::stoi(s(k)); }
    double f(size_t k) const { return std::stod(s(k)); }
    size_t size() const { return values.size(); }
};

// Per-scenario state. Values are typed: ctx.set<T>("key", value); ctx.get<T>("key").
class Context {
public:
    ~Context() { cleanup(); }
    template <class T>
    T& set(const std::string& key, T value) {
        values_[key] = std::make_shared<std::any>(std::move(value));
        return std::any_cast<T&>(*values_[key]);
    }
    template <class T>
    T& get(const std::string& key) {
        auto it = values_.find(key);
        if (it == values_.end()) fail("no scenario value named '" + key + "' (was an earlier step skipped?)");
        T* p = std::any_cast<T>(it->second.get());
        if (!p) fail("scenario value '" + key + "' has a different type");
        return *p;
    }
    template <class T>
    T& getOr(const std::string& key, T fallback) {
        if (!has(key)) return set<T>(key, std::move(fallback));
        return get<T>(key);
    }
    bool has(const std::string& key) const { return values_.count(key) != 0; }
    // Runs when the scenario ends, also after a failure (newest first).
    void onCleanup(std::function<void()> fn) { cleanups_.push_back(std::move(fn)); }
    void cleanup() {
        while (!cleanups_.empty()) {
            auto fn = std::move(cleanups_.back());
            cleanups_.pop_back();
            try { fn(); } catch (...) {}
        }
    }
    // Attached data of the current step.
    const Table& table() const {
        if (table_.empty()) fail("this step needs a data table");
        return table_;
    }
    // Data table rows as maps keyed by the header row.
    std::vector<std::map<std::string, std::string>> rows() const {
        const Table& t = table();
        std::vector<std::map<std::string, std::string>> out;
        for (size_t r = 1; r < t.size(); ++r) {
            std::map<std::string, std::string> row;
            for (size_t c = 0; c < t[0].size() && c < t[r].size(); ++c) row[t[0][c]] = t[r][c];
            out.push_back(row);
        }
        return out;
    }
    const std::string& docString() const { return docString_; }
    Table table_;
    std::string docString_;

private:
    std::map<std::string, std::shared_ptr<std::any>> values_;
    std::vector<std::function<void()>> cleanups_;
};

using StepFn = std::function<void(Context&, const Args&)>;

// ------------------------------------------------------------------ step registry
struct StepDef {
    std::string pattern;
    std::regex re;
    StepFn fn;
    std::string file;
    int line;
    std::vector<bool> stringGroups;  // capture groups that came from {string} (unescaped on match)
};

inline std::vector<StepDef>& registry() {
    static std::vector<StepDef> r;
    return r;
}

// Cucumber expression -> anchored std::regex. {string} accepts \" inside the quotes.
inline std::string toRegex(const std::string& expr, std::vector<bool>* stringGroups = nullptr) {
    if (!expr.empty() && expr[0] == '^') return expr;
    static const std::string special = ".^$|()[]*+?\\/";
    std::string out = "^";
    for (size_t i = 0; i < expr.size(); ++i) {
        if (expr[i] == '{') {
            size_t end = expr.find('}', i);
            std::string type = expr.substr(i + 1, end - i - 1);
            if (type == "int") out += "(-?\\d+)";
            else if (type == "float") out += "(-?\\d+(?:\\.\\d+)?)";
            else if (type == "string") out += "\"((?:[^\"\\\\]|\\\\.)*)\"";
            else if (type == "word") out += "(\\S+)";
            else out += "(.*)";
            if (stringGroups) stringGroups->push_back(type == "string");
            i = end;
            continue;
        }
        if (special.find(expr[i]) != std::string::npos) out += '\\';
        out += expr[i];
    }
    return out + "$";
}

struct Registrar {
    Registrar(const std::string& pattern, StepFn fn, const char* file, int line) {
        std::vector<bool> strings;
        std::string re = toRegex(pattern, &strings);
        registry().push_back({pattern, std::regex(re), std::move(fn), file, line, strings});
    }
};

#define BDD_CONCAT2(a, b) a##b
#define BDD_CONCAT(a, b) BDD_CONCAT2(a, b)
#define BDD_STEP(pattern, ...) \
    static ::bdd::Registrar BDD_CONCAT(bdd_step_, __LINE__)(pattern, __VA_ARGS__, __FILE__, __LINE__)

// ------------------------------------------------------------------ Gherkin model & parser
struct Step {
    std::string keyword;  // Given / When / Then / And / But / *
    std::string text;
    Table table;
    std::string docString;
    int line = 0;
};

struct Scenario {
    std::string name;
    std::set<std::string> tags;
    std::vector<Step> steps;
    int line = 0;
};

struct Feature {
    std::string file, name;
    std::set<std::string> tags;
    std::vector<Step> background;
    std::vector<Scenario> scenarios;  // outlines already expanded
};

inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r");
    return s.substr(a, b - a + 1);
}

inline bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }

inline std::vector<std::string> tableCells(const std::string& line) {
    std::vector<std::string> cells;
    std::string t = trim(line);
    std::string cell;
    for (size_t i = 1; i < t.size(); ++i) {
        if (t[i] == '\\' && i + 1 < t.size()) { cell += t[++i]; continue; }  // \| in a cell
        if (t[i] == '|') { cells.push_back(trim(cell)); cell.clear(); continue; }
        cell += t[i];
    }
    return cells;
}

inline std::string substitute(std::string s, const std::map<std::string, std::string>& values) {
    for (const auto& v : values) {
        std::string key = "<" + v.first + ">";
        for (size_t p = s.find(key); p != std::string::npos; p = s.find(key, p + v.second.size())) s.replace(p, key.size(), v.second);
    }
    return s;
}

inline Feature parseFeature(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot read " + path);
    Feature f;
    f.file = path;
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) lines.push_back(l);

    enum class Block { None, Background, Scenario, Outline, Examples } block = Block::None;
    std::set<std::string> pendingTags;
    Scenario current, outline;
    Table examples;
    std::vector<Step>* steps = nullptr;
    auto flushOutline = [&]() {
        if (examples.size() < 2) return;
        for (size_t r = 1; r < examples.size(); ++r) {
            std::map<std::string, std::string> row;
            for (size_t c = 0; c < examples[0].size() && c < examples[r].size(); ++c) row[examples[0][c]] = examples[r][c];
            Scenario s = outline;
            s.name = substitute(outline.name, row) + "  [example " + std::to_string(r) + "]";
            for (auto& st : s.steps) {
                st.text = substitute(st.text, row);
                st.docString = substitute(st.docString, row);
                for (auto& rowCells : st.table)
                    for (auto& cell : rowCells) cell = substitute(cell, row);
            }
            f.scenarios.push_back(s);
        }
        examples.clear();
    };
    auto closeBlock = [&]() {
        if (block == Block::Scenario) f.scenarios.push_back(current);
        if (block == Block::Outline || block == Block::Examples) flushOutline();
        block = Block::None;
    };

    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim(lines[i]);
        if (t.empty() || t[0] == '#') continue;
        if (t[0] == '@') {
            std::istringstream tags(t);
            for (std::string tag; tags >> tag;) pendingTags.insert(tag);
            continue;
        }
        if (startsWith(t, "Feature:")) {
            f.name = trim(t.substr(8));
            f.tags = pendingTags;
            pendingTags.clear();
            continue;
        }
        if (startsWith(t, "Background:")) {
            closeBlock();
            block = Block::Background;
            steps = &f.background;
            continue;
        }
        if (startsWith(t, "Scenario Outline:") || startsWith(t, "Scenario Template:")) {
            closeBlock();
            block = Block::Outline;
            outline = Scenario();
            outline.name = trim(t.substr(t.find(':') + 1));
            outline.tags = pendingTags;
            outline.line = static_cast<int>(i + 1);
            pendingTags.clear();
            steps = &outline.steps;
            continue;
        }
        if (startsWith(t, "Scenario:") || startsWith(t, "Example:")) {
            closeBlock();
            block = Block::Scenario;
            current = Scenario();
            current.name = trim(t.substr(t.find(':') + 1));
            current.tags = pendingTags;
            current.line = static_cast<int>(i + 1);
            pendingTags.clear();
            steps = &current.steps;
            continue;
        }
        if (startsWith(t, "Examples:") || startsWith(t, "Scenarios:")) {
            if (block == Block::Examples) flushOutline();  // several Examples blocks
            block = Block::Examples;
            pendingTags.clear();
            continue;
        }
        if (t[0] == '|') {
            if (block == Block::Examples) examples.push_back(tableCells(t));
            else if (steps && !steps->empty()) steps->back().table.push_back(tableCells(t));
            continue;
        }
        if (startsWith(t, "\"\"\"") || startsWith(t, "```")) {
            std::string fence = t.substr(0, 3);
            size_t indent = lines[i].find(fence);  // the fence's indentation is removed from every line
            std::string doc;
            for (++i; i < lines.size() && trim(lines[i]) != fence; ++i) {
                const std::string& l = lines[i];
                size_t strip = 0;
                while (strip < indent && strip < l.size() && l[strip] == ' ') ++strip;
                doc += l.substr(strip) + "\n";
            }
            if (!doc.empty()) doc.pop_back();
            if (steps && !steps->empty()) steps->back().docString = doc;
            continue;
        }
        static const char* keywords[] = {"Given ", "When ", "Then ", "And ", "But ", "* "};
        bool isStep = false;
        for (const char* k : keywords) {
            if (startsWith(t, k) && steps) {
                Step s;
                s.keyword = trim(k);
                s.text = trim(t.substr(std::string(k).size()));
                s.line = static_cast<int>(i + 1);
                steps->push_back(s);
                isStep = true;
                break;
            }
        }
        if (!isStep && block == Block::None) continue;  // feature description text
    }
    closeBlock();
    return f;
}

// ------------------------------------------------------------------ runner
struct Options {
    std::set<std::string> includeTags, excludeTags;
    bool dryRun = false;
    bool verbose = true;
    std::string nameFilter;
};

struct Summary {
    int scenarios = 0, scenariosPassed = 0, scenariosFailed = 0;
    int steps = 0, stepsPassed = 0, stepsFailed = 0, stepsSkipped = 0, stepsUndefined = 0;
    std::vector<std::string> failures;
};

inline std::string snippet(const std::string& text) {
    std::string pattern = std::regex_replace(text, std::regex("\"[^\"]*\""), "{string}");
    pattern = std::regex_replace(pattern, std::regex("(^|\\s)-?\\d+\\.\\d+(?=\\s|$)"), "$1{float}");
    pattern = std::regex_replace(pattern, std::regex("(^|\\s)-?\\d+(?=\\s|$)"), "$1{int}");
    return "BDD_STEP(\"" + std::regex_replace(pattern, std::regex("\""), "\\\"") + "\", [](bdd::Context& ctx, const bdd::Args& a) {\n"
           "    bdd::fail(\"not implemented\");\n});";
}

// Finds the single definition matching a step (ambiguity is an error).
inline const StepDef* match(const std::string& text, Args& args, std::string& error) {
    const StepDef* found = nullptr;
    for (const auto& d : registry()) {
        std::smatch m;
        if (!std::regex_match(text, m, d.re)) continue;
        if (found) {
            error = "ambiguous step: matches " + found->pattern + " (" + found->file + ":" + std::to_string(found->line) + ") and " +
                    d.pattern + " (" + d.file + ":" + std::to_string(d.line) + ")";
            return nullptr;
        }
        found = &d;
        args.values.clear();
        for (size_t g = 1; g < m.size(); ++g) {
            std::string v = m[g].str();
            if (g - 1 < d.stringGroups.size() && d.stringGroups[g - 1]) {  // unescape backslash-quote and double backslash
                std::string u;
                for (size_t k = 0; k < v.size(); ++k) {
                    if (v[k] == '\\' && k + 1 < v.size() && (v[k + 1] == '"' || v[k + 1] == '\\')) ++k;
                    u += v[k];
                }
                v = u;
            }
            args.values.push_back(v);
        }
    }
    return found;
}

inline bool selected(const Feature& f, const Scenario& s, const Options& o) {
    std::set<std::string> tags = f.tags;
    tags.insert(s.tags.begin(), s.tags.end());
    for (const auto& t : o.excludeTags) if (tags.count(t)) return false;
    if (!o.includeTags.empty()) {
        bool any = false;
        for (const auto& t : o.includeTags) if (tags.count(t)) any = true;
        if (!any) return false;
    }
    return o.nameFilter.empty() || s.name.find(o.nameFilter) != std::string::npos;
}

inline void runFeature(const Feature& f, const Options& o, Summary& sum) {
    bool printedFeature = false;
    for (const auto& sc : f.scenarios) {
        if (!selected(f, sc, o)) continue;
        if (!printedFeature && o.verbose) {
            std::cout << "\nFeature: " << f.name << "   # " << f.file << "\n";
            printedFeature = true;
        }
        ++sum.scenarios;
        if (o.verbose) std::cout << "\n  Scenario: " << sc.name << "\n";
        Context ctx;
        bool failed = false;
        std::vector<Step> all = f.background;
        all.insert(all.end(), sc.steps.begin(), sc.steps.end());
        for (size_t k = 0; k < all.size(); ++k) {
            const Step& st = all[k];
            ++sum.steps;
            std::string label = "    " + st.keyword + " " + st.text;
            if (failed) {
                ++sum.stepsSkipped;
                if (o.verbose) std::cout << "  - " << label.substr(4) << "   (skipped)\n";
                continue;
            }
            Args args;
            std::string error;
            const StepDef* def = match(st.text, args, error);
            if (!def) {
                ++sum.stepsUndefined;
                failed = true;
                std::string why = error.empty() ? "undefined step; implement it with:\n" + snippet(st.text) : error;
                if (o.verbose) std::cout << "  ? " << label.substr(4) << "\n" << why << "\n";
                sum.failures.push_back(f.file + ":" + std::to_string(st.line) + "  " + sc.name + "\n      " + st.text + "\n      " + why);
                continue;
            }
            if (o.dryRun) {
                ++sum.stepsPassed;
                continue;
            }
            ctx.table_ = st.table;
            ctx.docString_ = st.docString;
            try {
                def->fn(ctx, args);
                ++sum.stepsPassed;
                if (o.verbose) std::cout << "  ✓ " << label.substr(4) << "\n";
            } catch (const std::exception& e) {
                ++sum.stepsFailed;
                failed = true;
                if (o.verbose) std::cout << "  ✗ " << label.substr(4) << "\n      " << e.what() << "\n";
                sum.failures.push_back(f.file + ":" + std::to_string(st.line) + "  " + sc.name + "\n      " + st.text + "\n      " + e.what());
            }
        }
        ctx.cleanup();
        if (failed) ++sum.scenariosFailed;
        else ++sum.scenariosPassed;
    }
}

// Command line: bdd_tests [--tags @a,@b] [--exclude-tags @slow] [--name text] [--dry-run] [--quiet] files-or-dirs...
inline int runMain(int argc, char** argv, const std::string& defaultFeatureDir) {
    Options o;
    std::vector<std::string> inputs;
    auto splitTags = [](const std::string& s, std::set<std::string>& out) {
        std::stringstream ss(s);
        for (std::string t; std::getline(ss, t, ',');) if (!t.empty()) out.insert(t[0] == '@' ? t : "@" + t);
    };
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--tags" && i + 1 < argc) splitTags(argv[++i], o.includeTags);
        else if (a == "--exclude-tags" && i + 1 < argc) splitTags(argv[++i], o.excludeTags);
        else if (a == "--name" && i + 1 < argc) o.nameFilter = argv[++i];
        else if (a == "--dry-run") o.dryRun = true;
        else if (a == "--quiet") o.verbose = false;
        else if (a == "--help" || a == "-h") {
            std::cout << "usage: " << argv[0] << " [--tags @a,@b] [--exclude-tags @x] [--name text] [--dry-run] [--quiet] [features...]\n";
            return 0;
        } else inputs.push_back(a);
    }
    if (inputs.empty()) inputs.push_back(defaultFeatureDir);
    std::vector<std::string> files;
    for (const auto& in : inputs) {
        std::error_code ec;
        if (std::filesystem::is_directory(in, ec)) {  // every *.feature inside, sorted
            std::vector<std::string> found;
            for (const auto& e : std::filesystem::directory_iterator(in, ec))
                if (e.path().extension() == ".feature") found.push_back(e.path().string());
            std::sort(found.begin(), found.end());
            files.insert(files.end(), found.begin(), found.end());
        } else {
            files.push_back(in);
        }
    }
    Summary sum;
    for (const auto& file : files) {
        try {
            runFeature(parseFeature(file), o, sum);
        } catch (const std::exception& e) {
            std::cout << "error: " << e.what() << "\n";
            ++sum.scenariosFailed;
        }
    }
    std::cout << "\n" << sum.scenarios << " scenarios (" << sum.scenariosPassed << " passed, " << sum.scenariosFailed << " failed)\n"
              << sum.steps << " steps (" << sum.stepsPassed << " passed, " << sum.stepsFailed << " failed, " << sum.stepsSkipped
              << " skipped, " << sum.stepsUndefined << " undefined)\n";
    if (!sum.failures.empty()) {
        std::cout << "\nFailures:\n";
        for (const auto& f : sum.failures) std::cout << "  " << f << "\n";
    }
    if (sum.scenarios == 0) std::cout << "no scenarios selected\n";
    return sum.scenariosFailed == 0 && sum.scenarios > 0 ? 0 : 1;
}

}  // namespace bdd
