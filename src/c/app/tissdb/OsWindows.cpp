// OsWindows.cpp - Os.h for Windows.
#include "Os.h"
#include "Unicode.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace haba {
namespace os {

namespace fs = std::filesystem;

namespace {

HANDLE asHandle(intptr_t h) { return reinterpret_cast<HANDLE>(h); }
std::wstring wide(const std::string& utf8Path) { return fs::u8path(utf8Path).make_preferred().wstring(); }

std::string errorText(DWORD code = GetLastError()) {
    wchar_t* text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
                   reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    std::string out = text ? narrow(text) : "error " + std::to_string(code);
    if (text) LocalFree(text);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

// Quoted so that CommandLineToArgvW (and the C runtime) give the argument back unchanged.
// Only where necessary: cmd.exe does not expect quotes around its options.
std::wstring quoted(const std::string& utf8) {
    std::wstring a = widen(utf8), o = L"\"";
    if (!a.empty() && a.find_first_of(L" \t\n\"&|<>^()") == std::wstring::npos) return a;
    size_t backslashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { ++backslashes; continue; }
        o.append(c == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
        backslashes = 0;
        o += c;
    }
    o.append(2 * backslashes, L'\\');
    return o + L"\"";
}

std::wstring commandLine(const std::vector<std::string>& argv) {
    std::wstring o;
    for (const auto& a : argv) o += (o.empty() ? L"" : L" ") + quoted(a);
    return o;
}

// Commands run in job objects, so that compilers started by a compiler end with it.
std::mutex jobsMutex;
std::map<ProcessId, HANDLE> jobs;

}  // namespace

// ------------------------------------------------------------------ locks
FileLock::~FileLock() { if (handle_ != -1) CloseHandle(asHandle(handle_)); }

bool FileLock::lock(const std::string& path, bool exclusive, bool wait) {
    HANDLE h = handle_ != -1 ? asHandle(handle_)
                             : CreateFileW(wide(path).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    OVERLAPPED range = {};
    bool had = handle_ != -1;
    if (had) UnlockFileEx(h, 0, 1, 0, &range);  // Windows cannot turn a shared lock into an exclusive one
    DWORD flags = (exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0) | (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY);
    range = {};
    if (LockFileEx(h, flags, 0, 1, 0, &range)) { handle_ = reinterpret_cast<intptr_t>(h); return true; }
    CloseHandle(h);
    handle_ = -1;
    return false;
}

// ------------------------------------------------------------------ processes
ProcessId startDetached(const std::vector<std::string>& argv, const std::string& cwd) {
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;  // none
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = commandLine(argv);
    if (!CreateProcessW(wide(argv[0]).c_str(), &cmd[0], nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr,
                        wide(cwd).c_str(), &si, &pi))
        return 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<ProcessId>(pi.dwProcessId);
}

bool waitForExit(ProcessId pid, int ms) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!h) return true;
    bool ended = WaitForSingleObject(h, static_cast<DWORD>(ms)) == WAIT_OBJECT_0;
    CloseHandle(h);
    return ended;
}

bool isRunning(ProcessId pid) { return pid > 0 && !waitForExit(pid, 0); }

// Without a console there is no gentler way. TissDB has written every change to its file by then.
void terminate(ProcessId pid) {
    if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid))) {
        TerminateProcess(h, 0);
        CloseHandle(h);
    }
}

int runCommand(const std::vector<std::string>& argv, const std::string& cwd, const std::function<void(const std::string&)>& line,
               std::atomic<ProcessId>& running) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) throw std::runtime_error(errorText());
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = commandLine(argv);
    SetEnvironmentVariableW(L"GIT_TERMINAL_PROMPT", L"0");  // git must not wait for a password
    SetEnvironmentVariableW(L"GCM_INTERACTIVE", L"never");
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, wide(cwd).c_str(), &si, &pi);
    DWORD error = GetLastError();
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return 127;
        throw std::runtime_error(argv[0] + ": " + errorText(error));
    }
    ProcessId pid = static_cast<ProcessId>(pi.dwProcessId);
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    AssignProcessToJobObject(job, pi.hProcess);
    { std::lock_guard<std::mutex> l(jobsMutex); jobs[pid] = job; }
    running = pid;
    ResumeThread(pi.hThread);
    std::string text;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n > 0) {
        for (DWORD i = 0; i < n; ++i) {
            if (buf[i] != '\n' && buf[i] != '\r') { text += buf[i]; continue; }
            if (!text.empty()) line(text);
            text.clear();
        }
    }
    if (!text.empty()) line(text);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    running = 0;
    { std::lock_guard<std::mutex> l(jobsMutex); jobs.erase(pid); CloseHandle(job); }
    CloseHandle(rd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

void cancelCommand(ProcessId pid) {
    std::lock_guard<std::mutex> l(jobsMutex);
    auto it = jobs.find(pid);
    if (it != jobs.end()) TerminateJobObject(it->second, 1);
}

// ------------------------------------------------------------------ files
bool isExecutable(const std::string& p) {
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(fs::u8path(p), ec);
}

std::string executableName(const std::string& name) { return name + ".exe"; }

std::vector<std::string> searchPath() {
    std::vector<std::string> out;
    const wchar_t* p = _wgetenv(L"PATH");
    std::wstringstream ss(p ? p : L"");
    for (std::wstring dir; std::getline(ss, dir, L';');)
        if (!dir.empty() && fs::path(dir).is_absolute()) out.push_back(fs::path(dir).u8string());
    return out;
}

std::string makeTemporaryFolder() {
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    for (int i = 0; i < 100 && !ec; ++i) {
        fs::path p = base / ("haba-tissdb-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64() + static_cast<ULONGLONG>(i)));
        if (fs::create_directory(p, ec)) return p.u8string();
    }
    return "";
}

void makePrivate(const std::string&) {}  // folders in the user's profile are

// A folder of that name: TissDB cannot open it as a file and goes on without it.
void preventLogFile(const std::string& path) {
    std::error_code ec;
    if (fs::is_directory(fs::u8path(path), ec)) return;
    fs::remove(fs::u8path(path), ec);
    fs::create_directory(fs::u8path(path), ec);
}

bool fileStamp(const std::string& path, std::string& size, std::string& time) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(wide(path).c_str(), GetFileExInfoStandard, &d)) return false;
    auto join = [](DWORD high, DWORD low) { return std::to_string((static_cast<uint64_t>(high) << 32) | low); };
    size = join(d.nFileSizeHigh, d.nFileSizeLow);
    time = join(d.ftLastWriteTime.dwHighDateTime, d.ftLastWriteTime.dwLowDateTime);
    return true;
}

AtomicFile::AtomicFile(const std::string& target) : target_(target) {
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i) {
        temporary_ = target + ".haba-" + std::to_string(GetCurrentProcessId()) + std::to_string(i);
        h = CreateFileW(wide(temporary_).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
    }
    if (h == INVALID_HANDLE_VALUE) {
        temporary_.clear();
        fail();
    }
    file_ = reinterpret_cast<intptr_t>(h);
}

AtomicFile::~AtomicFile() {
    if (file_ != -1) CloseHandle(asHandle(file_));
    if (!temporary_.empty()) DeleteFileW(wide(temporary_).c_str());
}

void AtomicFile::fail() { throw std::runtime_error(target_ + ": " + errorText()); }

void AtomicFile::write(const std::string& data) {
    for (size_t at = 0; at < data.size();) {
        DWORD n = 0;
        if (!WriteFile(asHandle(file_), data.data() + at, static_cast<DWORD>(std::min<size_t>(data.size() - at, 1u << 24)), &n, nullptr) || n == 0) fail();
        at += n;
    }
}

void AtomicFile::commit() {
    if (!FlushFileBuffers(asHandle(file_))) fail();
    CloseHandle(asHandle(file_));
    file_ = -1;
    // ReplaceFile keeps the permissions and attributes of the old file, but needs one.
    std::wstring to = wide(target_), from = wide(temporary_);
    if (!ReplaceFileW(to.c_str(), from.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) &&
        !MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        fail();
    temporary_.clear();
}

// ------------------------------------------------------------------ connections
namespace {
SOCKET openSocket() {
    static const bool started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    return started ? WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT) : INVALID_SOCKET;
}

sockaddr_in loopback(int port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<u_short>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}
}  // namespace

LocalConnection::LocalConnection(int port) {
    SOCKET s = openSocket();
    if (s == INVALID_SOCKET) return;
    DWORD ms = 60000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
    sockaddr_in a = loopback(port);
    if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) socket_ = static_cast<intptr_t>(s);
    else closesocket(s);
}

LocalConnection::~LocalConnection() { if (socket_ != -1) closesocket(static_cast<SOCKET>(socket_)); }

bool LocalConnection::send(const std::string& data) {
    for (size_t sent = 0; sent < data.size();) {
        int n = ::send(static_cast<SOCKET>(socket_), data.data() + sent, static_cast<int>(std::min<size_t>(data.size() - sent, 1u << 20)), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

int LocalConnection::receive(char* buffer, int size) { return recv(static_cast<SOCKET>(socket_), buffer, size, 0); }

// By trying to use it: connecting to a port where nobody listens takes Windows two seconds.
bool portIsFree(int port) {
    SOCKET s = openSocket();
    if (s == INVALID_SOCKET) return false;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&one), sizeof one);
    sockaddr_in a = loopback(port);
    bool ok = bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
    closesocket(s);
    return ok;
}

}  // namespace os
}  // namespace haba
