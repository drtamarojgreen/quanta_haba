// OsPosix.cpp - Os.h for Linux, BSD and macOS.
#include "Os.h"
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <netinet/in.h>
#include <sstream>
#include <stdexcept>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace haba {
namespace os {

namespace fs = std::filesystem;

// ------------------------------------------------------------------ locks
FileLock::~FileLock() { if (handle_ != -1) ::close(static_cast<int>(handle_)); }

bool FileLock::lock(const std::string& path, bool exclusive, bool wait) {
    // Close-on-exec, so git, make and the server never inherit our locks.
    int fd = handle_ != -1 ? static_cast<int>(handle_) : ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    if (::flock(fd, (exclusive ? LOCK_EX : LOCK_SH) | (wait ? 0 : LOCK_NB)) == 0) { handle_ = fd; return true; }
    if (handle_ == -1) ::close(fd);
    return false;
}

// ------------------------------------------------------------------ processes
ProcessId startDetached(const std::vector<std::string>& argv, const std::string& cwd) {
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    pid_t pid = ::fork();
    if (pid != 0) return pid > 0 ? pid : 0;
    ::setsid();
    ::umask(0077);
    int null = ::open("/dev/null", O_RDWR);
    for (int i = 0; i < 3; ++i) ::dup2(null, i);
    if (::chdir(cwd.c_str()) != 0) ::_exit(126);
    ::execv(args[0], args.data());
    ::_exit(127);
}

// Our own child stays a zombie until it is waited for.
bool isRunning(ProcessId pid) {
    if (pid <= 1 || ::waitpid(static_cast<pid_t>(pid), nullptr, WNOHANG) == pid) return false;
    return ::kill(static_cast<pid_t>(pid), 0) == 0;  // also fails when it belongs to somebody else
}

void terminate(ProcessId pid) { if (pid > 1) ::kill(static_cast<pid_t>(pid), SIGTERM); }

bool waitForExit(ProcessId pid, int ms) {
    for (int waited = 0;; waited += 10) {
        if (!isRunning(pid)) return true;
        if (waited >= ms) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

int runCommand(const std::vector<std::string>& argv, const std::string& cwd, const std::function<void(const std::string&)>& line,
               std::atomic<ProcessId>& running) {
    int fds[2];
    if (::pipe(fds) != 0) throw std::runtime_error(std::strerror(errno));
    std::vector<char*> args;
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    pid_t pid = ::fork();
    if (pid == 0) {
        ::setpgid(0, 0);  // so that everything it starts can be stopped together
        int null = ::open("/dev/null", O_RDONLY);
        ::dup2(null, 0);
        ::dup2(fds[1], 1);
        ::dup2(fds[1], 2);
        ::close(fds[0]);
        ::close(fds[1]);
        if (::chdir(cwd.c_str()) != 0) ::_exit(126);
        ::execvp(args[0], args.data());
        ::_exit(127);
    }
    ::close(fds[1]);
    if (pid < 0) { ::close(fds[0]); throw std::runtime_error(std::strerror(errno)); }
    ::setpgid(pid, pid);
    running = pid;
    std::string text;
    char buf[4096];
    for (;;) {
        ssize_t n = ::read(fds[0], buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        for (ssize_t i = 0; i < n; ++i) {
            if (buf[i] != '\n' && buf[i] != '\r') { text += buf[i]; continue; }
            if (!text.empty()) line(text);
            text.clear();
        }
    }
    if (!text.empty()) line(text);
    ::close(fds[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    running = 0;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void cancelCommand(ProcessId pid) { if (pid > 1) ::kill(static_cast<pid_t>(-pid), SIGTERM); }

// ------------------------------------------------------------------ files
bool isExecutable(const std::string& p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(fs::u8path(p), ec) && ::access(p.c_str(), X_OK) == 0;
}

std::string executableName(const std::string& name) { return name; }

std::vector<std::string> searchPath() {
    std::vector<std::string> out;
    const char* p = std::getenv("PATH");
    std::stringstream ss(p ? p : "");
    for (std::string dir; std::getline(ss, dir, ':');) if (!dir.empty() && dir[0] == '/') out.push_back(dir);
    return out;
}

std::string makeTemporaryFolder() {
    std::string t = "/tmp/haba-tissdb-XXXXXX";
    return ::mkdtemp(&t[0]) ? t : "";
}

void makePrivate(const std::string& folder) {
    std::error_code ec;
    fs::permissions(fs::u8path(folder), fs::perms::owner_all, fs::perm_options::replace, ec);
}

void preventLogFile(const std::string& path) {
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(fs::u8path(path), ec))) return;
    fs::remove(fs::u8path(path), ec);
    fs::create_symlink("/dev/null", fs::u8path(path), ec);
}

bool fileStamp(const std::string& path, std::string& size, std::string& time) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return false;
    size = std::to_string(st.st_size);
#if defined(__APPLE__)
    time = std::to_string(st.st_mtimespec.tv_sec) + "." + std::to_string(st.st_mtimespec.tv_nsec);
#else
    time = std::to_string(st.st_mtim.tv_sec) + "." + std::to_string(st.st_mtim.tv_nsec);
#endif
    return true;
}

AtomicFile::AtomicFile(const std::string& target) : target_(target), temporary_(target + ".haba-XXXXXX") {
    int fd = ::mkstemp(&temporary_[0]);
    if (fd < 0) {
        temporary_.clear();
        fail();
    }
    file_ = fd;
    struct stat st;
    mode_t mask = ::umask(0);
    ::umask(mask);
    bool existed = ::stat(target.c_str(), &st) == 0;
    ::fchmod(fd, existed ? (st.st_mode & 07777) : (0666 & ~mask));
}

AtomicFile::~AtomicFile() {
    if (file_ != -1) ::close(static_cast<int>(file_));
    if (!temporary_.empty()) ::unlink(temporary_.c_str());
}

void AtomicFile::fail() { throw std::runtime_error(target_ + ": " + std::strerror(errno)); }

void AtomicFile::write(const std::string& data) {
    for (size_t at = 0; at < data.size();) {
        ssize_t n = ::write(static_cast<int>(file_), data.data() + at, data.size() - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) fail();
        at += static_cast<size_t>(n);
    }
}

void AtomicFile::commit() {
    if (::fsync(static_cast<int>(file_)) != 0) fail();
    ::close(static_cast<int>(file_));
    file_ = -1;
    if (::rename(temporary_.c_str(), target_.c_str()) != 0) fail();
    temporary_.clear();
}

// ------------------------------------------------------------------ connections
namespace {
#ifdef MSG_NOSIGNAL
const int kSendFlags = MSG_NOSIGNAL;
#else
const int kSendFlags = 0;
#endif

int openSocket() {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd >= 0) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    return fd;
}

bool connectTo(int fd, int port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
}
}  // namespace

LocalConnection::LocalConnection(int port) {
    int fd = openSocket();
    if (fd < 0) return;
    timeval tv{};
    tv.tv_sec = 60;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    if (connectTo(fd, port)) socket_ = fd;
    else ::close(fd);
}

LocalConnection::~LocalConnection() { if (socket_ != -1) ::close(static_cast<int>(socket_)); }

bool LocalConnection::send(const std::string& data) {
    for (size_t sent = 0; sent < data.size();) {
        ssize_t n = ::send(static_cast<int>(socket_), data.data() + sent, data.size() - sent, kSendFlags);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

int LocalConnection::receive(char* buffer, int size) {
    for (;;) {
        ssize_t n = ::recv(static_cast<int>(socket_), buffer, static_cast<size_t>(size), 0);
        if (n < 0 && errno == EINTR) continue;
        return static_cast<int>(n);
    }
}

bool portIsFree(int port) {
    int fd = openSocket();
    if (fd < 0) return false;
    bool taken = connectTo(fd, port);
    ::close(fd);
    return !taken;
}

}  // namespace os
}  // namespace haba
