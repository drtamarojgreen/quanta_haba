#include "OAuthClient.h"
#include <iostream>
#include <sstream>
#include <random>
#include <algorithm>
#include <iomanip>
#include <regex>
#include <cstdlib>
#include "StringUtils.h"

#ifdef _WIN32
#include <shellapi.h>
#include <wincred.h>
#include <winhttp.h>
#endif

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#endif

#include "Crypto.h"

namespace {
// Value of "key": "..." / "key": 123 in a flat JSON object (any spacing; \" and \\ unescaped).
std::string jsonStringField(const std::string& json, const std::string& key) {
    std::smatch m;
    std::regex re("\"" + key + "\"\\s*:\\s*\"((?:[^\"\\\\]|\\\\.)*)\"");
    if (!std::regex_search(json, m, re)) return "";
    std::string out, v = m[1].str();
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            char c = v[++i];
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
        } else {
            out += v[i];
        }
    }
    return out;
}

std::string jsonNumberField(const std::string& json, const std::string& key) {
    std::smatch m;
    std::regex re("\"" + key + "\"\\s*:\\s*(-?[0-9]+)");
    return std::regex_search(json, m, re) ? m[1].str() : "";
}

void openInBrowser(const std::string& url) {
#ifdef _WIN32
    ShellExecuteA(NULL, "open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
#else
    // No shell: the URL is passed as a single argument, so quotes in it cannot run commands.
#if defined(__APPLE__)
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    pid_t pid = fork();
    if (pid == 0) {
        execlp(opener, opener, url.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    if (pid > 0) waitpid(pid, nullptr, 0);
#endif
}
}  // namespace

std::function<void(const std::string&)> OAuthClient::urlOpener = openInBrowser;

int OAuthClient::callbackPort() const {
    // http://host:PORT/path -> PORT
    const std::string& uri = config_.redirect_uri;
    size_t scheme = uri.find("://");
    size_t hostStart = scheme == std::string::npos ? 0 : scheme + 3;
    size_t hostEnd = uri.find('/', hostStart);
    std::string host = uri.substr(hostStart, hostEnd == std::string::npos ? std::string::npos : hostEnd - hostStart);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) {
        try {
            int port = std::stoi(host.substr(colon + 1));
            if (port > 0 && port < 65536) return port;
        } catch (...) {
        }
    }
    return 8080;
}

// Constructor
OAuthClient::OAuthClient(const OAuthConfig& config) : config_(config) {
    // Load existing tokens if available
    loadStoredTokens();
}

// Destructor
OAuthClient::~OAuthClient() {
    stopLocalServer();
}

// Generate PKCE code verifier and challenge
void OAuthClient::generatePKCEPair() {
    if (!config_.use_pkce) return;
    
    // Generate code verifier (43-128 characters)
    code_verifier_ = generateRandomString(128);
    
    // Generate code challenge (SHA256 hash of verifier, base64url encoded)
    std::string hash = sha256(code_verifier_);
    code_challenge_ = base64UrlEncode(hash);
}

std::string OAuthClient::generateRandomString(size_t length) {
    const std::string chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, chars.size() - 1);
    
    std::string result;
    result.reserve(length);
    for (size_t i = 0; i < length; ++i) {
        result += chars[dis(gen)];
    }
    return result;
}

std::string OAuthClient::base64UrlEncode(const std::string& input) {
    return Crypto::base64UrlEncode(input);  // portable; previously OpenSSL on Windows and a stub elsewhere
}

std::string OAuthClient::sha256(const std::string& input) {
    return Crypto::sha256(input);
}

bool OAuthClient::initiateAuthorization() {
    try {
        // Start local server for callback
        if (!startLocalServer()) {
            std::cerr << "Failed to start local server for OAuth callback" << std::endl;
            return false;
        }
        
        // Generate PKCE pair if enabled
        generatePKCEPair();
        
        // Generate state parameter for CSRF protection
        state_ = generateRandomString(32);
        
        // Build authorization URL
        std::ostringstream auth_url;
        auth_url << config_.authorization_url;
        auth_url << "?response_type=code";
        auth_url << "&client_id=" << urlEncode(config_.client_id);
        auth_url << "&redirect_uri=" << urlEncode(config_.redirect_uri);
        auth_url << "&scope=" << urlEncode(joinScopes(config_.scopes));
        auth_url << "&state=" << urlEncode(state_);
        
        if (config_.use_pkce) {
            auth_url << "&code_challenge=" << urlEncode(code_challenge_);
            auth_url << "&code_challenge_method=S256";
        }
        
        // Open browser
        if (urlOpener) urlOpener(auth_url.str());
        
        std::cout << "OAuth authorization initiated. Please complete authentication in your browser." << std::endl;
        return true;
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to initiate authorization: " << e.what() << std::endl;
        return false;
    }
}

bool OAuthClient::finishAuthorization(int timeout_seconds) {
    auto start_time = std::chrono::steady_clock::now();
    auto timeout = std::chrono::seconds(timeout_seconds);
    
    auto received = [this] {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        return !received_auth_code_.empty() || !received_error_.empty();
    };
    // Wait for callback with timeout
    while (!received()) {
        auto elapsed = std::chrono::steady_clock::now() - start_time;
        if (elapsed > timeout) {
            std::cerr << "Authorization timeout" << std::endl;
            stopLocalServer();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    
    stopLocalServer();  // joins the server thread: received_* are no longer written
    
    // Check for errors
    if (!received_error_.empty()) {
        std::cerr << "Authorization error: " << received_error_ << std::endl;
        return false;
    }
    
    if (received_auth_code_.empty()) {
        std::cerr << "No authorization code received" << std::endl;
        return false;
    }
    
    // Verify state parameter
    if (received_state_ != state_) {
        std::cerr << "State parameter mismatch - possible CSRF attack" << std::endl;
        return false;
    }
    
    // Exchange code for tokens
    return exchangeCodeForTokens(received_auth_code_);
}

bool OAuthClient::exchangeCodeForTokens(const std::string& auth_code) {
    try {
        // Prepare token request
        std::ostringstream body;
        body << "grant_type=authorization_code";
        body << "&code=" << urlEncode(auth_code);
        body << "&redirect_uri=" << urlEncode(config_.redirect_uri);
        body << "&client_id=" << urlEncode(config_.client_id);
        body << "&client_secret=" << urlEncode(config_.client_secret);
        
        if (config_.use_pkce) {
            body << "&code_verifier=" << urlEncode(code_verifier_);
        }
        
        std::map<std::string, std::string> headers;
        headers["Content-Type"] = "application/x-www-form-urlencoded";
        headers["Accept"] = "application/json";
        
        // Make token request
        std::string response = makeHttpRequest(config_.token_url, "POST", headers, body.str());
        
        if (response.empty()) {
            std::cerr << "Empty response from token endpoint" << std::endl;
            return false;
        }
        
        // Parse JSON response manually
        auto extract = [&](const std::string& key) { return jsonStringField(response, key); };

        std::string error = extract("error");
        if (!error.empty()) {
            std::cerr << "Token error: " << error << std::endl;
            return false;
        }
        
        // Extract tokens
        token_data_.access_token = extract("access_token");
        token_data_.refresh_token = extract("refresh_token");
        token_data_.token_type = extract("token_type");
        if (token_data_.token_type.empty()) token_data_.token_type = "Bearer";
        
        // Calculate expiration time
        std::string expires_in_str = jsonNumberField(response, "expires_in");
        int expires_in = expires_in_str.empty() ? 3600 : std::stoi(expires_in_str);
        token_data_.expires_at = std::chrono::system_clock::now() + std::chrono::seconds(expires_in);
        
        // Store tokens securely
        storeTokensSecurely();
        
        std::cout << "OAuth tokens obtained successfully" << std::endl;
        return true;
        
    } catch (const std::exception& e) {
        std::cerr << "Token exchange failed: " << e.what() << std::endl;
        return false;
    }
}

bool OAuthClient::isAuthenticated() {
    if (token_data_.access_token.empty()) {
        return false;
    }
    
    // Check token expiration
    auto now = std::chrono::system_clock::now();
    if (now >= token_data_.expires_at) {
        // Try to refresh token
        return refreshToken();
    }
    
    return true;
}

OAuthClient::AuthStatus OAuthClient::getAuthStatus() {
    AuthStatus status;
    
    if (token_data_.access_token.empty()) {
        status.message = "Not authenticated";
        return status;
    }
    
    status.authenticated = true;
    status.expires_at = token_data_.expires_at;
    
    auto now = std::chrono::system_clock::now();
    auto time_remaining = token_data_.expires_at - now;
    status.expires_in_seconds = std::chrono::duration_cast<std::chrono::seconds>(time_remaining).count();
    status.expires_in_minutes = status.expires_in_seconds / 60;
    
    return status;
}

bool OAuthClient::refreshToken() {
    if (token_data_.refresh_token.empty()) {
        return false;
    }
    
    try {
        // Prepare refresh request
        std::ostringstream body;
        body << "grant_type=refresh_token";
        body << "&refresh_token=" << urlEncode(token_data_.refresh_token);
        body << "&client_id=" << urlEncode(config_.client_id);
        body << "&client_secret=" << urlEncode(config_.client_secret);
        
        std::map<std::string, std::string> headers;
        headers["Content-Type"] = "application/x-www-form-urlencoded";
        headers["Accept"] = "application/json";
        
        // Make refresh request
        std::string response = makeHttpRequest(config_.token_url, "POST", headers, body.str());
        
        if (response.empty()) {
            std::cerr << "Empty response from token refresh" << std::endl;
            logout();
            return false;
        }
        
        // Parse JSON response manually
        auto extract = [&](const std::string& key) { return jsonStringField(response, key); };

        std::string error = extract("error");
        if (!error.empty()) {
            std::cerr << "Refresh error: " << error << std::endl;
            logout();
            return false;
        }
        
        // Update tokens
        token_data_.access_token = extract("access_token");
        std::string new_refresh = extract("refresh_token");
        if (!new_refresh.empty()) {
            token_data_.refresh_token = new_refresh;
        }
        
        // Calculate new expiration time
        std::string expires_in_str = jsonNumberField(response, "expires_in");
        int expires_in = expires_in_str.empty() ? 3600 : std::stoi(expires_in_str);
        token_data_.expires_at = std::chrono::system_clock::now() + std::chrono::seconds(expires_in);
        
        // Store updated tokens
        storeTokensSecurely();
        
        std::cout << "OAuth tokens refreshed successfully" << std::endl;
        return true;
        
    } catch (const std::exception& e) {
        std::cerr << "Token refresh failed: " << e.what() << std::endl;
        logout();
        return false;
    }
}

std::string OAuthClient::callModel(const std::string& prompt, const std::map<std::string, std::string>& params) {
    if (!isAuthenticated()) {
        throw std::runtime_error("Client not authenticated. Please authenticate first.");
    }
    
    try {
        // Prepare API request manually
        std::stringstream ss;
        ss << "{\n";
        ss << "  \"prompt\": \"" << StringUtils::escapeJson(prompt) << "\",\n";
        ss << "  \"max_tokens\": 50";
        
        // Add additional parameters
        for (const auto& param : params) {
            if (param.first == "max_tokens") continue;
            ss << ",\n  \"" << param.first << "\": \"" << StringUtils::escapeJson(param.second) << "\"";
        }
        ss << "\n}";
        std::string json_body = ss.str();
        
        std::map<std::string, std::string> headers;
        headers["Content-Type"] = "application/json";
        headers["Accept"] = "application/json";
        headers["Authorization"] = token_data_.token_type + " " + token_data_.access_token;
        
        // Make API request
        std::string api_endpoint = config_.api_base_url + "/completions";
        std::string response = makeHttpRequest(api_endpoint, "POST", headers, json_body);
        
        if (response.empty()) {
            throw std::runtime_error("Empty response from API");
        }
        
        return response;
        
    } catch (const std::exception& e) {
        throw std::runtime_error("Model call failed: " + std::string(e.what()));
    }
}

void OAuthClient::logout() {
    token_data_ = TokenData{};
    deleteStoredTokens();
    std::cout << "OAuth tokens cleared" << std::endl;
}

// Token storage methods (Windows implementation)
#ifdef _WIN32
bool OAuthClient::storeTokensSecurely() {
    try {
        std::stringstream ss;
        ss << "{\n";
        ss << "  \"access_token\": \"" << StringUtils::escapeJson(token_data_.access_token) << "\",\n";
        ss << "  \"refresh_token\": \"" << StringUtils::escapeJson(token_data_.refresh_token) << "\",\n";
        ss << "  \"token_type\": \"" << StringUtils::escapeJson(token_data_.token_type) << "\",\n";
        
        auto expires_time_t = std::chrono::system_clock::to_time_t(token_data_.expires_at);
        ss << "  \"expires_at\": " << static_cast<int64_t>(expires_time_t) << "\n";
        ss << "}";
        std::string token_data = ss.str();
        
        std::string target = "quanta_haba_oauth_" + config_.provider_name;
        return storeCredentialWindows(target, token_data);
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to store tokens: " << e.what() << std::endl;
        return false;
    }
}

bool OAuthClient::loadStoredTokens() {
    try {
        std::string target = "quanta_haba_oauth_" + config_.provider_name;
        std::string token_data = retrieveCredentialWindows(target);
        
        if (token_data.empty()) {
            return false;
        }
        
        auto extract = [&](const std::string& key) { return jsonStringField(token_data, key); };

        token_data_.access_token = extract("access_token");
        token_data_.refresh_token = extract("refresh_token");
        token_data_.token_type = extract("token_type");
        if (token_data_.token_type.empty()) token_data_.token_type = "Bearer";
        
        std::string expires_at_str = jsonNumberField(token_data, "expires_at");
        int64_t expires_timestamp = expires_at_str.empty() ? 0 : std::stoll(expires_at_str);
        token_data_.expires_at = std::chrono::system_clock::from_time_t(static_cast<time_t>(expires_timestamp));
        
        return !token_data_.access_token.empty();
        
    } catch (const std::exception& e) {
        std::cerr << "Failed to load stored tokens: " << e.what() << std::endl;
        return false;
    }
}

bool OAuthClient::deleteStoredTokens() {
    std::string target = "quanta_haba_oauth_" + config_.provider_name;
    return deleteCredentialWindows(target);
}

bool OAuthClient::storeCredentialWindows(const std::string& target, const std::string& data) {
    // Keep the wide target alive for the duration of CredWriteW (was a dangling temporary).
    std::wstring wtarget(target.begin(), target.end());
    CREDENTIALW cred = {};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = &wtarget[0];
    cred.CredentialBlobSize = data.size();
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(data.c_str()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    
    return CredWriteW(&cred, 0) != 0;
}

std::string OAuthClient::retrieveCredentialWindows(const std::string& target) {
    PCREDENTIALW pcred;
    std::wstring wtarget(target.begin(), target.end());
    
    if (CredReadW(wtarget.c_str(), CRED_TYPE_GENERIC, 0, &pcred)) {
        std::string result(reinterpret_cast<char*>(pcred->CredentialBlob), pcred->CredentialBlobSize);
        CredFree(pcred);
        return result;
    }
    
    return "";
}

bool OAuthClient::deleteCredentialWindows(const std::string& target) {
    std::wstring wtarget(target.begin(), target.end());
    return CredDeleteW(wtarget.c_str(), CRED_TYPE_GENERIC, 0) != 0;
}

void OAuthClient::openUrlWindows(const std::string& url) {
    ShellExecuteA(NULL, "open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
}
#else
// Linux stubs for token storage
bool OAuthClient::storeTokensSecurely() { return false; }
bool OAuthClient::loadStoredTokens() { return false; }
bool OAuthClient::deleteStoredTokens() { return false; }
#endif

// HTTP server implementation
bool OAuthClient::startLocalServer() {
    if (server_running_) {
        return true;
    }
    if (server_thread_.joinable()) server_thread_.join();  // a finished earlier sign-in
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        received_auth_code_.clear();
        received_state_.clear();
        received_error_.clear();
    }
    
    server_running_ = true;
    server_thread_ = std::thread(&OAuthClient::serverLoop, this);
    
    // Give server time to start
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    
    return true;
}

void OAuthClient::stopLocalServer() {
    // The server thread also ends by itself after the callback: join it either way.
    server_running_ = false;
    if (server_thread_.joinable()) {
        server_thread_.join();
    }
}

void OAuthClient::serverLoop() {
#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "WSAStartup failed" << std::endl;
        return;
    }
    
    SOCKET server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket == INVALID_SOCKET) {
        std::cerr << "Failed to create socket" << std::endl;
        WSACleanup();
        return;
    }
    
    sockaddr_in server_addr = {};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // the browser on this machine only
    server_addr.sin_port = htons(static_cast<uint16_t>(callbackPort()));
    
    if (bind(server_socket, reinterpret_cast<sockaddr*>(&server_addr), sizeof(server_addr)) == SOCKET_ERROR) {
        std::cerr << "Failed to bind socket" << std::endl;
        closesocket(server_socket);
        WSACleanup();
        return;
    }
    
    if (listen(server_socket, 1) == SOCKET_ERROR) {
        std::cerr << "Failed to listen on socket" << std::endl;
        closesocket(server_socket);
        WSACleanup();
        return;
    }
    
    while (server_running_) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(server_socket, &readfds);
        
        timeval timeout = {1, 0}; // 1 second timeout
        int result = select(0, &readfds, nullptr, nullptr, &timeout);
        
        if (result > 0 && FD_ISSET(server_socket, &readfds)) {
            bool is_callback = false;
            SOCKET client_socket = accept(server_socket, nullptr, nullptr);
            if (client_socket != INVALID_SOCKET) {
                char buffer[4096];
                int bytes_received = recv(client_socket, buffer, sizeof(buffer) - 1, 0);
                
                if (bytes_received > 0) {
                    buffer[bytes_received] = '\0';
                    std::string request(buffer);
                    
                    // Parse request for authorization code
                    std::regex code_regex(R"(GET /callback\?.*code=([^&\s]+))");
                    std::regex state_regex(R"(GET /callback\?.*state=([^&\s]+))");
                    std::regex error_regex(R"(GET /callback\?.*error=([^&\s]+))");
                    
                    std::smatch match;
                    is_callback = request.compare(0, 14, "GET /callback?") == 0;
                    {
                        std::lock_guard<std::mutex> lock(callback_mutex_);
                        if (std::regex_search(request, match, code_regex)) received_auth_code_ = match[1].str();
                        if (std::regex_search(request, match, state_regex)) received_state_ = match[1].str();
                        if (std::regex_search(request, match, error_regex)) received_error_ = match[1].str();
                    }
                    
                    // Send success response
                    std::string response = "HTTP/1.1 200 OK\r\n"
                                         "Content-Type: text/html\r\n"
                                         "Connection: close\r\n\r\n"
                                         "<!DOCTYPE html><html><head><title>Authentication Successful</title></head>"
                                         "<body><h1>Authentication Successful!</h1>"
                                         "<p>You can close this window and return to the application.</p></body></html>";
                    
                    send(client_socket, response.c_str(), response.length(), 0);
                }
                
                closesocket(client_socket);
                if (is_callback) server_running_ = false;  // done after the callback (not after e.g. /favicon.ico)
            }
        }
    }
    
    closesocket(server_socket);
    WSACleanup();
#else
    int server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        std::cerr << "Failed to create socket" << std::endl;
        return;
    }

    int opt = 1;
    setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in server_addr = {};
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // the browser on this machine only
    server_addr.sin_port = htons(static_cast<u_short>(callbackPort()));

    if (bind(server_socket, reinterpret_cast<sockaddr*>(&server_addr), sizeof(server_addr)) < 0) {
        std::cerr << "Failed to bind socket" << std::endl;
        close(server_socket);
        return;
    }

    if (listen(server_socket, 1) < 0) {
        std::cerr << "Failed to listen on socket" << std::endl;
        close(server_socket);
        return;
    }

    // Set non-blocking
    fcntl(server_socket, F_SETFL, O_NONBLOCK);

    while (server_running_) {
        sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        bool is_callback = false;
        int client_socket = accept(server_socket, reinterpret_cast<sockaddr*>(&client_addr), &client_len);

        if (client_socket >= 0) {
            char buffer[4096];
            int bytes_received = recv(client_socket, buffer, sizeof(buffer) - 1, 0);

            if (bytes_received > 0) {
                buffer[bytes_received] = '\0';
                std::string request(buffer);

                // Parse request for authorization code
                std::regex code_regex(R"(GET /callback\?.*code=([^&\s]+))");
                std::regex state_regex(R"(GET /callback\?.*state=([^&\s]+))");
                std::regex error_regex(R"(GET /callback\?.*error=([^&\s]+))");

                std::smatch match;
                is_callback = request.compare(0, 14, "GET /callback?") == 0;
                {
                    std::lock_guard<std::mutex> lock(callback_mutex_);
                    if (std::regex_search(request, match, code_regex)) received_auth_code_ = match[1].str();
                    if (std::regex_search(request, match, state_regex)) received_state_ = match[1].str();
                    if (std::regex_search(request, match, error_regex)) received_error_ = match[1].str();
                }

                // Send success response
                std::string response = "HTTP/1.1 200 OK\r\n"
                                     "Content-Type: text/html\r\n"
                                     "Connection: close\r\n\r\n"
                                     "<!DOCTYPE html><html><head><title>Authentication Successful</title></head>"
                                     "<body><h1>Authentication Successful!</h1>"
                                     "<p>You can close this window and return to the application.</p></body></html>";

                send(client_socket, response.c_str(), response.length(), 0);
            }

            close(client_socket);
            if (is_callback) server_running_ = false;  // done after the callback (not after e.g. /favicon.ico)
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    close(server_socket);
#endif
}

// Utility methods
std::string OAuthClient::urlEncode(const std::string& value) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex;
    
    for (char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << c;
        } else {
            escaped << std::uppercase;
            escaped << '%' << std::setw(2) << int(static_cast<unsigned char>(c));
            escaped << std::nouppercase;
        }
    }
    
    return escaped.str();
}

std::string OAuthClient::joinScopes(const std::vector<std::string>& scopes) {
    std::ostringstream result;
    for (size_t i = 0; i < scopes.size(); ++i) {
        if (i > 0) result << " ";
        result << scopes[i];
    }
    return result.str();
}

std::string OAuthClient::makeHttpRequest(const std::string& url, const std::string& method,
                                       const std::map<std::string, std::string>& headers,
                                       const std::string& body) {
#ifdef _WIN32
    // Windows HTTP implementation using WinHTTP
    // This is a simplified implementation - in production, you'd want more robust error handling
    
    // Parse URL
    std::wstring wurl(url.begin(), url.end());
    
    HINTERNET hSession = WinHttpOpen(L"Quanta Haba OAuth Client/1.0",
                                    WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    
    if (!hSession) return "";
    
    URL_COMPONENTS urlComp = {};
    urlComp.dwStructSize = sizeof(urlComp);
    urlComp.dwSchemeLength = -1;
    urlComp.dwHostNameLength = -1;
    urlComp.dwUrlPathLength = -1;
    urlComp.dwExtraInfoLength = -1;
    
    if (!WinHttpCrackUrl(wurl.c_str(), wurl.length(), 0, &urlComp)) {
        WinHttpCloseHandle(hSession);
        return "";
    }
    
    std::wstring hostname(urlComp.lpszHostName, urlComp.dwHostNameLength);
    HINTERNET hConnect = WinHttpConnect(hSession, hostname.c_str(), urlComp.nPort, 0);
    
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return "";
    }
    
    std::wstring path(urlComp.lpszUrlPath, urlComp.dwUrlPathLength);
    if (urlComp.lpszExtraInfo) {
        path += std::wstring(urlComp.lpszExtraInfo, urlComp.dwExtraInfoLength);
    }
    
    DWORD flags = (urlComp.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    std::wstring wmethod(method.begin(), method.end());
    
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, wmethod.c_str(), path.c_str(),
                                          NULL, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return "";
    }
    
    // Add headers
    for (const auto& header : headers) {
        std::wstring wheader = std::wstring(header.first.begin(), header.first.end()) +
                              L": " + std::wstring(header.second.begin(), header.second.end());
        WinHttpAddRequestHeaders(hRequest, wheader.c_str(), wheader.length(),
                               WINHTTP_ADDREQ_FLAG_ADD);
    }
    
    // Send request
    BOOL result = WinHttpSendRequest(hRequest,
                                   WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   const_cast<LPVOID>(static_cast<LPCVOID>(body.c_str())),
                                   body.length(), body.length(), 0);
    
    if (!result) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return "";
    }
    
    result = WinHttpReceiveResponse(hRequest, NULL);
    if (!result) {
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return "";
    }
    
    // Read response
    std::string response;
    DWORD bytesAvailable = 0;
    do {
        bytesAvailable = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &bytesAvailable)) break;
        
        if (bytesAvailable > 0) {
            std::vector<char> buffer(bytesAvailable + 1);
            DWORD bytesRead = 0;
            if (WinHttpReadData(hRequest, buffer.data(), bytesAvailable, &bytesRead)) {
                buffer[bytesRead] = '\0';
                response += buffer.data();
            }
        }
    } while (bytesAvailable > 0);
    
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    
    return response;
#else
    // Plain HTTP/1.1 over a socket (no TLS library): enough for local model servers and tests.
    const std::string prefix = "http://";
    if (url.compare(0, prefix.size(), prefix) != 0) {
        std::cerr << "HTTP request failed: only http:// URLs are supported on this platform (" << url << ")" << std::endl;
        return "";
    }
    size_t hostEnd = url.find('/', prefix.size());
    std::string hostPort = url.substr(prefix.size(), hostEnd == std::string::npos ? std::string::npos : hostEnd - prefix.size());
    std::string path = hostEnd == std::string::npos ? "/" : url.substr(hostEnd);
    std::string host = hostPort, port = "80";
    size_t colon = hostPort.rfind(':');
    if (colon != std::string::npos) { host = hostPort.substr(0, colon); port = hostPort.substr(colon + 1); }

    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &found) != 0 || !found) {
        std::cerr << "HTTP request failed: cannot resolve " << host << std::endl;
        return "";
    }
    int fd = -1;
    for (addrinfo* a = found; a && fd < 0; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd >= 0 && connect(fd, a->ai_addr, a->ai_addrlen) != 0) { close(fd); fd = -1; }
    }
    freeaddrinfo(found);
    if (fd < 0) {
        std::cerr << "HTTP request failed: cannot connect to " << hostPort << std::endl;
        return "";
    }

    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\nHost: " << hostPort << "\r\nConnection: close\r\n"
        << "User-Agent: Quanta Haba OAuth Client/1.0\r\n";
    for (const auto& h : headers) req << h.first << ": " << h.second << "\r\n";
    if (!body.empty() || method == "POST" || method == "PUT") req << "Content-Length: " << body.size() << "\r\n";
    req << "\r\n" << body;
    std::string out = req.str();
    for (size_t sent = 0; sent < out.size();) {
        ssize_t n = send(fd, out.data() + sent, out.size() - sent, 0);
        if (n <= 0) { close(fd); return ""; }
        sent += static_cast<size_t>(n);
    }
    std::string raw;
    char buf[4096];
    for (;;) {
        pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 30000) <= 0) break;  // 30 s without data: give up
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    close(fd);

    size_t headerEnd = raw.find("\r\n\r\n");
    if (headerEnd == std::string::npos) return "";
    std::string head = raw.substr(0, headerEnd), content = raw.substr(headerEnd + 4);
    std::string lowerHead = head;
    std::transform(lowerHead.begin(), lowerHead.end(), lowerHead.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lowerHead.find("transfer-encoding: chunked") != std::string::npos) {
        std::string decoded;
        size_t pos = 0;
        while (pos < content.size()) {
            size_t lineEnd = content.find("\r\n", pos);
            if (lineEnd == std::string::npos) break;
            size_t size = std::strtoul(content.substr(pos, lineEnd - pos).c_str(), nullptr, 16);
            if (size == 0) break;
            decoded += content.substr(lineEnd + 2, size);
            pos = lineEnd + 2 + size + 2;
        }
        content = decoded;
    }
    return content;
#endif
}
