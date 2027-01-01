// SpellWindows.cpp - SpellEngine with the spelling checker of Windows (8 and later). It knows the
// languages installed in Windows' settings. COM must be initialized in the calling thread.
#include "SpellEngine.h"
#include "I18n.h"
#include "Unicode.h"
#include <windows.h>
#include <objbase.h>
#include <spellcheck.h>
#include <algorithm>

namespace haba {

namespace {

template <class T>
class ComPtr {
public:
    ~ComPtr() { if (p_) p_->Release(); }
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    T** out() { return &p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
private:
    T* p_ = nullptr;
};

bool createFactory(ComPtr<ISpellCheckerFactory>& f) {
    return SUCCEEDED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER, __uuidof(ISpellCheckerFactory),
                                      reinterpret_cast<void**>(f.out())));
}

std::vector<std::string> strings(IEnumString* e, size_t max = size_t(-1)) {
    std::vector<std::string> out;
    LPOLESTR s = nullptr;
    while (out.size() < max && e->Next(1, &s, nullptr) == S_OK) {
        out.push_back(narrow(s));
        CoTaskMemFree(s);
    }
    return out;
}

class WindowsEngine : public SpellEngine {
public:
    ComPtr<ISpellChecker> checker;
    bool correct(const std::string& word) override {
        ComPtr<IEnumSpellingError> errors;
        if (FAILED(checker->Check(widen(word).c_str(), errors.out())) || !errors) return true;
        ComPtr<ISpellingError> first;
        return errors->Next(first.out()) != S_OK;
    }
    std::vector<std::string> suggest(const std::string& word, size_t max) override {
        ComPtr<IEnumString> list;
        if (checker->Suggest(widen(word).c_str(), list.out()) != S_OK || !list) return {};
        return strings(list.operator->(), max);
    }
};

}  // namespace

std::vector<std::string> spellDictionaries() {
    ComPtr<ISpellCheckerFactory> f;
    ComPtr<IEnumString> list;
    if (!createFactory(f) || FAILED(f->get_SupportedLanguages(list.out())) || !list) return {};
    std::vector<std::string> out = strings(list.operator->());
    for (auto& n : out) std::replace(n.begin(), n.end(), '-', '_');
    std::sort(out.begin(), out.end());
    return out;
}

std::unique_ptr<SpellEngine> openSpellEngine(const std::string& dictionary, std::string& problem) {
    ComPtr<ISpellCheckerFactory> f;
    if (!createFactory(f)) { problem = tr("Spell checking needs Windows 8 or later."); return nullptr; }
    std::string tag = dictionary;
    std::replace(tag.begin(), tag.end(), '_', '-');
    auto engine = std::make_unique<WindowsEngine>();
    if (SUCCEEDED(f->CreateSpellChecker(widen(tag).c_str(), engine->checker.out())) && engine->checker) return engine;
    problem = format(tr("The {name} dictionary is not installed."), {{"name", dictionary}});
    return nullptr;
}

std::string systemLocale() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {0};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) == 0) return "";
    std::string out = narrow(name);
    std::replace(out.begin(), out.end(), '-', '_');
    return out;
}

}  // namespace haba
