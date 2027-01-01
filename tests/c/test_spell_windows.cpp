// SpellWindows.cpp against a stand-in for the spelling checker of Windows, registered for this process
// only. So it also runs where there is none (Wine).
#include "simple_test_framework.h"
#include "SpellChecker.h"
#include "Unicode.h"
#include <windows.h>
#include <objbase.h>
#include <spellcheck.h>
#include <filesystem>

using namespace haba;

namespace {

int alive = 0;  // COM objects not released yet

template <class I>
struct Object : I {
    Object() { ++alive; }
    virtual ~Object() { --alive; }
    ULONG refs = 1;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG n = --refs; if (n == 0) delete this; return n; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id != __uuidof(I) && id != IID_IUnknown) { *out = nullptr; return E_NOINTERFACE; }
        *out = this;
        AddRef();
        return S_OK;
    }
};

struct Strings : Object<IEnumString> {
    std::vector<std::wstring> items;
    size_t at = 0;
    explicit Strings(std::vector<std::wstring> v) : items(std::move(v)) {}
    HRESULT STDMETHODCALLTYPE Next(ULONG n, LPOLESTR* out, ULONG* got) override {
        ULONG i = 0;
        for (; i < n && at < items.size(); ++i, ++at) {
            out[i] = static_cast<LPOLESTR>(CoTaskMemAlloc((items[at].size() + 1) * sizeof(wchar_t)));
            lstrcpyW(out[i], items[at].c_str());
        }
        if (got) *got = i;
        return i == n ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Reset() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Clone(IEnumString**) override { return E_NOTIMPL; }
};

struct Error : Object<ISpellingError> {
    HRESULT STDMETHODCALLTYPE get_StartIndex(ULONG* v) override { *v = 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_Length(ULONG* v) override { *v = 1; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_CorrectiveAction(CORRECTIVE_ACTION* v) override { *v = CORRECTIVE_ACTION_GET_SUGGESTIONS; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_Replacement(LPWSTR*) override { return E_NOTIMPL; }
};

struct Errors : Object<IEnumSpellingError> {
    bool wrong;
    explicit Errors(bool w) : wrong(w) {}
    HRESULT STDMETHODCALLTYPE Next(ISpellingError** e) override {
        *e = nullptr;
        if (!wrong) return S_FALSE;
        wrong = false;
        *e = new Error();
        return S_OK;
    }
};

struct Checker : Object<ISpellChecker> {
    static bool known(const std::wstring& w) { return w == L"page" || w == L"graph" || w == L"na\x00EFve" || w == L"don't"; }
    HRESULT STDMETHODCALLTYPE get_LanguageTag(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Check(LPCWSTR text, IEnumSpellingError** v) override { *v = new Errors(!known(text)); return S_OK; }
    HRESULT STDMETHODCALLTYPE Suggest(LPCWSTR word, IEnumString** v) override {
        if (known(word)) { *v = new Strings({word}); return S_FALSE; }
        *v = new Strings({L"graph", L"na\x00EFve", L"page"});
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Add(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Ignore(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE AutoCorrect(LPCWSTR, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetOptionValue(LPCWSTR, BYTE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_OptionIds(IEnumString**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Id(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_LocalizedName(LPWSTR*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE add_SpellCheckerChanged(ISpellCheckerChangedEventHandler*, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE remove_SpellCheckerChanged(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetOptionDescription(LPCWSTR, IOptionDescription**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ComprehensiveCheck(LPCWSTR, IEnumSpellingError**) override { return E_NOTIMPL; }
};

struct Factory : Object<ISpellCheckerFactory> {
    HRESULT STDMETHODCALLTYPE get_SupportedLanguages(IEnumString** v) override { *v = new Strings({L"fr-FR", L"en-GB", L"en-US"}); return S_OK; }
    HRESULT STDMETHODCALLTYPE IsSupported(LPCWSTR, BOOL*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateSpellChecker(LPCWSTR tag, ISpellChecker** v) override {
        *v = nullptr;
        if (std::wstring(tag) != L"en-US") return E_INVALIDARG;
        *v = new Checker();
        return S_OK;
    }
};

struct ClassFactory : Object<IClassFactory> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown*, REFIID id, void** out) override {
        auto* f = new Factory();
        HRESULT hr = f->QueryInterface(id, out);
        f->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};

bool SpellWindows_UsesTheSystemsChecker() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto* classFactory = new ClassFactory();
    DWORD cookie = 0;
    ASSERT_TRUE(SUCCEEDED(CoRegisterClassObject(__uuidof(SpellCheckerFactory), classFactory, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie)));
    int before = alive;
    {
        auto names = SpellChecker::dictionaries();
        ASSERT_EQ(size_t(3), names.size());
        ASSERT_EQ(std::string("en_GB"), names[0]);
        ASSERT_EQ(std::string("fr_FR"), SpellChecker::dictionaryFor("fr", names));
        std::string words = (std::filesystem::temp_directory_path() / "haba-spell-windows.txt").u8string();
        std::filesystem::remove(std::filesystem::u8path(words));
        SpellChecker s(words);
        ASSERT_TRUE(!s.load("de_DE") && !s.active() && !s.problem().empty());
        ASSERT_TRUE(s.load("en_US") && s.active());
        std::string t = "page grahp na\xC3\xAFve don\xE2\x80\x99t";
        auto wrong = s.check(t);
        ASSERT_EQ(size_t(1), wrong.size());
        ASSERT_EQ(std::string("grahp"), t.substr(wrong[0].start, wrong[0].end - wrong[0].start));
        auto ideas = s.suggest("grahp", 2);
        ASSERT_TRUE(ideas.size() == 2 && ideas[0] == "graph" && ideas[1] == "na\xC3\xAFve");
        ASSERT_TRUE(s.suggest("page").empty());
    }
    ASSERT_EQ(before, alive);  // everything was released
    CoRevokeClassObject(cookie);
    classFactory->Release();
    CoUninitialize();
    return true;
}

struct Register {
    Register() { add_test_case("SpellWindows_UsesTheSystemsChecker", SpellWindows_UsesTheSystemsChecker); }
} reg;

}  // namespace
