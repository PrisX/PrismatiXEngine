#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace px::platform {

// One request of ctx.net.fetch (the "net" capability). The script host has
// already checked the URL against the extension's declared origins.
struct HttpRequest {
    std::string url;
    std::string method = "GET";  // GET, POST, PUT, PATCH, DELETE, HEAD
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

// What came back. `error` is set when no answer arrived (no network, a
// refused connection, the time limit, a body over kMaxBody); `status` is 0
// then.
struct HttpResponse {
    int status = 0;
    std::string body;
    std::string contentType;
    std::string error;
};

// Requests run off the game thread; Poll is called once a frame from it.
class HttpClient {
public:
    static constexpr std::size_t kMaxBody = 4U * 1024U * 1024U;
    static constexpr int kTimeoutSeconds = 30;

    virtual ~HttpClient() = default;
    // A handle for Poll, or 0 when this platform has no client.
    virtual std::uint64_t Start(HttpRequest request) = 0;
    // The response once it is complete (then the handle is forgotten).
    virtual std::optional<HttpResponse> Poll(std::uint64_t handle) = 0;
    // Why Start returns 0 here; empty when requests work.
    [[nodiscard]] virtual std::string Unavailable() const { return {}; }
};

// The platform's client: WinHTTP on Windows, the browser's fetch on the Web.
// Elsewhere one whose Start returns 0 and says why.
std::unique_ptr<HttpClient> CreatePlatformHttpClient();

}  // namespace px::platform
