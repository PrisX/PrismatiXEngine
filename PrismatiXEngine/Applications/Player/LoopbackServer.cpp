#include "Applications/Player/LoopbackServer.h"

#if !defined(__EMSCRIPTEN__)
#define PRISMATIX_LOOPBACK_SERVER 1
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#else
#define PRISMATIX_LOOPBACK_SERVER 0
#endif

#include "Engine/Platform/FramePacer.h"

#include <array>
#include <iterator>
#include <string>

namespace px::player {

#if PRISMATIX_LOOPBACK_SERVER

namespace {

#if defined(_WIN32)
using SocketHandle = SOCKET;
constexpr SocketHandle kNoSocket = INVALID_SOCKET;
void CloseSocket(SocketHandle socket) { closesocket(socket); }
int PollOne(SocketHandle socket, int timeoutMs) {
    WSAPOLLFD entry{socket, POLLRDNORM, 0};
    return WSAPoll(&entry, 1, timeoutMs);
}
#else
using SocketHandle = int;
constexpr SocketHandle kNoSocket = -1;
void CloseSocket(SocketHandle socket) { ::close(socket); }
int PollOne(SocketHandle socket, int timeoutMs) {
    pollfd entry{socket, POLLIN, 0};
    return ::poll(&entry, 1, timeoutMs);
}
#endif

SocketHandle ToSocket(std::intptr_t value) { return static_cast<SocketHandle>(value); }
std::intptr_t FromSocket(SocketHandle socket) {
    return socket == kNoSocket ? -1 : static_cast<std::intptr_t>(socket);
}

constexpr std::size_t kMaxRequestBytes = 16u * 1024u * 1024u;

}  // namespace

std::unique_ptr<LoopbackLineServer> LoopbackLineServer::Start(const std::string_view endpoint,
                                                std::string& error) {
    const auto colon = endpoint.rfind(':');
    if (colon == std::string_view::npos) {
        error = "expected <host>:<port>";
        return nullptr;
    }
    std::string host(endpoint.substr(0, colon));
    const std::string portText(endpoint.substr(colon + 1));
    if (host.size() >= 2 && host.front() == '[' && host.back() == ']')
        host = host.substr(1, host.size() - 2);
    const bool ipv6 = host == "::1";
    if (host == "localhost") host = "127.0.0.1";
    if (host != "127.0.0.1" && !ipv6) {
        error = "only loopback hosts (127.0.0.1, localhost, [::1]) are allowed";
        return nullptr;
    }
    int port = -1;
    try { port = std::stoi(portText); } catch (...) {}
    if (port < 0 || port > 65535 || portText.empty()) {
        error = "invalid port " + portText;
        return nullptr;
    }
#if defined(_WIN32)
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        error = "WSAStartup failed";
        return nullptr;
    }
#endif
    const SocketHandle listener = ::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == kNoSocket) {
        error = "socket() failed";
        return nullptr;
    }
    sockaddr_storage storage{};
    socklen_t length = 0;
    if (ipv6) {
        auto& address = reinterpret_cast<sockaddr_in6&>(storage);
        address.sin6_family = AF_INET6;
        address.sin6_addr = in6addr_loopback;
        address.sin6_port = htons(static_cast<std::uint16_t>(port));
        length = sizeof(sockaddr_in6);
    } else {
        auto& address = reinterpret_cast<sockaddr_in&>(storage);
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<std::uint16_t>(port));
        length = sizeof(sockaddr_in);
    }
    if (::bind(listener, reinterpret_cast<sockaddr*>(&storage), length) != 0 ||
        ::listen(listener, 1) != 0) {
        CloseSocket(listener);
        error = "cannot listen on " + std::string(endpoint);
        return nullptr;
    }
    sockaddr_storage bound{};
    socklen_t boundLength = sizeof(bound);
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&bound), &boundLength);
    std::unique_ptr<LoopbackLineServer> server(new LoopbackLineServer());
    server->m_listener = FromSocket(listener);
    server->m_port = ntohs(ipv6 ? reinterpret_cast<sockaddr_in6&>(bound).sin6_port
                                : reinterpret_cast<sockaddr_in&>(bound).sin_port);
    server->m_thread = std::thread([raw = server.get()] { raw->Serve(); });
    return server;
}

LoopbackLineServer::~LoopbackLineServer() {
    m_stopping = true;
    if (m_thread.joinable()) m_thread.join();
    if (m_listener != -1) CloseSocket(ToSocket(m_listener));
#if defined(_WIN32)
    if (m_listener != -1) WSACleanup();
#endif
}

void LoopbackLineServer::Serve() {
    const SocketHandle listener = ToSocket(m_listener);
    while (!m_stopping) {
        if (PollOne(listener, 100) <= 0) continue;
        const SocketHandle client = ::accept(listener, nullptr, nullptr);
        if (client == kNoSocket) continue;
        int noDelay = 1;
        ::setsockopt(client, IPPROTO_TCP, TCP_NODELAY,
                     reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        std::uint64_t connection = 0;
        {
            const std::lock_guard lock(m_sendMutex);
            m_client = FromSocket(client);
            connection = ++m_connection;
        }
        std::string buffer;
        std::array<char, 64 * 1024> chunk{};
        while (!m_stopping) {
            const int ready = PollOne(client, 100);
            if (ready == 0) continue;
            if (ready < 0) break;
            const auto received = ::recv(client, chunk.data(), static_cast<int>(chunk.size()), 0);
            if (received <= 0) break;
            buffer.append(chunk.data(), static_cast<std::size_t>(received));
            for (auto newline = buffer.find('\n'); newline != std::string::npos;
                 newline = buffer.find('\n')) {
                std::string line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                {
                    const std::lock_guard lock(m_mutex);
                    m_requests.push_back({connection, std::move(line)});
                }
                // A Player sleeping on a still screen answers at once.
                platform::WakeFrameLoop();
            }
            if (buffer.size() > kMaxRequestBytes) break;
        }
        const std::lock_guard lock(m_sendMutex);
        CloseSocket(client);
        m_client = -1;
    }
}

std::vector<LoopbackLineServer::Request> LoopbackLineServer::TakeRequests() {
    const std::lock_guard lock(m_mutex);
    std::vector<Request> requests(std::make_move_iterator(m_requests.begin()),
                                  std::make_move_iterator(m_requests.end()));
    m_requests.clear();
    return requests;
}

void LoopbackLineServer::Send(const std::uint64_t connection, const std::string& line) {
    const std::lock_guard lock(m_sendMutex);
    if (connection != m_connection || m_client == -1) return;
    const SocketHandle client = ToSocket(m_client);
    std::string payload = line + "\n";
    std::size_t sent = 0;
    while (sent < payload.size()) {
        const auto written = ::send(client, payload.data() + sent,
                                    static_cast<int>(payload.size() - sent), 0);
        if (written <= 0) return;
        sent += static_cast<std::size_t>(written);
    }
}

void LoopbackLineServer::Disconnect(const std::uint64_t connection) {
    {
        const std::lock_guard lock(m_sendMutex);
        if (connection != m_connection || m_client == -1) return;
#if defined(_WIN32)
        ::shutdown(ToSocket(m_client), SD_BOTH);
#else
        ::shutdown(ToSocket(m_client), SHUT_RDWR);
#endif
    }
    const std::lock_guard lock(m_mutex);
    std::erase_if(m_requests, [connection](const Request& request) {
        return request.connection == connection;
    });
}


#else

LoopbackLineServer::~LoopbackLineServer() = default;
std::unique_ptr<LoopbackLineServer> LoopbackLineServer::Start(std::string_view, std::string& error) {
    error = "loopback servers are not available on this platform";
    return nullptr;
}
std::vector<LoopbackLineServer::Request> LoopbackLineServer::TakeRequests() { return {}; }
void LoopbackLineServer::Send(std::uint64_t, const std::string&) {}
void LoopbackLineServer::Disconnect(std::uint64_t) {}

#endif

}  // namespace px::player
