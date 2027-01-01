// TissDbConnector.h - Haba's connection to TissDB, the database of the QuantaTissu project.
//
//     TissDbConnector db(TissDbOptions::fromEnvironment(configDirectory(), exeDirectory()));
//     if (!db.available()) db.installFromRepository(log);  // or installFromFolder()
//     db.connect(log);                                  // starts or joins TissDB
//     db.createDatabase("notes");
//     db.createCollection("notes", "items");
//     db.put("notes", "items", {"n1", {{"text", "Water the plants"}, {"done", false}}});
//     if (auto doc = db.get("notes", "items", "n1")) use(doc->text("text"));
//     for (auto& d : db.query("notes", "SELECT _id FROM items WHERE done = ?", {false})) ...
//
// It runs a private TissDB (own data folder, 127.0.0.1 only) shared by all running editors and stopped by
// the last one. If the server dies, the next call starts it again. Everything that goes wrong is thrown as
// TissDbError. The methods can be called from several threads; requests are sent one after the other.
#pragma once
#include "Os.h"
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace haba {

class TissDbError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A value of a document field. Text may hold any bytes. TissDB returns numbers with six digits only: keep
// larger ones as text. Lists and objects are passed through as JSON.
class TissDbValue {
public:
    struct Json { std::string text; };
    TissDbValue() = default;  // null
    TissDbValue(bool v) : v_(v) {}
    TissDbValue(int v) : v_(static_cast<double>(v)) {}
    TissDbValue(double v) : v_(v) {}
    TissDbValue(const char* v) : v_(std::string(v)) {}
    TissDbValue(std::string v) : v_(std::move(v)) {}
    TissDbValue(Json v) : v_(std::move(v)) {}
    const std::string* text() const { return std::get_if<std::string>(&v_); }
    const double* number() const { return std::get_if<double>(&v_); }
    const bool* boolean() const { return std::get_if<bool>(&v_); }
    bool isNull() const { return std::holds_alternative<std::monostate>(v_); }
    std::string toJson() const;
private:
    std::variant<std::monostate, bool, double, std::string, Json> v_;
};

struct TissDbDocument {
    std::string id;
    std::map<std::string, TissDbValue> fields;
    // The field, or the fallback if it is missing or of another type.
    std::string text(const std::string& field, const std::string& fallback = std::string()) const;
    double number(const std::string& field, double fallback = 0) const;
    bool boolean(const std::string& field, bool fallback = false) const;
    bool has(const std::string& field) const { return fields.count(field) != 0; }
};

struct TissDbOptions {
    std::string home;     // our TissDB folder, e.g. ~/.quanta_haba/tissdb (bin/, src/, data/)
    std::string exeDir;   // may contain TissDB; a QuantaTissu checkout next to an ancestor of this folder is used for building
    std::string repository = "https://github.com/drtamarojgreen/quanta_tissu";
    // $QUANTA_HABA_TISSDB (an executable), $QUANTA_TISSU_DIR (a checkout), $QUANTA_HABA_TISSDB_REPO and
    // $QUANTA_HABA_TISSDB_PORT (use a TissDB that is already running) override the defaults.
    static TissDbOptions fromEnvironment(const std::string& configDir, const std::string& exeDir);
    std::string executable;   // set: use exactly this one
    std::string checkout;
    int attachPort = 0;
};

std::string findTissDb(const TissDbOptions& o);          // executable path or ""
std::string findTissDbCheckout(const TissDbOptions& o);  // folder containing tissdb/Makefile or ""
// A folder to propose for installFromFolder(): a checkout next to the editor, or in the user's home folder,
// Uploads, Downloads, Documents or Desktop. "" if there is none.
std::string suggestTissDbFolder(const TissDbOptions& o);

class TissDbConnector {
public:
    using Log = std::function<void(const std::string&)>;
    explicit TissDbConnector(TissDbOptions options);
    ~TissDbConnector();
    TissDbConnector(const TissDbConnector&) = delete;
    TissDbConnector& operator=(const TissDbConnector&) = delete;

    // ---- connection
    bool available() const;                         // false: TissDB is not installed, connect() would fail
    void connect(const Log& log);
    void cancel();                                  // from another thread: makes connect() and installing give up
    void install(const Log& log);                   // from a checkout near the editor if there is one, else from the repository
    void installFromRepository(const Log& log);     // downloads and builds TissDB
    void installFromFolder(const std::string& folder, const Log& log);  // a checkout, or a folder with a built TissDB
    std::string description() const;                // "TissDB 127.0.0.1:9886"
    const TissDbOptions& options() const { return o_; }
    os::ProcessId serverPid() const { return pid_; }

    // ---- databases and collections
    std::vector<std::string> databases();
    void createDatabase(const std::string& db);
    void dropDatabase(const std::string& db);       // nothing happens if there is none
    void createCollection(const std::string& db, const std::string& collection);  // or if there is one already

    // ---- documents. Names and ids: letters, digits, '_', '-' and '.', not starting with '_'.
    void insert(const std::string& db, const std::string& collection, const std::vector<TissDbDocument>& documents);  // new ids only; fast
    void put(const std::string& db, const std::string& collection, const TissDbDocument& document);  // creates or replaces
    std::optional<TissDbDocument> get(const std::string& db, const std::string& collection, const std::string& id);
    bool erase(const std::string& db, const std::string& collection, const std::string& id);  // false: there was none
    // TissQL; every ? stands for the next parameter.
    std::vector<TissDbDocument> query(const std::string& db, const std::string& tissql, const std::vector<TissDbValue>& parameters = {});

private:
    struct Reply {
        int status = 0;
        std::string body;
    };
    bool tryRequest(const std::string& method, const std::string& path, const std::string& body, Reply& out) const;
    // Any status >= 400 is an error, except `accepted`.
    Reply request(const std::string& method, const std::string& path, const std::string& body = std::string(), int accepted = 0);
    bool healthy() const;  // answers /_health and accepts our token
    bool startServer();    // (re)starts or finds the shared server
    void build(const std::string& checkout, const Log& log);
    void place(const std::string& executable, const Log& log);
    int run(const std::vector<std::string>& argv, const std::string& cwd, const Log& log);

    TissDbOptions o_;
    std::atomic<int> port_{0};
    std::mutex mutex_;                     // one request at a time
    std::atomic<os::ProcessId> child_{0};  // running git or compiler
    std::atomic<bool> cancelled_{false};
    std::atomic<os::ProcessId> pid_{0};    // server (also when another editor started it)
    os::FileLock users_;                   // shared while this editor uses the server
};

// Installs TissDB on its own thread, for a dialog that looks at it from time to time.
class TissDbInstallation {
public:
    // `folder`: installFromFolder(); "": installFromRepository().
    TissDbInstallation(TissDbOptions options, const std::string& folder);
    ~TissDbInstallation();                          // cancels it
    void cancel() { db_.cancel(); }
    bool finished() const { return finished_; }
    std::vector<std::string> newLines();            // of its output, since the last call
    std::string error() const { return error_; }    // once finished; "": installed
private:
    TissDbConnector db_;
    std::mutex mutex_;
    std::vector<std::string> lines_;
    std::string error_;
    std::atomic<bool> finished_{false};
    std::thread thread_;
};

}  // namespace haba
