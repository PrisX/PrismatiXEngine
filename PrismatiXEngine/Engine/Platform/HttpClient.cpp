#include "Engine/Platform/HttpClient.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <unordered_map>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#include <nlohmann/json.hpp>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace px::platform {
namespace {

#if defined(__EMSCRIPTEN__)

// The browser's fetch, which also applies the page's CORS rules: a server
// must allow the game's origin. Results wait in Module.pxHttp until polled.
EM_JS(void, PxHttpStart, (int id, const char* url, const char* method, const char* headers,
                          const void* body, int length, int timeoutSeconds, int maxBody), {
    const requests = (Module.pxHttp = Module.pxHttp || new Map());
    const entry = {done: false, status: 0, body: new Uint8Array(0), type: "", error: ""};
    requests.set(id, entry);
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), timeoutSeconds * 1000);
    const init = {method: UTF8ToString(method), headers: JSON.parse(UTF8ToString(headers)),
                  signal: controller.signal, credentials: "omit"};
    if (length > 0) init.body = HEAPU8.slice(body, body + length);
    fetch(UTF8ToString(url), init).then(async (response) => {
        const bytes = new Uint8Array(await response.arrayBuffer());
        if (bytes.length > maxBody) throw new Error("the answer is larger than " + maxBody + " bytes");
        entry.status = response.status;
        entry.body = bytes;
        entry.type = response.headers.get("content-type") || "";
    }).catch((error) => {
        entry.error = controller.signal.aborted ? "no answer within " + timeoutSeconds + " s"
                                                : String((error && error.message) || error || "network error");
    }).finally(() => { clearTimeout(timer); entry.done = true; });
});
EM_JS(int, PxHttpDone, (int id), {
    const entry = Module.pxHttp && Module.pxHttp.get(id);
    return entry && entry.done ? 1 : 0;
});
EM_JS(int, PxHttpStatus, (int id), { return Module.pxHttp.get(id).status; });
EM_JS(int, PxHttpBodyLength, (int id), { return Module.pxHttp.get(id).body.length; });
EM_JS(void, PxHttpCopyBody, (int id, void* output), { HEAPU8.set(Module.pxHttp.get(id).body, output); });
EM_JS(char*, PxHttpText, (int id, int which), {
    const entry = Module.pxHttp.get(id);
    return stringToNewUTF8(which === 0 ? entry.type : entry.error);
});
EM_JS(void, PxHttpForget, (int id), { Module.pxHttp.delete(id); });

class WebHttpClient final : public HttpClient {
public:
    std::uint64_t Start(HttpRequest request) override {
        const int id = ++m_next;
        nlohmann::json headers = nlohmann::json::object();
        for (const auto& [name, value] : request.headers) headers[name] = value;
        PxHttpStart(id, request.url.c_str(), request.method.c_str(), headers.dump().c_str(),
                    request.body.data(), static_cast<int>(request.body.size()), kTimeoutSeconds,
                    static_cast<int>(kMaxBody));
        return static_cast<std::uint64_t>(id);
    }

    std::optional<HttpResponse> Poll(const std::uint64_t handle) override {
        const int id = static_cast<int>(handle);
        if (!PxHttpDone(id)) return std::nullopt;
        HttpResponse response;
        response.status = PxHttpStatus(id);
        response.body.resize(static_cast<std::size_t>(PxHttpBodyLength(id)));
        if (!response.body.empty()) PxHttpCopyBody(id, response.body.data());
        for (const int which : {0, 1}) {
            char* text = PxHttpText(id, which);
            (which == 0 ? response.contentType : response.error) = text ? text : "";
            std::free(text);
        }
        PxHttpForget(id);
        return response;
    }

private:
    int m_next = 0;
};

#elif defined(_WIN32)

std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(std::max(size, 0)), L'\0');
    if (size > 0)
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

std::string Narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                         nullptr, nullptr);
    std::string narrow(static_cast<std::size_t>(std::max(size, 0)), '\0');
    if (size > 0)
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), narrow.data(), size, nullptr,
                            nullptr);
    return narrow;
}

struct WinHandle {
    HINTERNET handle = nullptr;
    ~WinHandle() { if (handle) WinHttpCloseHandle(handle); }
};

std::string WinError(const char* step) {
    return std::string(step) + " failed (WinHTTP error " + std::to_string(GetLastError()) + ")";
}

HttpResponse Perform(const HttpRequest& request) {
    HttpResponse response;
    const std::wstring url = Wide(request.url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwSchemeLength = parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength =
        static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        response.error = "the address is not a URL";
        return response;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    if (path.empty()) path = L"/";
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;

    WinHandle session{WinHttpOpen(L"PrismatiX", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.handle) {
        response.error = WinError("opening a connection");
        return response;
    }
    const int timeout = HttpClient::kTimeoutSeconds * 1000;
    WinHttpSetTimeouts(session.handle, timeout, timeout, timeout, timeout);
    WinHandle connection{WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0)};
    if (!connection.handle) {
        response.error = WinError("connecting");
        return response;
    }
    WinHandle call{WinHttpOpenRequest(connection.handle, Wide(request.method).c_str(), path.c_str(), nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      secure ? WINHTTP_FLAG_SECURE : 0)};
    if (!call.handle) {
        response.error = WinError("opening the request");
        return response;
    }
    // Never sends the player's Windows credentials or cookies.
    DWORD noLogon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    WinHttpSetOption(call.handle, WINHTTP_OPTION_AUTOLOGON_POLICY, &noLogon, sizeof(noLogon));
    DWORD noCookies = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(call.handle, WINHTTP_OPTION_DISABLE_FEATURE, &noCookies, sizeof(noCookies));
    std::wstring headers;
    for (const auto& [name, value] : request.headers) headers += Wide(name) + L": " + Wide(value) + L"\r\n";
    if (!WinHttpSendRequest(call.handle, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                            headers.empty() ? 0 : static_cast<DWORD>(-1),
                            request.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(request.body.data()),
                            static_cast<DWORD>(request.body.size()), static_cast<DWORD>(request.body.size()), 0) ||
        !WinHttpReceiveResponse(call.handle, nullptr)) {
        response.error = GetLastError() == ERROR_WINHTTP_TIMEOUT
                             ? "no answer within " + std::to_string(HttpClient::kTimeoutSeconds) + " s"
                             : WinError("sending the request");
        return response;
    }
    DWORD status = 0;
    DWORD size = sizeof(status);
    WinHttpQueryHeaders(call.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    DWORD typeSize = 0;
    WinHttpQueryHeaders(call.handle, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &typeSize,
                        WINHTTP_NO_HEADER_INDEX);
    if (typeSize > 0) {
        std::wstring type(typeSize / sizeof(wchar_t), L'\0');
        if (WinHttpQueryHeaders(call.handle, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, type.data(),
                                &typeSize, WINHTTP_NO_HEADER_INDEX)) {
            type.resize(typeSize / sizeof(wchar_t));
            response.contentType = Narrow(type);
        }
    }
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(call.handle, &available)) {
            response.error = WinError("reading the answer");
            return response;
        }
        if (available == 0) break;
        if (response.body.size() + available > HttpClient::kMaxBody) {
            response.body.clear();
            response.error = "the answer is larger than " + std::to_string(HttpClient::kMaxBody) + " bytes";
            return response;
        }
        const std::size_t at = response.body.size();
        response.body.resize(at + available);
        DWORD read = 0;
        if (!WinHttpReadData(call.handle, response.body.data() + at, available, &read)) {
            response.error = WinError("reading the answer");
            return response;
        }
        response.body.resize(at + read);
    }
    response.status = static_cast<int>(status);
    return response;
}

// Each request on a thread of its own; the results outlive the client, so a
// game that quits mid-request does not wait for it.
class WinHttpClient final : public HttpClient {
public:
    std::uint64_t Start(HttpRequest request) override {
        const std::uint64_t handle = ++m_next;
        {
            std::lock_guard lock(m_shared->mutex);
            m_shared->results.emplace(handle, std::nullopt);
        }
        std::thread([shared = m_shared, handle, request = std::move(request)] {
            HttpResponse response = Perform(request);
            std::lock_guard lock(shared->mutex);
            if (const auto found = shared->results.find(handle); found != shared->results.end())
                found->second = std::move(response);
        }).detach();
        return handle;
    }

    std::optional<HttpResponse> Poll(const std::uint64_t handle) override {
        std::lock_guard lock(m_shared->mutex);
        const auto found = m_shared->results.find(handle);
        if (found == m_shared->results.end())
            return HttpResponse{.error = "the request was forgotten"};
        if (!found->second) return std::nullopt;
        HttpResponse response = std::move(*found->second);
        m_shared->results.erase(found);
        return response;
    }

private:
    struct Shared {
        std::mutex mutex;
        std::unordered_map<std::uint64_t, std::optional<HttpResponse>> results;
    };
    std::shared_ptr<Shared> m_shared = std::make_shared<Shared>();
    std::uint64_t m_next = 0;
};

#else

class UnavailableHttpClient final : public HttpClient {
public:
    std::uint64_t Start(HttpRequest) override { return 0; }
    std::optional<HttpResponse> Poll(std::uint64_t) override {
        return HttpResponse{.error = Unavailable()};
    }
    [[nodiscard]] std::string Unavailable() const override {
        return "ctx.net.fetch is not available on this platform yet (Windows and the Web Player have it)";
    }
};

#endif

}  // namespace

std::unique_ptr<HttpClient> CreatePlatformHttpClient() {
#if defined(__EMSCRIPTEN__)
    return std::make_unique<WebHttpClient>();
#elif defined(_WIN32)
    return std::make_unique<WinHttpClient>();
#else
    return std::make_unique<UnavailableHttpClient>();
#endif
}

}  // namespace px::platform
