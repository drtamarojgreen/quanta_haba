// fake_http.h - a tiny HTTP server and "browser" on 127.0.0.1 for tests of the OAuth client and the
// editor's LLM Assistant (POSIX sockets; standard library only).
#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fakehttp {
inline int freePort() {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    socklen_t len = sizeof a;
    getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
    close(fd);
    return ntohs(a.sin_port);
}

struct Request {
    std::string method, path, headers, body;
};

// A one-connection-at-a-time HTTP server: `respond` returns the full raw response for a request.
class FakeServer {
public:
    explicit FakeServer(std::function<std::string(const Request&)> respond) : respond_(std::move(respond)) {
        fd_ = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a);
        socklen_t len = sizeof a;
        getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &len);
        port_ = ntohs(a.sin_port);
        listen(fd_, 8);
        thread_ = std::thread([this] { loop(); });
    }
    ~FakeServer() {
        running_ = false;
        thread_.join();
        close(fd_);
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port_) + path; }
    std::vector<Request> requests() {
        std::lock_guard<std::mutex> lock(mutex_);
        return requests_;
    }

private:
    void loop() {
        while (running_) {
            pollfd p = {fd_, POLLIN, 0};
            if (poll(&p, 1, 50) <= 0) continue;
            int c = accept(fd_, nullptr, nullptr);
            if (c < 0) continue;
            std::string raw;
            char buf[4096];
            size_t need = std::string::npos;
            while (raw.size() < need) {
                pollfd q = {c, POLLIN, 0};
                if (poll(&q, 1, 2000) <= 0) break;
                ssize_t n = recv(c, buf, sizeof buf, 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<size_t>(n));
                size_t end = raw.find("\r\n\r\n");
                if (end != std::string::npos && need == std::string::npos) {
                    size_t cl = raw.find("Content-Length: ");
                    size_t length = cl != std::string::npos && cl < end ? std::stoul(raw.substr(cl + 16)) : 0;
                    need = end + 4 + length;
                }
            }
            Request r;
            size_t sp1 = raw.find(' '), sp2 = raw.find(' ', sp1 + 1), end = raw.find("\r\n\r\n");
            if (sp1 != std::string::npos && sp2 != std::string::npos && end != std::string::npos) {
                r.method = raw.substr(0, sp1);
                r.path = raw.substr(sp1 + 1, sp2 - sp1 - 1);
                r.headers = raw.substr(0, end);
                r.body = raw.substr(end + 4);
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                requests_.push_back(r);
            }
            std::string out = respond_(r);
            send(c, out.data(), out.size(), 0);
            close(c);
        }
    }
    std::function<std::string(const Request&)> respond_;
    int fd_ = -1, port_ = 0;
    std::atomic<bool> running_{true};
    std::thread thread_;
    std::mutex mutex_;
    std::vector<Request> requests_;
};

inline std::string ok(const std::string& body) {
    return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

inline std::string param(const std::string& url, const std::string& key) {
    size_t p = url.find(key + "=");
    if (p == std::string::npos) return "";
    p += key.size() + 1;
    return url.substr(p, url.find('&', p) - p);
}

// Sends the browser's redirect to the client's callback server.
inline std::string sendCallback(int port, const std::string& query) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(static_cast<uint16_t>(port));
    std::string reply;
    for (int attempt = 0; attempt < 50; ++attempt) {
        if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
            std::string req = "GET /callback?" + query + " HTTP/1.1\r\nHost: localhost\r\n\r\n";
            send(fd, req.data(), req.size(), 0);
            char buf[1024];
            ssize_t n;
            while ((n = recv(fd, buf, sizeof buf, 0)) > 0) reply.append(buf, static_cast<size_t>(n));
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    close(fd);
    return reply;
}

}  // namespace fakehttp
