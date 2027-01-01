// Tests for the connector to TissDB (src/c/app/tissdb). Those with a real server are skipped when none is
// installed ($QUANTA_HABA_TISSDB, ~/.quanta_haba/tissdb or the PATH).
#include "simple_test_framework.h"
#include "TissDbConnector.h"
#include <filesystem>
#include <iostream>
#include <random>

using namespace haba;
namespace fs = std::filesystem;

namespace {

auto quiet = [](const std::string&) {};

bool connectorFor(const fs::path& home, TissDbOptions& o) {
    const char* user = std::getenv("HOME");
    TissDbOptions found = TissDbOptions::fromEnvironment((fs::path(user ? user : ".") / ".quanta_haba").string(), "");
    o.executable = findTissDb(found);
    o.home = home.u8string();
    if (o.executable.empty()) std::cout << "(skipped: TissDB is not installed) ";
    return !o.executable.empty();
}

struct TempHome {
    fs::path path;
    TempHome() {
        std::random_device rd;
        do path = fs::temp_directory_path() / ("haba-tissdb-test-" + std::to_string(rd())); while (!fs::create_directory(path));
    }
    ~TempHome() { std::error_code ec; fs::remove_all(path, ec); }
};

template <class F>
std::string errorOf(F f) {
    try { f(); } catch (const TissDbError& e) { return e.what(); }
    return "";
}

bool TissDbConnector_Values() {
    ASSERT_EQ(std::string("null"), TissDbValue().toJson());
    ASSERT_EQ(std::string("true"), TissDbValue(true).toJson());
    ASSERT_EQ(std::string("12"), TissDbValue(12).toJson());
    ASSERT_EQ(std::string("0.5"), TissDbValue(0.5).toJson());
    ASSERT_EQ(std::string("\"a\\n\\\"b\\\"\""), TissDbValue("a\n\"b\"").toJson());
    ASSERT_EQ(std::string("[1,2]"), TissDbValue(TissDbValue::Json{"[1,2]"}).toJson());
    TissDbDocument d{"x", {{"t", "text"}, {"n", 3}, {"b", false}}};
    ASSERT_TRUE(d.text("t") == "text" && d.number("n") == 3 && !d.boolean("b", true));
    ASSERT_TRUE(d.text("n", "other") == "other" && d.number("missing", 7) == 7 && !d.has("missing"));
    return true;
}

// Failures that need no server.
bool TissDbConnector_SaysWhatIsWrong() {
    TempHome home;
    TissDbOptions o;
    o.home = home.path.u8string();
    o.attachPort = 1;  // nobody answers there
    ASSERT_EQ(std::string("No TissDB answers on port 1."), errorOf([&] { TissDbConnector(o).connect(quiet); }));
    return true;
}

bool TissDbConnector_RefusesUnusableNames() {
    TempHome home;
    TissDbOptions o;
    if (!connectorFor(home.path, o)) return true;
    TissDbConnector db(o);
    db.connect(quiet);
    db.createDatabase("notes");
    db.createCollection("notes", "pages");
    db.put("notes", "pages", TissDbDocument{"a", {{"text", "b"}}});
    for (const char* name : {"", "two words", "x\"; DROP", "a-b", "1st"})
        ASSERT_TRUE(errorOf([&] { db.insert("notes", "pages", {TissDbDocument{"b", {{name, "x"}}}}); }).find("not a usable name") != std::string::npos);
    ASSERT_TRUE(!db.get("notes", "pages", "b") && db.get("notes", "pages", "a")->text("text") == "b");
    return true;
}

bool TissDbConnector_StoresAndQueriesDocuments() {
    TempHome home;
    TissDbOptions o;
    if (!connectorFor(home.path, o)) return true;
    TissDbConnector db(o);
    db.connect(quiet);
    ASSERT_TRUE(db.databases().empty());
    db.createDatabase("notes");
    db.createCollection("notes", "items");
    db.createCollection("notes", "items");  // there already: fine
    ASSERT_EQ(size_t(1), db.databases().size());

    std::string odd = std::string("O'Neill \"x\" \\ ? % \t\r\n\x01 \xE6\x97\xA5 \xFF", 25) + std::string(1, '\0') + "end";
    db.put("notes", "items", {"n1", {{"text", odd}, {"done", false}, {"count", 12.5}, {"none", TissDbValue()}, {"list", TissDbValue::Json{"[1,{\"a\":\"b\"}]"}}}});
    auto d = db.get("notes", "items", "n1");
    ASSERT_TRUE(d && d->id == "n1");
    ASSERT_TRUE(d->text("text") == odd);
    ASSERT_TRUE(!d->boolean("done", true) && d->number("count") == 12.5 && d->fields.at("none").isNull());
    ASSERT_EQ(std::string("[1,{\"a\":\"b\"}]"), d->fields.at("list").toJson());
    db.put("notes", "items", {"n1", {{"text", "new"}}});  // replaced as a whole
    ASSERT_TRUE(db.get("notes", "items", "n1")->fields.size() == 1);

    std::vector<TissDbDocument> many;
    for (int i = 0; i < 100; ++i) many.push_back({"m" + std::to_string(100 + i), {{"text", "line one\nnumber " + std::to_string(i)}, {"n", i}}});
    db.insert("notes", "items", many);
    auto rows = db.query("notes", "SELECT _id, n FROM items WHERE n >= ? AND INSTR(text, ?) > 0", {90, "one\nnumber"});
    ASSERT_EQ(size_t(10), rows.size());
    ASSERT_TRUE(rows[0].id == "m190" && rows[0].number("n") == 90 && !rows[0].has("text"));

    ASSERT_TRUE(!db.get("notes", "items", "missing"));
    ASSERT_TRUE(db.erase("notes", "items", "n1") && !db.erase("notes", "items", "n1"));
    // Errors say what is wrong, and nothing is sent that TissDB would misunderstand.
    ASSERT_TRUE(errorOf([&] { db.insert("notes", "items", {many[0]}); }).find("already exists") != std::string::npos);
    ASSERT_TRUE(errorOf([&] { db.query("notes", "SELEKT"); }).find("400") != std::string::npos);
    ASSERT_TRUE(!errorOf([&] { db.put("nowhere", "items", {"a", {}}); }).empty());
    for (const char* bad : {"", "a/b", "a b", "_query", "..", "a?b", "\xC3\xBC"})
        ASSERT_TRUE(errorOf([&] { db.get("notes", "items", bad); }).find("not a usable name") != std::string::npos);
    ASSERT_TRUE(!errorOf([&] { db.insert("notes", "items", {{"q1", {{"x) --", 1}}}}); }).empty());
    ASSERT_TRUE(!errorOf([&] { db.insert("notes", "items", {{"q1", {{"a", 1}}}, {"q2", {{"b", 1}}}}); }).empty());
    ASSERT_EQ(size_t(100), db.query("notes", "SELECT _id FROM items").size());
    db.dropDatabase("notes");
    db.dropDatabase("notes");
    ASSERT_TRUE(db.databases().empty());
    return true;
}

bool TissDbConnector_SharesAndRestartsTheServer() {
    TempHome home;
    TissDbOptions o;
    if (!connectorFor(home.path, o)) return true;
    {
        TissDbConnector a(o);
        a.connect(quiet);
        a.createDatabase("d");
        a.createCollection("d", "c");
        {
            TissDbConnector b(o);  // another editor window
            b.connect(quiet);
            ASSERT_EQ(a.serverPid(), b.serverPid());
            b.put("d", "c", {"x", {{"v", "from b"}}});
        }
        ASSERT_EQ(std::string("from b"), a.get("d", "c", "x")->text("v"));  // still running for a
        os::ProcessId before = a.serverPid();
        os::terminate(before);
        ASSERT_TRUE(os::waitForExit(before, 5000));
        ASSERT_EQ(std::string("from b"), a.get("d", "c", "x")->text("v"));  // started again, nothing lost
        ASSERT_TRUE(a.serverPid() != before);
    }
    TissDbConnector c(o);
    ASSERT_TRUE(!fs::exists(home.path / "server.json"));  // stopped with the last one
    c.connect(quiet);
    ASSERT_EQ(std::string("from b"), c.get("d", "c", "x")->text("v"));
    TissDbOptions none = o;
    none.executable = (home.path / "no-such-file").string();
    none.home = (home.path / "other").u8string();
    ASSERT_TRUE(errorOf([&] { TissDbConnector(none).connect(quiet); }).find("no-such-file") != std::string::npos);
    return true;
}

struct Register {
    Register() {
        add_test_case("TissDbConnector_Values", TissDbConnector_Values);
        add_test_case("TissDbConnector_SaysWhatIsWrong", TissDbConnector_SaysWhatIsWrong);
        add_test_case("TissDbConnector_RefusesUnusableNames", TissDbConnector_RefusesUnusableNames);
        add_test_case("TissDbConnector_StoresAndQueriesDocuments", TissDbConnector_StoresAndQueriesDocuments);
        add_test_case("TissDbConnector_SharesAndRestartsTheServer", TissDbConnector_SharesAndRestartsTheServer);
    }
} reg;

}  // namespace
