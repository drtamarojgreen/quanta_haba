#include "TissDbConnector.h"
#include "I18n.h"
#include "Json.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace haba {

namespace fs = std::filesystem;

namespace {

const char* kToken = "static_test_token";  // TissDB's built-in administrator token
const int kFirstPort = 9886;

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}

json::Value parseReply(const std::string& body) {
    json::Value v;
    std::string err;
    if (!json::parse(body, v, &err)) throw TissDbError("TissDB: " + err);
    return v;
}

// TissDB takes the path of a request apart at every '/', decodes nothing and has commands of its own like _query.
const std::string& checked(const std::string& name) {
    bool ok = !name.empty() && name[0] != '_' && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") == std::string::npos &&
              name.find_first_not_of('.') != std::string::npos;
    if (!ok) throw TissDbError("TissDB: not a usable name: '" + name + "'");
    return name;
}

// Names that become part of a TissQL statement.
const std::string& checkedField(const std::string& name) {
    if (checked(name).find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos || (name[0] >= '0' && name[0] <= '9'))
        throw TissDbError("TissDB: not a usable name in a query: '" + name + "'");
    return name;
}

TissDbDocument toDocument(const json::Value& v) {
    TissDbDocument d;
    for (const auto& m : v.members) {
        const json::Value& f = m.second;
        if (m.first == "_id") { d.id = f.str; continue; }
        switch (f.type) {
            case json::Value::Null: d.fields[m.first] = TissDbValue(); break;
            case json::Value::Bool: d.fields[m.first] = TissDbValue(f.boolean); break;
            case json::Value::Number: d.fields[m.first] = TissDbValue(f.number); break;
            case json::Value::String: d.fields[m.first] = TissDbValue(f.str); break;
            default: d.fields[m.first] = TissDbValue(TissDbValue::Json{f.raw}); break;
        }
    }
    return d;
}

std::string join(const std::string& a, const std::string& b = std::string(), const std::string& c = std::string()) {
    std::string path = "/" + checked(a);
    if (!b.empty()) path += "/" + checked(b);
    if (!c.empty()) path += "/" + checked(c);
    return path;
}

}  // namespace

// ------------------------------------------------------------------ values
std::string TissDbValue::toJson() const {
    if (auto* s = std::get_if<std::string>(&v_)) return json::quote(*s);
    if (auto* b = std::get_if<bool>(&v_)) return *b ? "true" : "false";
    if (auto* j = std::get_if<Json>(&v_)) return j->text;
    if (auto* n = std::get_if<double>(&v_)) {
        char text[32];
        std::snprintf(text, sizeof text, "%.17g", *n);
        for (char* p = text; *p; ++p) if (*p == ',') *p = '.';  // some locales
        return text;
    }
    return "null";
}

std::string TissDbDocument::text(const std::string& field, const std::string& fallback) const {
    auto it = fields.find(field);
    return it != fields.end() && it->second.text() ? *it->second.text() : fallback;
}

double TissDbDocument::number(const std::string& field, double fallback) const {
    auto it = fields.find(field);
    return it != fields.end() && it->second.number() ? *it->second.number() : fallback;
}

bool TissDbDocument::boolean(const std::string& field, bool fallback) const {
    auto it = fields.find(field);
    return it != fields.end() && it->second.boolean() ? *it->second.boolean() : fallback;
}

// ------------------------------------------------------------------ requests
bool TissDbConnector::tryRequest(const std::string& method, const std::string& path, const std::string& body, Reply& out) const {
    os::LocalConnection c(port_);
    if (!c.ok()) return false;
    // The server expects all headers in its first read: send them together with the body.
    std::string msg = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer " + kToken +
                      "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    if (!c.send(msg)) return false;
    std::string in;
    size_t head = std::string::npos, want = 0;
    char buf[65536];
    for (;;) {
        int n = c.receive(buf, sizeof buf);
        if (n <= 0) break;
        in.append(buf, static_cast<size_t>(n));
        if (head == std::string::npos && (head = in.find("\r\n\r\n")) != std::string::npos) {
            size_t cl = in.find("Content-Length:");
            want = head + 4 + (cl < head ? std::strtoul(in.c_str() + cl + 15, nullptr, 10) : 0);
            in.reserve(want);
        }
        if (head != std::string::npos && in.size() >= want) break;
    }
    if (head == std::string::npos || in.size() < want || in.compare(0, 5, "HTTP/") != 0) return false;  // cut off
    out.status = std::atoi(in.c_str() + in.find(' ') + 1);
    out.body = in.substr(head + 4);
    return true;
}

bool TissDbConnector::healthy() const {
    Reply r;
    return port_ > 0 && tryRequest("GET", "/_health", "", r) && r.status == 200 && tryRequest("GET", "/_databases", "", r) &&
           r.status == 200;
}

TissDbConnector::Reply TissDbConnector::request(const std::string& method, const std::string& path, const std::string& body, int accepted) {
    std::lock_guard<std::mutex> lock(mutex_);
    Reply r;
    bool answered = tryRequest(method, path, body, r) || (!o_.attachPort && startServer() && tryRequest(method, path, body, r));
    if (!answered) throw TissDbError(tr("TissDB does not respond."));
    if ((r.status >= 400 && r.status != accepted) || r.status == 0) throw TissDbError("TissDB " + std::to_string(r.status) + ": " + r.body);
    return r;
}

std::vector<std::string> TissDbConnector::databases() {
    std::vector<std::string> out;
    for (const auto& v : parseReply(request("GET", "/_databases").body).items) out.push_back(v.str);
    return out;
}

void TissDbConnector::createDatabase(const std::string& db) { request("PUT", join(db)); }
void TissDbConnector::dropDatabase(const std::string& db) { request("DELETE", join(db), "", 404); }
void TissDbConnector::createCollection(const std::string& db, const std::string& collection) { request("PUT", join(db, checked(collection))); }

void TissDbConnector::insert(const std::string& db, const std::string& collection, const std::vector<TissDbDocument>& documents) {
    if (documents.empty()) return;
    // One statement for all of them: much faster than one request each.
    std::string sql = "INSERT INTO " + checkedField(collection) + " (_id", row = "(?", parameters;
    for (const auto& f : documents[0].fields) {
        sql += ", " + checkedField(f.first);
        row += ",?";
    }
    sql += ") VALUES ";
    row += ")";
    for (const auto& d : documents) {
        if (!parameters.empty()) { sql += ','; parameters += ','; }
        sql += row;
        parameters += json::quote(checked(d.id));
        auto same = [](const auto& a, const auto& b) { return a.first == b.first; };
        if (!std::equal(d.fields.begin(), d.fields.end(), documents[0].fields.begin(), documents[0].fields.end(), same))
            throw TissDbError("TissDB: documents inserted together need the same fields");
        for (const auto& f : d.fields) parameters += "," + f.second.toJson();
    }
    request("POST", join(db) + "/_query", "{\"query\":" + json::quote(sql) + ",\"params\":[" + parameters + "]}");
}

void TissDbConnector::put(const std::string& db, const std::string& collection, const TissDbDocument& d) {
    std::string body;
    for (const auto& f : d.fields) body += (body.empty() ? "{" : ",") + json::quote(f.first) + ":" + f.second.toJson();
    request("PUT", join(db, checked(collection), checked(d.id)), body.empty() ? "{}" : body + "}");
}

std::optional<TissDbDocument> TissDbConnector::get(const std::string& db, const std::string& collection, const std::string& id) {
    Reply r = request("GET", join(db, checked(collection), checked(id)), "", 404);
    if (r.status == 404) return std::nullopt;
    return toDocument(parseReply(r.body));
}

bool TissDbConnector::erase(const std::string& db, const std::string& collection, const std::string& id) {
    return request("DELETE", join(db, checked(collection), checked(id)), "", 404).status != 404;
}

std::vector<TissDbDocument> TissDbConnector::query(const std::string& db, const std::string& tissql, const std::vector<TissDbValue>& parameters) {
    std::string list;
    for (const auto& p : parameters) list += (list.empty() ? "" : ",") + p.toJson();
    json::Value v = parseReply(request("POST", join(db) + "/_query", "{\"query\":" + json::quote(tissql) + ",\"params\":[" + list + "]}").body);
    std::vector<TissDbDocument> out;
    out.reserve(v.items.size());
    for (const auto& d : v.items) out.push_back(toDocument(d));
    return out;
}

// ------------------------------------------------------------------ finding and installing
TissDbOptions TissDbOptions::fromEnvironment(const std::string& configDir, const std::string& exeDir) {
    TissDbOptions o;
    o.home = (fs::u8path(configDir) / "tissdb").u8string();
    o.exeDir = exeDir;
    o.executable = env("QUANTA_HABA_TISSDB");
    o.checkout = env("QUANTA_TISSU_DIR");
    if (!env("QUANTA_HABA_TISSDB_REPO").empty()) o.repository = env("QUANTA_HABA_TISSDB_REPO");
    o.attachPort = std::atoi(env("QUANTA_HABA_TISSDB_PORT").c_str());
    return o;
}

namespace {
fs::path installed(const TissDbOptions& o) { return fs::u8path(o.home) / "bin" / os::executableName("tissdb"); }
}  // namespace

std::string findTissDb(const TissDbOptions& o) {
    if (!o.executable.empty()) return os::isExecutable(o.executable) ? o.executable : "";
    std::vector<std::string> places = {installed(o).u8string()};
    if (!o.exeDir.empty()) places.push_back((fs::u8path(o.exeDir) / os::executableName("tissdb")).u8string());
    for (const auto& dir : os::searchPath()) places.push_back((fs::u8path(dir) / os::executableName("tissdb")).u8string());
    for (const auto& p : places) if (os::isExecutable(p)) return p;
    return "";
}

namespace {
bool isCheckout(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p / "tissdb" / "Makefile", ec) && fs::exists(p / "tissdb" / "main.cpp", ec);
}

// The first checkout named quanta_tissu* in a folder.
std::string checkoutIn(const fs::path& dir) {
    std::error_code ec;
    std::vector<fs::path> found;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().u8string().rfind("quanta_tissu", 0) == 0 && isCheckout(it->path())) found.push_back(it->path());
    return found.empty() ? "" : std::min_element(found.begin(), found.end())->u8string();
}
}  // namespace

std::string findTissDbCheckout(const TissDbOptions& o) {
    std::error_code ec;
    if (!o.checkout.empty()) return isCheckout(fs::u8path(o.checkout)) ? o.checkout : "";
    // Next to the editor's own checkout.
    fs::path dir = fs::absolute(fs::u8path(o.exeDir), ec).lexically_normal();
    for (int depth = 0; depth < 6 && !o.exeDir.empty() && dir.has_relative_path(); ++depth, dir = dir.parent_path()) {
        std::string found = checkoutIn(dir);
        if (!found.empty()) return found;
    }
    return "";
}

std::string suggestTissDbFolder(const TissDbOptions& o) {
    std::string found = findTissDbCheckout(o);
    if (!found.empty() || !o.checkout.empty()) return found;
    fs::path home = fs::u8path(o.home).parent_path().parent_path();  // of ~/.quanta_haba/tissdb
    for (const char* name : {"", "Uploads", "Downloads", "Documents", "Desktop"}) {
        found = checkoutIn(*name ? home / name : home);
        if (!found.empty()) return found;
    }
    return "";
}

TissDbConnector::TissDbConnector(TissDbOptions options) : o_(std::move(options)) {}

void TissDbConnector::cancel() {
    cancelled_ = true;
    os::cancelCommand(child_);
}

int TissDbConnector::run(const std::vector<std::string>& argv, const std::string& cwd, const Log& log) {
    if (cancelled_) throw TissDbError(tr("Cancelled."));
    int code = os::runCommand(argv, cwd, log, child_);
    if (cancelled_) throw TissDbError(tr("Cancelled."));
    return code;
}

namespace {
// The list of source files in TissDB's Makefile: SRCS = a.cpp \ b.cpp ...
std::vector<std::string> makefileSources(const fs::path& makefile) {
    std::ifstream f(makefile);
    std::vector<std::string> out;
    bool inside = false;
    for (std::string line; std::getline(f, line);) {
        if (!inside && line.rfind("SRCS =", 0) != 0) continue;
        if (!inside) line.erase(0, 6);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        inside = !line.empty() && line.back() == '\\';
        if (inside) line.pop_back();
        std::stringstream words(line);
        for (std::string w; words >> w;) out.push_back(w);
        if (!inside) break;
    }
    return out;
}
}  // namespace

bool TissDbConnector::available() const { return o_.attachPort || !o_.executable.empty() || !findTissDb(o_).empty(); }

void TissDbConnector::install(const Log& log) {
    std::string checkout = findTissDbCheckout(o_);
    if (checkout.empty() && !o_.checkout.empty()) throw TissDbError(format(tr("No TissDB sources in {path}."), {{"path", o_.checkout}}));
    if (checkout.empty()) installFromRepository(log);
    else build(checkout, log);
}

void TissDbConnector::installFromFolder(const std::string& folder, const Log& log) {
    fs::path dir = fs::u8path(folder);
    if (!dir.has_filename()) dir = dir.parent_path();  // ends with a slash
    fs::path exe = dir / os::executableName("tissdb");
    std::error_code ec;
    if (isCheckout(dir)) build(folder, log);
    else if (fs::equivalent(dir, dir.parent_path() / "tissdb", ec) && isCheckout(dir.parent_path())) build(dir.parent_path().u8string(), log);  // its tissdb folder
    else if (os::isExecutable(exe.u8string())) place(exe.u8string(), log);
    else throw TissDbError(format(tr("No TissDB sources in {path}."), {{"path", folder}}));
}

void TissDbConnector::installFromRepository(const Log& log) {
    std::error_code ec;
    fs::path source = fs::u8path(o_.home) / "src", part = fs::u8path(o_.home) / "src.new";
    fs::create_directories(fs::u8path(o_.home), ec);
    log(format(tr("Downloading TissDB from {url}..."), {{"url", o_.repository}}));
    fs::remove_all(part, ec);
    // Without asking for a password: the repository is public.
    std::vector<std::string> clone = {"git", "-c", "core.autocrlf=false", "clone", "--depth", "1", o_.repository, part.u8string()};
#if !defined(_WIN32)
    clone.insert(clone.begin(), {"env", "GIT_TERMINAL_PROMPT=0"});  // os::runCommand() sets it on Windows
#endif
    struct Cleanup { fs::path dir; ~Cleanup() { std::error_code e; fs::remove_all(dir, e); } } cleanup{part};
    int code = run(clone, o_.home, log);
    if (code == 127) throw TissDbError(tr("Git is needed to download TissDB, but was not found."));
    if (code != 0 || !isCheckout(part)) throw TissDbError(format(tr("Could not download TissDB from {url}."), {{"url", o_.repository}}));
    fs::remove_all(source, ec);
    fs::rename(part, source, ec);
    if (ec) throw TissDbError(source.u8string() + ": " + ec.message());
    build(source.u8string(), log);
}

void TissDbConnector::build(const std::string& checkout, const Log& log) {
    std::error_code ec;
    log(format(tr("Building TissDB from {path} (this takes a minute or two)..."), {{"path", checkout}}));
    // Built outside the checkout, which is not touched, and in a folder without spaces (its Makefile does not quote paths).
    std::string tmp = os::makeTemporaryFolder();
    if (tmp.empty()) throw TissDbError(tr("TissDB could not be built."));
    struct Cleanup { std::string dir; ~Cleanup() { std::error_code e; fs::remove_all(fs::u8path(dir), e); } } cleanup{tmp};
    fs::path source = fs::u8path(checkout) / "tissdb";
    fs::path built = fs::u8path(tmp) / os::executableName("tissdb");
    std::vector<std::string> flags = {"-std=c++17", "-O2", "-I.", "-I../quanta_tissu/tisslm/program", "-I.."};  // its own have no optimization
    int code;
#if defined(_WIN32)
    std::vector<std::string> command = {"g++"};
    command.insert(command.end(), flags.begin(), flags.end());
    for (const auto& f : makefileSources(source / "Makefile")) command.push_back(f);
    for (const char* last : {"-static", "-lws2_32", "-o"}) command.push_back(last);
    command.push_back(built.u8string());
    code = run(command, source.u8string(), log);
    if (code == 127) throw TissDbError(tr("TissDB is not installed, and building it needs g++ (MinGW-w64), which was not found."));
#else
    std::string all;
    for (const auto& f : flags) all += (all.empty() ? "CXXFLAGS=" : " ") + f;
#if defined(__APPLE__)
    const char* ld = "LDFLAGS=-lpthread";
#else
    const char* ld = "LDFLAGS=-latomic -lpthread";
#endif
    code = run({"make", "BUILD_DIR=" + tmp, all, ld}, source.u8string(), log);
    if (code == 127) throw TissDbError(tr("Building TissDB needs make and g++, but make was not found."));
#endif
    if (code != 0 || !os::isExecutable(built.u8string())) throw TissDbError(tr("TissDB could not be built."));
    place(built.u8string(), log);
}

void TissDbConnector::place(const std::string& executable, const Log& log) {
    std::error_code ec;
    fs::path bin = installed(o_), part = bin;
    part += ".new";
    fs::create_directories(bin.parent_path(), ec);
    fs::copy_file(fs::u8path(executable), part, fs::copy_options::overwrite_existing, ec);
    if (!ec) fs::rename(part, bin, ec);
    if (ec) throw TissDbError(bin.u8string() + ": " + ec.message());
    log(format(tr("TissDB installed: {path}"), {{"path", bin.u8string()}}));
}

// ------------------------------------------------------------------ server
// home/server.json names the running server {pid, port}. home/start.lock serializes starting and stopping
// it; every editor holds home/users.lock shared, so the last one to leave can tell and stops the server.
bool TissDbConnector::startServer() {
    std::error_code ec;
    fs::path home = fs::u8path(o_.home);
    fs::create_directories(home / "data", ec);
    fs::create_directories(home / "run", ec);
    os::makePrivate(home.u8string());  // TissDB's fixed token protects nothing
    os::FileLock starting;
    if (!starting.lock((home / "start.lock").u8string(), true, true)) return false;
    if (!users_.held()) users_.lock((home / "users.lock").u8string(), false, true);

    std::ifstream f(home / "server.json");
    std::stringstream ss;
    ss << f.rdbuf();
    json::Value v;
    if (json::parse(ss.str(), v)) {
        const json::Value *pid = v.get("pid"), *port = v.get("port");
        if (pid && port && os::isRunning(static_cast<os::ProcessId>(pid->number))) {
            port_ = static_cast<int>(port->number);
            for (int i = 0; i < 3; ++i, sleepMs(50))
                if (healthy()) {
                    pid_ = static_cast<os::ProcessId>(pid->number);
                    return true;
                }
        }
    }
    f.close();

    std::string exe = findTissDb(o_);
    if (exe.empty()) return false;
    // TissDB would append every request to ./tissdb_audit.log. This server only serves this editor.
    os::preventLogFile((home / "run" / "tissdb_audit.log").u8string());
    exe = fs::absolute(fs::u8path(exe), ec).u8string();
    for (int port = kFirstPort; port < kFirstPort + 20; ++port) {
        if (!os::portIsFree(port)) continue;  // what listens there is not ours
        port_ = port;
        // The data folder is relative: TissDB on Windows cannot open every path.
        os::ProcessId pid = os::startDetached({exe, "--port", std::to_string(port), "--bind", "127.0.0.1", "--data-dir", "../data"},
                                              (home / "run").u8string());
        if (pid == 0) return false;
        // It reads its files before it listens.
        for (int i = 0; i < 6000; ++i, sleepMs(i < 100 ? 2 : 20)) {
            if (healthy()) {
                std::ofstream(home / "server.json", std::ios::trunc) << "{\"pid\": " << pid << ", \"port\": " << port << "}\n";
                pid_ = pid;
                return true;
            }
            if (!os::isRunning(pid)) { pid = 0; break; }
            if (cancelled_) break;
        }
        if (pid != 0) { os::terminate(pid); os::waitForExit(pid, 2500); return false; }
    }
    return false;
}

TissDbConnector::~TissDbConnector() {
    if (!users_.held()) return;
    fs::path home = fs::u8path(o_.home);
    os::FileLock stopping;
    stopping.lock((home / "start.lock").u8string(), true, true);
    if (users_.lock((home / "users.lock").u8string(), true, false) && pid_ > 0) {  // no other editor uses it
        os::terminate(pid_);
        os::waitForExit(pid_, 2500);
        std::error_code ec;
        fs::remove(home / "server.json", ec);
    }
}

void TissDbConnector::connect(const Log& log) {
    if (o_.attachPort) {
        port_ = o_.attachPort;
        if (!healthy())
            throw TissDbError(format(tr("No TissDB answers on port {port}."), {{"port", std::to_string(o_.attachPort)}}));
        return;
    }
    if (pid_ > 0 && healthy()) return;
    std::string exe = findTissDb(o_);
    if (exe.empty())
        throw TissDbError(o_.executable.empty() ? tr("TissDB is not installed.") : format(tr("TissDB was not found: {path}"), {{"path", o_.executable}}));
    log(tr("Starting TissDB..."));
    if (!startServer()) throw TissDbError(cancelled_ ? tr("Cancelled.") : tr("TissDB could not be started."));
}

std::string TissDbConnector::description() const { return "TissDB 127.0.0.1:" + std::to_string(port_.load()); }

// ------------------------------------------------------------------ installing in the background
TissDbInstallation::TissDbInstallation(TissDbOptions options, const std::string& folder) : db_(std::move(options)) {
    thread_ = std::thread([this, folder] {
        auto log = [this](const std::string& line) {
            std::lock_guard<std::mutex> l(mutex_);
            lines_.push_back(line);
        };
        try {
            if (folder.empty()) db_.installFromRepository(log);
            else db_.installFromFolder(folder, log);
        } catch (const std::exception& e) {
            error_ = e.what();
        }
        finished_ = true;
    });
}

TissDbInstallation::~TissDbInstallation() {
    db_.cancel();
    thread_.join();
}

std::vector<std::string> TissDbInstallation::newLines() {
    std::lock_guard<std::mutex> l(mutex_);
    std::vector<std::string> out;
    out.swap(lines_);
    return out;
}

}  // namespace haba
