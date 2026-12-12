#include "Applications/Player/DevSession.h"

#include "Engine/Support/Logger.h"
#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

#if defined(__EMSCRIPTEN__) || defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define PRISMATIX_DEV_SESSION 0
#else
#define PRISMATIX_DEV_SESSION 1
#endif

namespace px::player {

namespace {
#if PRISMATIX_DEV_SESSION
bool SDLCALL WatchClose(void* userdata, SDL_Event* event);
#endif
std::uint64_t ProcessId() {
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return static_cast<std::uint64_t>(getpid());
#endif
}
}  // namespace

bool DevSessionTokenValid(const std::string_view token) {
    return token.size() >= 32 && token.size() <= 256 &&
           std::ranges::all_of(token, [](const unsigned char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_';
           });
}

bool DevSessionTokenMatches(const std::string_view expected, const std::string_view given) {
    unsigned char difference = expected.size() == given.size() ? 0 : 1;
    for (std::size_t index = 0; index < expected.size(); ++index)
        difference |= static_cast<unsigned char>(
            expected[index] ^ (index < given.size() ? given[index] : '\0'));
    return difference == 0;
}

DevSession::~DevSession() {
#if PRISMATIX_DEV_SESSION
    if (m_watchingClose) SDL_RemoveEventWatch(&WatchClose, this);
#endif
}

std::uint16_t DevSession::Port() const { return m_server ? m_server->Port() : 0; }

std::unique_ptr<DevSession> DevSession::Start(std::string token, std::string& error) {
#if PRISMATIX_DEV_SESSION
    if (!DevSessionTokenValid(token)) {
        error = "the session token must be 32 to 256 letters, digits, '-' or '_'";
        return nullptr;
    }
    auto server = LoopbackLineServer::Start("127.0.0.1:0", error);
    if (!server) return nullptr;
    std::unique_ptr<DevSession> session(new DevSession());
    session->m_server = std::move(server);
    session->m_token = std::move(token);
    return session;
#else
    (void)token;
    error = "development sessions are not available on this platform";
    return nullptr;
#endif
}

std::unique_ptr<DevSession> DevSession::StartFromEnvironment(const bool developmentPackage) {
#if PRISMATIX_DEV_SESSION
    const char* portFile = SDL_getenv("PRISMATIX_DEV_SESSION");
    if (!portFile || !*portFile) return nullptr;
    const std::string target = portFile;
    const char* tokenValue = SDL_getenv("PRISMATIX_DEV_SESSION_TOKEN");
    std::string token = tokenValue ? tokenValue : "";
    // Native extensions and anything they start do not inherit the secret.
    SDL_unsetenv_unsafe("PRISMATIX_DEV_SESSION_TOKEN");
    if (!developmentPackage) {
        PX_LOG_WARN("PRISMATIX_DEV_SESSION is ignored: this is not a development Play package");
        return nullptr;
    }
    std::string error;
    auto session = Start(std::move(token), error);
    if (!session) {
        PX_LOG_WARN("Development session could not start: {}", error);
        return nullptr;
    }
    const char* keep = SDL_getenv("PRISMATIX_DEV_SESSION_KEEP");
    session->m_keepWarm = keep && std::string_view(keep) == "1";
    if (session->m_keepWarm) session->WatchWindowClose();
    // Written beside the target and renamed, so a reader never sees a
    // partial file.
    const std::filesystem::path path = PathFromUtf8(target);
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream << nlohmann::json{{"format", "PrismatiXDevSession"}, {"port", session->Port()},
                                 {"pid", ProcessId()}}
                      .dump();
    }
    std::error_code renamed;
    std::filesystem::rename(temporary, path, renamed);
    if (renamed) {
        PX_LOG_WARN("Development session could not write {}: {}", target, renamed.message());
        return nullptr;
    }
    PX_LOG_INFO("Development session listening on 127.0.0.1:{} keepWarm={}", session->Port(),
                session->m_keepWarm);
    // Breakpoints from the start: bound when the story loads, so one on its
    // first line stops there.
    if (const char* debugFile = SDL_getenv("PRISMATIX_DEV_DEBUG"); debugFile && *debugFile) {
        std::ifstream stream(PathFromUtf8(debugFile), std::ios::binary);
        const auto requests = nlohmann::json::parse(stream, nullptr, false);
        if (!requests.is_array() || requests.size() > 64) {
            PX_LOG_WARN("PRISMATIX_DEV_DEBUG is not an array of Story debug requests: {}", debugFile);
        } else {
            for (const auto& response : session->ApplyDebugRequests(requests))
                if (!response.value("ok", false))
                    PX_LOG_WARN("Development session debug request failed: {}", response.dump());
        }
    }
    return session;
#else
    (void)developmentPackage;
    return nullptr;
#endif
}

void DevSession::WatchWindowClose() {
#if PRISMATIX_DEV_SESSION
    // The close button hides the game instead of ending it; SDL then sends
    // no quit event for the last window.
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    m_watchingClose = SDL_AddEventWatch(&WatchClose, this);
#endif
}

#if PRISMATIX_DEV_SESSION
namespace {
bool SDLCALL WatchClose(void* userdata, SDL_Event* event) {
    if (event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        static_cast<DevSession*>(userdata)->NoteCloseRequest();
    return true;
}
}  // namespace
#endif

std::vector<DevSession::Request> DevSession::TakeRequests() {
    std::vector<Request> accepted;
    if (!m_server) return accepted;
    // A connection closed for a bad line loses the lines that came after it.
    std::vector<std::uint64_t> dropped;
    for (auto& raw : m_server->TakeRequests()) {
        if (std::ranges::find(dropped, raw.connection) != dropped.end()) continue;
        const auto json = nlohmann::json::parse(raw.line, nullptr, false);
        // Not a JSON object: not a client of this protocol (a web page's
        // HTTP request, a port scanner). Drop it without an answer.
        if (!json.is_object()) {
            PX_LOG_WARN("Development session closed a connection that sent no JSON request");
            m_server->Disconnect(raw.connection);
            dropped.push_back(raw.connection);
            continue;
        }
        Request request{.connection = raw.connection,
                        .id = json.contains("id") ? json["id"] : nlohmann::json(),
                        .op = json.value("op", std::string{}),
                        .body = json};
        const auto token = json.find("token");
        if (token == json.end() || !token->is_string() ||
            !DevSessionTokenMatches(m_token, token->get_ref<const std::string&>())) {
            PX_LOG_WARN("Development session refused a request without its token");
            Fail(request, "PXPLAYER5041", "the request does not carry this session's token");
            m_server->Disconnect(raw.connection);
            dropped.push_back(raw.connection);
            continue;
        }
        request.body.erase("token");
        if (request.op.empty()) {
            Fail(request, "PXPLAYER5042", "the request names no op");
            continue;
        }
        accepted.push_back(std::move(request));
    }
    return accepted;
}

debug::StoryDebugger& DevSession::StoryDebugger() {
    if (!m_storyDebugger) m_storyDebugger = std::make_unique<debug::StoryDebugger>();
    return *m_storyDebugger;
}

nlohmann::json DevSession::ApplyDebugRequests(const nlohmann::json& requests) {
    nlohmann::json responses = nlohmann::json::array();
    if (!requests.is_array()) return responses;
    auto& debugger = StoryDebugger();
    for (const auto& request : requests) responses.push_back(debugger.Handle(request));
    return responses;
}

void DevSession::WaitForDebugEvents(Request request, const std::uint64_t nowMs) {
    std::uint64_t timeout = 25'000;
    if (const auto given = request.body.find("timeoutMs"); given != request.body.end()) {
        if (!given->is_number_unsigned() || given->get<std::uint64_t>() > 60'000) {
            Fail(request, "PXPLAYER5042", "timeoutMs is a whole number of milliseconds up to 60000");
            return;
        }
        timeout = given->get<std::uint64_t>();
    }
    if (m_debugWait) Reply(*m_debugWait, {{"events", nlohmann::json::array()}, {"replaced", true}});
    m_debugWait = std::move(request);
    m_debugWaitDeadline = nowMs + timeout;
    ServeDebugWait(nowMs);
}

void DevSession::ServeDebugWait(const std::uint64_t nowMs) {
    if (!m_debugWait) return;
    nlohmann::json events = nlohmann::json::array();
    if (m_storyDebugger)
        for (auto& event : m_storyDebugger->TakeEvents()) events.push_back(std::move(event));
    if (events.empty() && nowMs < m_debugWaitDeadline) return;
    nlohmann::json result{{"events", std::move(events)}};
    if (result["events"].empty()) result["timedOut"] = true;
    Reply(*m_debugWait, std::move(result));
    m_debugWait.reset();
}

void DevSession::Reply(const Request& request, nlohmann::json result) {
    if (!m_server) return;
    m_server->Send(request.connection,
                   nlohmann::json{{"id", request.id}, {"ok", true}, {"result", std::move(result)}}.dump());
}

void DevSession::Fail(const Request& request, const std::string& code, const std::string& message) {
    if (!m_server) return;
    m_server->Send(request.connection,
                   nlohmann::json{{"id", request.id},
                                  {"ok", false},
                                  {"error", {{"code", code}, {"message", message}}}}
                       .dump());
}

}  // namespace px::player
