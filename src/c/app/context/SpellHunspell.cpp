// SpellHunspell.cpp - SpellEngine with Hunspell, the checker and dictionaries LibreOffice, Firefox and
// macOS use. The library is loaded at run time.
#include "SpellEngine.h"
#include "I18n.h"
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <iconv.h>
#include <set>
#include <sstream>

namespace haba {

namespace fs = std::filesystem;

namespace {

struct Library {  // Hunspell's C interface
    void* (*create)(const char* aff, const char* dic) = nullptr;
    void (*destroy)(void*) = nullptr;
    int (*spell)(void*, const char*) = nullptr;
    char* (*encoding)(void*) = nullptr;
    int (*suggest)(void*, char***, const char*) = nullptr;
    void (*freeList)(void*, char***, int) = nullptr;
    bool ok = false;
};

const Library& library() {
    static const Library lib = [] {
        Library l;
        void* so = nullptr;
        for (const char* name : {"libhunspell-1.7.so.0", "libhunspell-1.7.so", "libhunspell-1.6.so.0", "libhunspell.so",
                                 "libhunspell-1.7.0.dylib", "/opt/homebrew/lib/libhunspell-1.7.0.dylib", "/usr/local/lib/libhunspell-1.7.0.dylib",
                                 "/opt/homebrew/lib/libhunspell-1.7.dylib", "/usr/local/lib/libhunspell-1.7.dylib"})
            if ((so = ::dlopen(name, RTLD_LAZY | RTLD_LOCAL))) break;
        if (!so) return l;
        auto get = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::decay_t<decltype(fn)>>(::dlsym(so, name));
            return fn != nullptr;
        };
        l.ok = get(l.create, "Hunspell_create") && get(l.destroy, "Hunspell_destroy") && get(l.spell, "Hunspell_spell") &&
               get(l.encoding, "Hunspell_get_dic_encoding") && get(l.suggest, "Hunspell_suggest") && get(l.freeList, "Hunspell_free_list");
        return l;
    }();
    return lib;
}

std::vector<std::string> dictionaryFolders() {
    std::vector<std::string> out;
    if (const char* p = std::getenv("DICPATH")) {
        std::stringstream ss(p);
        for (std::string d; std::getline(ss, d, ':');) if (!d.empty()) out.push_back(d);
    }
    std::string home = std::getenv("HOME") ? std::getenv("HOME") : "";
    if (!home.empty()) for (const char* d : {"/.local/share/hunspell", "/.hunspell", "/Library/Spelling"}) out.push_back(home + d);
    for (const char* d : {"/usr/share/hunspell", "/usr/local/share/hunspell", "/opt/homebrew/share/hunspell", "/usr/share/myspell",
                          "/usr/share/myspell/dicts", "/Library/Spelling"})
        out.push_back(d);
    return out;
}

std::string findDictionary(const std::string& name) {  // path without extension
    std::error_code ec;
    for (const auto& d : dictionaryFolders()) {
        fs::path p = fs::u8path(d) / name;
        if (fs::exists(p.u8string() + ".aff", ec) && fs::exists(p.u8string() + ".dic", ec)) return p.u8string();
    }
    return "";
}

class HunspellEngine : public SpellEngine {
public:
    explicit HunspellEngine(void* handle) : handle_(handle) {
        const char* enc = library().encoding(handle_);
        encoding_ = enc ? enc : "";
        if (encoding_.rfind("ISO8859", 0) == 0) encoding_ = "ISO-8859" + encoding_.substr(7);
        if (encoding_.rfind("microsoft-", 0) == 0) encoding_ = encoding_.substr(10);
        if (encoding_ == "UTF-8" || encoding_ == "utf-8") encoding_.clear();
    }
    ~HunspellEngine() override { library().destroy(handle_); }

    bool correct(const std::string& word) override {
        std::string w = encode(word, true);
        return !w.empty() && library().spell(handle_, w.c_str()) != 0;
    }

    std::vector<std::string> suggest(const std::string& word, size_t max) override {
        std::vector<std::string> out;
        std::string w = encode(word, true);
        if (w.empty()) return out;
        char** list = nullptr;
        int n = library().suggest(handle_, &list, w.c_str());
        for (int i = 0; i < n && out.size() < max; ++i) out.push_back(encode(list[i], false));
        if (n > 0) library().freeList(handle_, &list, n);
        return out;
    }

private:
    // "" when a character does not exist in the other encoding.
    std::string encode(const std::string& in, bool toDictionary) const {
        if (encoding_.empty()) return in;
        iconv_t cd = toDictionary ? ::iconv_open(encoding_.c_str(), "UTF-8") : ::iconv_open("UTF-8", encoding_.c_str());
        if (cd == reinterpret_cast<iconv_t>(-1)) return in;
        std::string out(in.size() * 4 + 8, '\0');
        char *src = const_cast<char*>(in.data()), *dst = &out[0];
        size_t left = in.size(), room = out.size();
        size_t r = ::iconv(cd, &src, &left, &dst, &room);
        ::iconv_close(cd);
        if (r == static_cast<size_t>(-1)) return "";
        out.resize(out.size() - room);
        return out;
    }

    void* handle_;
    std::string encoding_;
};

}  // namespace

std::vector<std::string> spellDictionaries() {
    std::set<std::string> names;
    std::error_code ec;
    for (const auto& d : dictionaryFolders())
        for (fs::directory_iterator it(fs::u8path(d), ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path& p = it->path();
            std::string name = p.stem().u8string();
            if (p.extension() == ".dic" && name.rfind("hyph_", 0) != 0 && fs::exists(fs::path(p).replace_extension(".aff"), ec)) names.insert(name);
        }
    return std::vector<std::string>(names.begin(), names.end());
}

std::unique_ptr<SpellEngine> openSpellEngine(const std::string& dictionary, std::string& problem) {
    if (!library().ok) { problem = tr("Spell checking needs the Hunspell library (package libhunspell or hunspell)."); return nullptr; }
    std::string path = findDictionary(dictionary);
    void* handle = path.empty() ? nullptr : library().create((path + ".aff").c_str(), (path + ".dic").c_str());
    if (handle) return std::make_unique<HunspellEngine>(handle);
    problem = format(tr("The {name} dictionary is not installed."), {{"name", dictionary}});
    return nullptr;
}

std::string systemLocale() {
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* v = std::getenv(name);
        if (v && *v) return std::string(v).substr(0, std::string(v).find_first_of(".@"));
    }
    return "";
}

}  // namespace haba
