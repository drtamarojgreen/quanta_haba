// Tests for the OAuth client (src/c/network/OAuthClient.cpp): URL helpers, the plain-HTTP client and
// the whole sign-in flow (authorization with PKCE and state, token exchange, model call, refresh,
// logout, failures) against a fake identity provider and a fake browser on 127.0.0.1. POSIX only.
#include "simple_test_framework.h"
#include "OAuthClient.h"

#include "fake_http.h"

#include <string>

using namespace fakehttp;

namespace {

OAuthConfig config(const FakeServer& idp, int callbackPort) {
    OAuthConfig c;
    c.provider_name = "fake";
    c.client_id = "client id/1";
    c.client_secret = "s3cret";
    c.authorization_url = idp.url("/authorize");
    c.token_url = idp.url("/token");
    c.api_base_url = idp.url("/v1");
    c.redirect_uri = "http://localhost:" + std::to_string(callbackPort) + "/callback";
    c.scopes = {"read", "write"};
    c.use_pkce = true;
    return c;
}

struct OpenerGuard {  // restores the real browser opener
    ~OpenerGuard() { OAuthClient::urlOpener = saved; }
    std::function<void(const std::string&)> saved = OAuthClient::urlOpener;
};

}  // namespace

bool OAuth_UrlHelpersAndCallbackPort() {
    ASSERT_EQ(std::string("a%20b%26c%2F%C3%A9-_.~"), OAuthClient::urlEncode("a b&c/\xC3\xA9-_.~"));
    ASSERT_EQ(std::string("read write"), OAuthClient::joinScopes({"read", "write"}));
    ASSERT_EQ(std::string(""), OAuthClient::joinScopes({}));
    OAuthConfig c;
    c.use_pkce = false;
    c.redirect_uri = "http://localhost:9123/callback";
    ASSERT_EQ(9123, OAuthClient(c).callbackPort());
    c.redirect_uri = "http://localhost/callback";
    ASSERT_EQ(8080, OAuthClient(c).callbackPort());
    c.redirect_uri = "http://localhost:notaport/callback";
    ASSERT_EQ(8080, OAuthClient(c).callbackPort());
    c.redirect_uri = "http://[::1]:70000/cb";
    ASSERT_EQ(8080, OAuthClient(c).callbackPort());
    return true;
}

bool OAuth_HttpClient() {
    FakeServer server([](const Request& r) {
        if (r.path == "/chunked")
            return std::string("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n");
        return ok("{\"echo\": \"" + r.method + " " + r.path + " " + r.body + "\"}");
    });
    std::string got = OAuthClient::makeHttpRequest(server.url("/a?b=1"), "POST", {{"X-Test", "yes"}}, "payload");
    ASSERT_EQ(std::string("{\"echo\": \"POST /a?b=1 payload\"}"), got);
    auto reqs = server.requests();
    ASSERT_TRUE(reqs.size() == 1 && reqs[0].headers.find("X-Test: yes") != std::string::npos);
    ASSERT_TRUE(reqs[0].headers.find("Content-Length: 7") != std::string::npos);
    ASSERT_EQ(std::string("hello world"), OAuthClient::makeHttpRequest(server.url("/chunked"), "GET", {}, ""));
    ASSERT_EQ(std::string("{\"echo\": \"GET / \"}"), OAuthClient::makeHttpRequest(server.url(""), "GET", {}, ""));  // no path
    ASSERT_EQ(std::string(""), OAuthClient::makeHttpRequest("https://example.invalid/x", "GET", {}, ""));  // no TLS here
    ASSERT_EQ(std::string(""), OAuthClient::makeHttpRequest("http://127.0.0.1:" + std::to_string(freePort()) + "/", "GET", {}, ""));
    ASSERT_EQ(std::string(""), OAuthClient::makeHttpRequest("http://no-such-host.invalid/", "GET", {}, ""));
    return true;
}

bool OAuth_SignInCallModelRefreshLogout() {
    OpenerGuard guard;
    int refreshes = 0;
    FakeServer idp([&](const Request& r) {
        if (r.path == "/token" && r.body.find("grant_type=authorization_code") != std::string::npos)
            return ok("{\"access_token\":\"tok-1\",\"refresh_token\":\"ref-1\",\"token_type\":\"Bearer\",\"expires_in\":0}");
        if (r.path == "/token" && r.body.find("grant_type=refresh_token") != std::string::npos) {
            ++refreshes;
            return ok("{\"access_token\": \"tok-2\", \"expires_in\": 3600}");
        }
        if (r.path == "/v1/completions") return ok("{\"text\":\"model says hi\"}");
        return std::string("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
    });
    int cb = freePort();
    std::string authUrl;
    OAuthClient::urlOpener = [&](const std::string& url) {
        authUrl = url;
        std::string reply = sendCallback(cb, "code=abc123&state=" + param(url, "state"));
        if (reply.find("200 OK") == std::string::npos) authUrl = "callback failed";
    };
    OAuthClient client(config(idp, cb));
    ASSERT_TRUE(!client.isAuthenticated());
    ASSERT_TRUE(!client.getAuthStatus().authenticated);
    bool threw = false;
    try { client.callModel("x"); } catch (const std::exception&) { threw = true; }
    ASSERT_TRUE(threw);

    ASSERT_TRUE(client.initiateAuthorization());
    ASSERT_TRUE(authUrl.find(idp.url("/authorize") + "?response_type=code") == 0);
    ASSERT_TRUE(authUrl.find("client_id=client%20id%2F1") != std::string::npos);
    ASSERT_TRUE(authUrl.find("scope=read%20write") != std::string::npos);
    ASSERT_TRUE(authUrl.find("code_challenge_method=S256") != std::string::npos);
    ASSERT_EQ(size_t(43), param(authUrl, "code_challenge").size());  // base64url(SHA-256)
    ASSERT_TRUE(client.finishAuthorization(5));

    auto reqs = idp.requests();
    ASSERT_TRUE(!reqs.empty());
    ASSERT_TRUE(reqs[0].body.find("code=abc123") != std::string::npos);
    ASSERT_TRUE(reqs[0].body.find("client_secret=s3cret") != std::string::npos);
    ASSERT_TRUE(reqs[0].body.find("code_verifier=") != std::string::npos);

    // The token expired at once (expires_in 0): using it refreshes it first.
    ASSERT_TRUE(client.isAuthenticated());
    ASSERT_EQ(1, refreshes);
    auto status = client.getAuthStatus();
    ASSERT_TRUE(status.authenticated && status.expires_in_minutes >= 59);

    std::string reply = client.callModel("Say \"hi\"", {{"temperature", "0"}, {"max_tokens", "9"}});
    ASSERT_EQ(std::string("{\"text\":\"model says hi\"}"), reply);
    reqs = idp.requests();
    const Request& call = reqs.back();
    ASSERT_EQ(std::string("/v1/completions"), call.path);
    ASSERT_TRUE(call.headers.find("Authorization: Bearer tok-2") != std::string::npos);
    ASSERT_TRUE(call.body.find("\"prompt\": \"Say \\\"hi\\\"\"") != std::string::npos);
    ASSERT_TRUE(call.body.find("\"temperature\": \"0\"") != std::string::npos);
    ASSERT_TRUE(call.body.find("\"max_tokens\": 50") != std::string::npos);  // fixed, not overridden

    client.logout();
    ASSERT_TRUE(!client.isAuthenticated());
    return true;
}

bool OAuth_SignInFailures() {
    OpenerGuard guard;
    std::string tokenReply = ok("{\"error\":\"invalid_grant\"}");
    FakeServer idp([&](const Request& r) {
        if (r.path == "/v1/completions") return std::string("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n");
        return tokenReply;
    });
    int cb = freePort();
    std::string query;
    OAuthClient::urlOpener = [&](const std::string& url) {
        if (!query.empty()) sendCallback(cb, query == "STATE" ? "code=c&state=" + param(url, "state") : query);
    };

    {  // the user denied access
        query = "error=access_denied";
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(!c.finishAuthorization(5));
    }
    {  // a forged redirect (wrong state)
        query = "code=c&state=forged";
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(!c.finishAuthorization(5));
    }
    {  // the token endpoint refuses the code
        query = "STATE";
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(!c.finishAuthorization(5));
        ASSERT_TRUE(!c.isAuthenticated());
    }
    {  // the token endpoint answers with nothing
        query = "STATE";
        tokenReply = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n";
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(!c.finishAuthorization(5));
    }
    {  // nobody completes the sign-in
        query.clear();
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(!c.finishAuthorization(1));
    }
    {  // refresh is refused: the client signs out; an empty model reply is an error
        query = "STATE";
        tokenReply = ok("{\"access_token\":\"t\",\"refresh_token\":\"r\",\"expires_in\":0}");
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(c.finishAuthorization(5));
        tokenReply = ok("{\"error\":\"invalid_grant\"}");
        ASSERT_TRUE(!c.isAuthenticated());
        ASSERT_TRUE(!c.refreshToken());  // no refresh token any more
    }
    {
        query = "STATE";
        tokenReply = ok("{\"access_token\":\"t\",\"expires_in\":3600}");
        OAuthClient c(config(idp, cb));
        ASSERT_TRUE(c.initiateAuthorization());
        ASSERT_TRUE(c.finishAuthorization(5));
        bool threw = false;
        try { c.callModel("x"); } catch (const std::exception& e) { threw = std::string(e.what()).find("Empty response") != std::string::npos; }
        ASSERT_TRUE(threw);
        tokenReply = "";  // refresh with no answer
        ASSERT_TRUE(!c.refreshToken());  // no refresh token: nothing to do
    }
    return true;
}

struct OAuthTestRegistrar {
    OAuthTestRegistrar() {
        add_test_case("OAuth_UrlHelpersAndCallbackPort", OAuth_UrlHelpersAndCallbackPort);
        add_test_case("OAuth_HttpClient", OAuth_HttpClient);
        add_test_case("OAuth_SignInCallModelRefreshLogout", OAuth_SignInCallModelRefreshLogout);
        add_test_case("OAuth_SignInFailures", OAuth_SignInFailures);
    }
};
static OAuthTestRegistrar oauth_registrar_instance;
