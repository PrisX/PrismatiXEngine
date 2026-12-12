// The development session of `prismatix run --dev` (Applications/Player/
// DevSession.h): it opens only for a development package with a valid
// secret, and answers only requests that carry that secret.

#include "Applications/Player/DevSession.h"
#include "Tests/TestSupport/TestHarness.h"

#include <SDL3/SDL.h>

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
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using px::player::DevSession;

const std::string kToken = "0123456789abcdefghijklmnopqrstuvwxyz-_ABCDEF";

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
void Close(const Socket socket) { closesocket(socket); }
#else
using Socket = int;
constexpr Socket kNoSocket = -1;
void Close(const Socket socket) { ::close(socket); }
#endif

// A loopback client of the session's port.
class Client {
public:
    explicit Client(const std::uint16_t port) {
        m_socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(port);
        if (m_socket != kNoSocket &&
            ::connect(m_socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
            Close(m_socket);
            m_socket = kNoSocket;
        }
    }
    ~Client() {
        if (m_socket != kNoSocket) Close(m_socket);
    }
    [[nodiscard]] bool Connected() const { return m_socket != kNoSocket; }
    void Send(const std::string& line) {
        const std::string payload = line + "\n";
        (void)::send(m_socket, payload.data(), static_cast<int>(payload.size()), 0);
    }
    // One response line, or nullopt when the connection closed (or nothing
    // came within the time limit).
    std::optional<std::string> Line(DevSession& session, const int timeoutMs = 3000) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            if (const auto newline = m_buffer.find('\n'); newline != std::string::npos) {
                std::string line = m_buffer.substr(0, newline);
                m_buffer.erase(0, newline + 1);
                return line;
            }
            // The session answers on the frame loop's thread: pump it.
            for (auto& request : session.TakeRequests()) m_accepted.push_back(std::move(request));
#if defined(_WIN32)
            WSAPOLLFD entry{m_socket, POLLRDNORM, 0};
            const int ready = WSAPoll(&entry, 1, 20);
#else
            pollfd entry{m_socket, POLLIN, 0};
            const int ready = ::poll(&entry, 1, 20);
#endif
            if (ready <= 0) continue;
            char chunk[4096];
            const auto received = ::recv(m_socket, chunk, sizeof(chunk), 0);
            if (received <= 0) return std::nullopt;
            m_buffer.append(chunk, static_cast<std::size_t>(received));
        }
        return std::nullopt;
    }
    std::vector<DevSession::Request>& Accepted() { return m_accepted; }

private:
    Socket m_socket = kNoSocket;
    std::string m_buffer;
    std::vector<DevSession::Request> m_accepted;
};

std::vector<DevSession::Request> WaitForRequests(DevSession& session, const std::size_t count) {
    std::vector<DevSession::Request> requests;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (requests.size() < count && std::chrono::steady_clock::now() < deadline) {
        for (auto& request : session.TakeRequests()) requests.push_back(std::move(request));
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return requests;
}

void SetEnvironment(const char* name, const char* value) {
    if (value) SDL_setenv_unsafe(name, value, 1);
    else SDL_unsetenv_unsafe(name);
}

}  // namespace

int main() {
    px::test::Suite suite("PlayerDevSession");

    suite.Run("TheSecretIsLongAndPlain", [&] {
        suite.Expect(px::player::DevSessionTokenValid(kToken), "44 URL-safe characters");
        suite.Expect(px::player::DevSessionTokenValid(std::string(32, 'a')), "32 is enough");
        suite.Expect(!px::player::DevSessionTokenValid(std::string(31, 'a')), "31 is too short");
        suite.Expect(!px::player::DevSessionTokenValid(std::string(257, 'a')), "257 is too long");
        suite.Expect(!px::player::DevSessionTokenValid(std::string(40, 'a') + "/"), "no other characters");
        suite.Expect(px::player::DevSessionTokenMatches(kToken, kToken), "the same secret");
        suite.Expect(!px::player::DevSessionTokenMatches(kToken, kToken + "x"), "a longer one");
        suite.Expect(!px::player::DevSessionTokenMatches(kToken, kToken.substr(1)), "a shorter one");
        suite.Expect(!px::player::DevSessionTokenMatches(kToken, ""), "none");
    });

    suite.Run("OnlyADevelopmentPackageOpensASession", [&] {
        const auto portFile = std::filesystem::temp_directory_path() /
                              ("prismatix-dev-session-" + px::test::ProcessSuffix() + ".json");
        std::filesystem::remove(portFile);
        const std::string portPath = portFile.string();
        // Nothing asked for: nothing opens.
        SetEnvironment("PRISMATIX_DEV_SESSION", nullptr);
        suite.Expect(!DevSession::StartFromEnvironment(true), "no PRISMATIX_DEV_SESSION");
        // A shipped game (no looseContent) ignores the environment, and the
        // secret does not stay in it.
        SetEnvironment("PRISMATIX_DEV_SESSION", portPath.c_str());
        SetEnvironment("PRISMATIX_DEV_SESSION_TOKEN", kToken.c_str());
        suite.Expect(!DevSession::StartFromEnvironment(false), "a package that is not a development one");
        suite.Expect(SDL_getenv("PRISMATIX_DEV_SESSION_TOKEN") == nullptr, "the token was removed");
        suite.Expect(!std::filesystem::exists(portFile), "no port was written");
        // A development package with a weak secret does not open either.
        SetEnvironment("PRISMATIX_DEV_SESSION_TOKEN", "short");
        suite.Expect(!DevSession::StartFromEnvironment(true), "a token that is too short");
        // With both, it listens and writes its port.
        SetEnvironment("PRISMATIX_DEV_SESSION_TOKEN", kToken.c_str());
        const auto session = DevSession::StartFromEnvironment(true);
        suite.Require(session != nullptr, "a development package with a valid token");
        suite.Expect(session->Port() != 0, "a port was chosen");
        std::ifstream file(portFile);
        const auto written = nlohmann::json::parse(file, nullptr, false);
        suite.Expect(written.is_object() && written.value("port", 0) == session->Port(),
                     "the port file names the port", written.dump());
        suite.Expect(!session->KeepWarm(), "the close button quits unless asked otherwise");
        file.close();
        std::filesystem::remove(portFile);
        SetEnvironment("PRISMATIX_DEV_SESSION", nullptr);
    });

    suite.Run("RequestsWithoutTheSecretAreRefusedAndDisconnected", [&] {
        std::string error;
        const auto session = DevSession::Start(kToken, error);
        suite.Require(session != nullptr, "the session starts", error);
        {
            Client client(session->Port());
            suite.Require(client.Connected(), "a loopback client connects");
            client.Send(R"({"id": 1, "op": "reload"})");
            const auto answer = client.Line(*session);
            suite.Require(answer.has_value(), "a refusal is answered");
            const auto json = nlohmann::json::parse(*answer, nullptr, false);
            suite.Expect(json.value("ok", true) == false, "not ok", *answer);
            suite.Expect(json["error"].value("code", "") == "PXPLAYER5041", "PXPLAYER5041", *answer);
            suite.Expect(!client.Line(*session, 1000).has_value(), "then the connection is closed");
            suite.Expect(client.Accepted().empty(), "nothing reached the Player");
        }
        {
            Client client(session->Port());
            client.Send(R"({"id": 2, "op": "quit", "token": "0123456789abcdefghijklmnopqrstuvwxyz-_ABCDEX"})");
            const auto answer = client.Line(*session);
            suite.Expect(answer && answer->find("PXPLAYER5041") != std::string::npos, "a wrong secret is refused");
            suite.Expect(client.Accepted().empty(), "nothing reached the Player");
        }
        {
            // A web page can send an HTTP request to a loopback port; it is
            // not a JSON object, so it is dropped without an answer.
            Client client(session->Port());
            client.Send("POST / HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 2\r\n\r\n{}");
            suite.Expect(!client.Line(*session, 1000).has_value(), "the connection is closed unanswered");
            suite.Expect(client.Accepted().empty(), "nothing reached the Player");
        }
    });

    suite.Run("RequestsWithTheSecretReachThePlayerWithoutIt", [&] {
        std::string error;
        const auto session = DevSession::Start(kToken, error);
        suite.Require(session != nullptr, "the session starts", error);
        Client client(session->Port());
        suite.Require(client.Connected(), "a loopback client connects");
        client.Send(nlohmann::json{{"id", 7}, {"op", "reload"}, {"token", kToken},
                                   {"start", {{"operation", "op-1"}, {"attempts", nlohmann::json::array()}}}}
                        .dump());
        client.Send(nlohmann::json{{"id", 8}, {"token", kToken}}.dump());
        auto requests = WaitForRequests(*session, 1);
        suite.Require(requests.size() == 1, "one request with an op came through");
        suite.Expect(requests[0].op == "reload", "its op");
        suite.Expect(requests[0].id == 7, "its id");
        suite.Expect(!requests[0].body.contains("token"), "the secret is not passed on");
        suite.Expect(requests[0].body["start"].value("operation", "") == "op-1", "its body");
        session->Reply(requests[0], {{"reached", true}});
        // The two answers, in whichever order the frame loop gave them.
        std::string answers;
        for (int index = 0; index < 2; ++index) answers += client.Line(*session).value_or("") + '\n';
        suite.Expect(answers.find("PXPLAYER5042") != std::string::npos,
                     "a request without an op is answered with PXPLAYER5042", answers);
        bool replied = false;
        std::istringstream lines(answers);
        for (std::string line; std::getline(lines, line);) {
            const auto json = nlohmann::json::parse(line, nullptr, false);
            if (json.is_object() && json.value("id", 0) == 7)
                replied = json.value("ok", false) && json["result"].value("reached", false);
        }
        suite.Expect(replied, "the reply carries the request's id and result", answers);
    });

    suite.Run("DebugEventsWaitsAndTimesOut", [&] {
        std::string error;
        const auto session = DevSession::Start(kToken, error);
        suite.Require(session != nullptr, "the session starts", error);
        Client client(session->Port());
        suite.Require(client.Connected(), "a loopback client connects");
        client.Send(nlohmann::json{{"id", 1}, {"op", "debugEvents"}, {"timeoutMs", 60'001}, {"token", kToken}}.dump());
        client.Send(nlohmann::json{{"id", 2}, {"op", "debugEvents"}, {"timeoutMs", 5'000}, {"token", kToken}}.dump());
        client.Send(nlohmann::json{{"id", 3}, {"op", "debugEvents"}, {"timeoutMs", 150}, {"token", kToken}}.dump());
        auto requests = WaitForRequests(*session, 3);
        suite.Require(requests.size() == 3, "three waits came through");
        const std::uint64_t start = SDL_GetTicks();
        for (auto& request : requests) session->WaitForDebugEvents(std::move(request), start);
        std::vector<nlohmann::json> answers;
        for (int index = 0; index < 2; ++index)
            answers.push_back(nlohmann::json::parse(client.Line(*session).value_or("null"), nullptr, false));
        suite.Expect(answers[0].value("id", 0) == 1 && answers[0]["error"].value("code", "") == "PXPLAYER5042",
                     "a wait longer than a minute is refused", answers[0].dump());
        suite.Expect(answers[1].value("id", 0) == 2 && answers[1]["result"].value("replaced", false) &&
                         answers[1]["result"]["events"].empty(),
                     "a newer wait answers the older one with no events", answers[1].dump());
        // Nothing happens: the last wait is answered when its time is up.
        session->ServeDebugWait(start + 100);
        suite.Expect(!client.Line(*session, 200).has_value(), "not before its time");
        session->ServeDebugWait(start + 150);
        const auto timedOut = nlohmann::json::parse(client.Line(*session).value_or("null"), nullptr, false);
        suite.Expect(timedOut.value("id", 0) == 3 && timedOut["result"].value("timedOut", false) &&
                         timedOut["result"]["events"].empty(),
                     "then with timedOut", timedOut.dump());
    });

    suite.Run("BreakpointsFromTheStart", [&] {
        // PRISMATIX_DEV_DEBUG: debug requests applied before there is a game,
        // kept for the story (StoryDebuggerTests shows them binding to it).
        const auto debugFile = std::filesystem::temp_directory_path() /
                               ("prismatix-dev-debug-" + px::test::ProcessSuffix() + ".json");
        const auto portFile = std::filesystem::temp_directory_path() /
                              ("prismatix-dev-session-debug-" + px::test::ProcessSuffix() + ".json");
        {
            std::ofstream out(debugFile, std::ios::binary);
            out << R"([{"command": "setBreakpoints", "breakpoints": [{"file": "Story/main.pxstory", "line": 1}]},
                       {"command": "setWatches", "watches": ["gold"]}])";
        }
        const std::string debugPath = debugFile.string();
        const std::string portPath = portFile.string();
        SetEnvironment("PRISMATIX_DEV_SESSION", portPath.c_str());
        SetEnvironment("PRISMATIX_DEV_SESSION_TOKEN", kToken.c_str());
        SetEnvironment("PRISMATIX_DEV_DEBUG", debugPath.c_str());
        const auto session = DevSession::StartFromEnvironment(true);
        suite.Require(session != nullptr, "the session starts");
        suite.Require(session->StoryDebuggerIfAny() != nullptr, "the debug file made a debugger");
        const auto state = session->StoryDebugger().Handle({{"command", "state"}});
        const auto& breakpoints = state["breakpoints"];
        suite.Expect(breakpoints.is_array() && breakpoints.size() == 1 && breakpoints[0].value("pending", false) &&
                         breakpoints[0].value("file", "") == "Story/main.pxstory" && breakpoints[0].value("line", 0) == 1 &&
                         state.value("watches", 0) == 1 && state.value("vmState", "") == "notLoaded",
                     "its breakpoint and watch wait for the story", state.dump());
        SetEnvironment("PRISMATIX_DEV_SESSION", nullptr);
        SetEnvironment("PRISMATIX_DEV_DEBUG", nullptr);
        std::filesystem::remove(debugFile);
        std::filesystem::remove(portFile);
    });

    return suite.Finish();
}
