#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// A newline-delimited text server on a loopback TCP port, for the Player's
// two local channels: the QA IPC of PrismatiXPlayerQA (QaIpc.h) and the
// development session of `prismatix run --dev` (DevSession.h). It never
// listens on another interface: only 127.0.0.1, localhost and [::1] are
// accepted. One client is served at a time; the socket thread only queues
// complete lines and wakes the frame loop, and the Player answers them on
// its main thread. Lines longer than 16 MiB close the connection.
//
// Desktop builds only; elsewhere (Web, Android, iOS) Start always fails.
namespace px::player {

class LoopbackLineServer {
public:
    struct Request {
        std::uint64_t connection = 0;
        std::string line;
    };

    ~LoopbackLineServer();
    // Binds a loopback endpoint ("127.0.0.1:0" picks a free port) and starts
    // the socket thread.
    static std::unique_ptr<LoopbackLineServer> Start(std::string_view endpoint,
                                                     std::string& error);
    [[nodiscard]] std::uint16_t Port() const { return m_port; }
    [[nodiscard]] std::vector<Request> TakeRequests();
    // Sends one response line to a connection; ignored once it has closed.
    void Send(std::uint64_t connection, const std::string& line);
    // Closes a connection (a client that failed to authenticate); later
    // lines it already sent are dropped.
    void Disconnect(std::uint64_t connection);

private:
    LoopbackLineServer() = default;
    void Serve();

    std::intptr_t m_listener = -1;
    std::intptr_t m_client = -1;
    std::uint64_t m_connection = 0;
    std::uint16_t m_port = 0;
    std::atomic<bool> m_stopping{false};
    std::atomic<std::uint64_t> m_dropped{0};
    std::mutex m_mutex;
    std::mutex m_sendMutex;
    std::deque<Request> m_requests;
    std::thread m_thread;
};

}  // namespace px::player
