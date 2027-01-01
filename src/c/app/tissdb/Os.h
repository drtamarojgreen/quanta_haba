// Os.h - what the context editor needs from the operating system: locks, processes, atomic file
// replacement, connections to this machine. OsPosix.cpp: Linux, BSD, macOS; OsWindows.cpp: Windows.
// Paths and arguments are UTF-8.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace haba {
namespace os {

// A lock on a file, given up when the object or the process goes away.
class FileLock {
public:
    FileLock() = default;
    ~FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    FileLock(FileLock&& o) noexcept : handle_(o.handle_) { o.handle_ = -1; }
    // Opens (creates) the file if needed, and replaces a lock already held. False: not available.
    bool lock(const std::string& path, bool exclusive, bool wait);
    bool held() const { return handle_ != -1; }
private:
    intptr_t handle_ = -1;
};

using ProcessId = long;

// Runs a program in the background, without a window or any of our files. 0: failed.
ProcessId startDetached(const std::vector<std::string>& argv, const std::string& cwd);
bool isRunning(ProcessId pid);      // and belongs to this user
void terminate(ProcessId pid);
bool waitForExit(ProcessId pid, int milliseconds);

// Runs a program and passes its output to `line`. Returns its exit code, 127 when there is no such
// program. `running` holds its id meanwhile, for cancelCommand() from another thread.
int runCommand(const std::vector<std::string>& argv, const std::string& cwd, const std::function<void(const std::string&)>& line,
               std::atomic<ProcessId>& running);
void cancelCommand(ProcessId pid);  // with everything it started

bool isExecutable(const std::string& path);
std::string executableName(const std::string& name);  // "tissdb" -> "tissdb.exe"
std::vector<std::string> searchPath();                // absolute folders of $PATH
std::string makeTemporaryFolder();                    // in a path without spaces if possible; "": failed
void makePrivate(const std::string& folder);          // for this user only, where that is not the default
void preventLogFile(const std::string& path);         // makes writes to this file go nowhere

// Size and modification time as text. False: no such file.
bool fileStamp(const std::string& path, std::string& size, std::string& time);

// Writes a new version of a file next to it and puts it in its place at the end. Errors are thrown as
// std::runtime_error; until commit() the old file is untouched, without it the new one is removed.
class AtomicFile {
public:
    explicit AtomicFile(const std::string& target);
    ~AtomicFile();
    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;
    void write(const std::string& data);
    void commit();  // returns once the data is on the disk
private:
    [[noreturn]] void fail();
    std::string target_, temporary_;
    intptr_t file_ = -1;
};

// A TCP connection to 127.0.0.1.
class LocalConnection {
public:
    explicit LocalConnection(int port);
    ~LocalConnection();
    LocalConnection(const LocalConnection&) = delete;
    LocalConnection& operator=(const LocalConnection&) = delete;
    bool ok() const { return socket_ != -1; }
    bool send(const std::string& data);
    int receive(char* buffer, int size);  // <= 0: closed or failed
private:
    intptr_t socket_ = -1;
};
bool portIsFree(int port);

}  // namespace os
}  // namespace haba
