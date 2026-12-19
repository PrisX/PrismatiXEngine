// ctx.net.fetch (the "net" capability): only to the origins the manifest
// lists, answered through the host's HttpClient, journaled so a restored
// checkpoint resumes with the same answer without asking again, and a
// failure to reach the server is an answer, not a rejection. On Windows,
// macOS and Linux the real client also fetches from a local server.
#include "Engine/IO/VFS.h"
#include "Engine/Platform/HttpClient.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/Script/ScriptNet.h"
#include "Engine/VN/Commands/CommandRegistry.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <chrono>
#include <fstream>
#include <map>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <cstdlib>

namespace {

class FakeHttp final : public px::platform::HttpClient {
public:
    std::vector<px::platform::HttpRequest> sent;
    std::map<std::uint64_t, px::platform::HttpResponse> answers;

    std::uint64_t Start(px::platform::HttpRequest request) override {
        sent.push_back(std::move(request));
        const auto handle = static_cast<std::uint64_t>(sent.size());
        const auto& url = sent.back().url;
        answers[handle] = url.find("down") != std::string::npos
            ? px::platform::HttpResponse{.error = "refused"}
            : px::platform::HttpResponse{.status = 200, .body = R"({"top":"Aoi"})",
                                         .contentType = "application/json"};
        return handle;
    }
    std::optional<px::platform::HttpResponse> Poll(const std::uint64_t handle) override {
        if (!ready) return std::nullopt;
        const auto found = answers.find(handle);
        if (found == answers.end()) return std::nullopt;
        auto answer = found->second;
        answers.erase(found);
        return answer;
    }
    bool ready = false;
};

void WriteExtension(const std::filesystem::path& folder, const std::string& id, const std::string& capabilities,
                    const std::string& net, const std::string& script) {
    std::ofstream(folder / (id + ".js")) << script;
    std::ofstream(folder / (id + ".pxextension"))
        << R"({"format":"PrismatiXExtension","schemaRevision":1,"language":"javascript","id":")" << id
        << R"(","version":"1.0.0","requiredEngineVersion":"^0.1.0","entry":")" << id
        << R"(.js","capabilities":)" << capabilities << net
        << R"(,"safety":{"previewSafe":true,"deterministic":true,"seekSafe":false,"rollbackSafe":true},)"
        << R"("commands":[{"id":")" << id << R"(.ask","await":true,"rollback":"boundary",)"
        << R"("allowAdditionalParameters":true,"parameters":[]},{"id":")" << id
        << R"(.twice","await":true,"rollback":"boundary","allowAdditionalParameters":true,"parameters":[]}],)"
        << R"("actions":[]})";
}

std::string Text(const px::vn::VariableStore& variables, const std::string& name) {
    const auto* value = variables.GetValue(name);
    if (!value) return "<unset>";
    if (const auto* text = value->TryGet<std::string>()) return *text;
    if (const auto* integer = value->TryGet<std::int64_t>()) return std::to_string(*integer);
    if (const auto* flag = value->TryGet<bool>()) return *flag ? "true" : "false";
    return "<value>";
}

px::vn::Command Ask(const std::string& id, const std::string& url, const std::string& kind = "ask") {
    px::vn::Command command;
    command.type = id + "." + kind;
    command.sourceId = "story";
    command.operationId = "op-" + id;
    command.typedArgs["url"] = px::Variant(url);
    return command;
}

// One HTTP/1.1 answer on 127.0.0.1 at a free port, then it closes.
#if defined(_WIN32)
using Socket = SOCKET;
using AddressSize = int;
constexpr Socket kNoSocket = INVALID_SOCKET;
void CloseSocket(Socket socket) { closesocket(socket); }
#else
using Socket = int;
using AddressSize = socklen_t;
constexpr Socket kNoSocket = -1;
void CloseSocket(Socket socket) { close(socket); }
#endif

class LocalServer {
public:
    LocalServer() {
#if defined(_WIN32)
        WSADATA data{};
        WSAStartup(MAKEWORD(2, 2), &data);
#endif
        m_listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
        AddressSize size = sizeof(address);
        getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &size);
        port = ntohs(address.sin_port);
        listen(m_listener, 1);
        m_thread = std::thread([this] {
            const Socket client = accept(m_listener, nullptr, nullptr);
            if (client == kNoSocket) return;
            char buffer[4096];
            std::string request;
            while (request.find("\r\n\r\n") == std::string::npos) {
                const auto read = recv(client, buffer, sizeof(buffer), 0);
                if (read <= 0) break;
                request.append(buffer, static_cast<std::size_t>(read));
            }
            received = request;
            const std::string body = "{\"echo\":\"ok\"}";
            const std::string answer = "HTTP/1.1 201 Created\r\nContent-Type: application/json\r\nContent-Length: " +
                                       std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            send(client, answer.data(), static_cast<int>(answer.size()), 0);
#if defined(_WIN32)
            shutdown(client, SD_SEND);
#else
            shutdown(client, SHUT_WR);
#endif
            CloseSocket(client);
        });
    }
    ~LocalServer() {
#if !defined(_WIN32)
        shutdown(m_listener, SHUT_RDWR);
#endif
        CloseSocket(m_listener);
        if (m_thread.joinable()) m_thread.join();
#if defined(_WIN32)
        WSACleanup();
#endif
    }
    int port = 0;
    std::string received;

private:
    Socket m_listener = kNoSocket;
    std::thread m_thread;
};

}  // namespace

int main() {
    px::test::Suite suite("ScriptNet");

    suite.Run("an origin is a scheme, a host and a port, nothing else", [&] {
        using px::script::NetOrigin;
        suite.Expect(NetOrigin("https://Api.Example.com:443/v1?q=1") == "https://api.example.com", "https", "");
        suite.Expect(NetOrigin("https://a.example.com:8443/") == "https://a.example.com:8443", "a port", "");
        suite.Expect(NetOrigin("http://127.0.0.1:8080/x") == "http://127.0.0.1:8080", "local http", "");
        suite.Expect(!NetOrigin("http://example.com") && !NetOrigin("ftp://example.com") &&
                         !NetOrigin("https://user@example.com") && !NetOrigin("https://example.com:0") &&
                         !NetOrigin("https://exa mple.com") && !NetOrigin("https://"),
                     "http beyond this computer, other schemes, user info, bad ports and hosts are not", "");
    });

    px::test::TempDirectory temp("script-net");
    const auto extensions = temp.path / "Content" / "Extensions";
    std::filesystem::create_directories(extensions);
    const std::string script = R"js(
        Engine.RegisterCommand("ID.ask", async (args) => {
            const set = (name, value) => Engine.SetVariable(name, value, "session");
            try {
                const answer = await Engine.Fetch(args.url, {method: "POST", body: "{}",
                    headers: {"Content-Type": "application/json", "X-Game": "test"}});
                set("ID.status", answer.status);
                set("ID.ok", answer.ok);
                set("ID.text", answer.text);
                set("ID.error", answer.error);
            } catch (error) {
                set("ID.refused", error.message);
            }
        });
        Engine.RegisterCommand("ID.twice", async (args) => {
            const first = await Engine.Fetch(args.url);
            Engine.SetVariable("ID.first", first.text, "session");
            const second = await Engine.Fetch(args.url + "/2");
            Engine.SetVariable("ID.second", second.status, "session");
        });
    )js";
    const auto scriptFor = [&script](const std::string& id) {
        std::string text = script;
        for (std::size_t at = text.find("ID"); at != std::string::npos; at = text.find("ID", at + id.size()))
            text.replace(at, 2, id);
        return text;
    };
    WriteExtension(extensions, "scores", R"(["runtime","net"])",
                   R"(,"apiVersion":"0.1","net":{"origins":["https://api.example.com"]})", scriptFor("scores"));
    // apiVersion: a later release line than this Player's, or not a line, is refused.
    WriteExtension(extensions, "future", R"(["runtime"])", R"(,"apiVersion":"0.99")", scriptFor("future"));
    WriteExtension(extensions, "badapi", R"(["runtime"])", R"(,"apiVersion":"0.1.0")", scriptFor("badapi"));
    WriteExtension(extensions, "oldapi", R"(["runtime"])", R"(,"apiVersion":"0.0")", scriptFor("oldapi"));
    WriteExtension(extensions, "nonet", R"(["runtime"])", "", scriptFor("nonet"));
    WriteExtension(extensions, "halfnet", R"(["runtime","net"])", "", scriptFor("halfnet"));
    px::io::VFS vfs;
    vfs.MountDirectory(temp.path.string());

    px::vn::VariableStore variables;
    auto registry = std::make_shared<px::vn::CommandRegistry>();
    FakeHttp http;
    px::script::ScriptServices services;
    services.vfs = &vfs;
    services.variables = &variables;
    services.commands = registry;
    services.http = &http;
    px::script::ScriptHost host(services);
    const auto text = [&variables](const std::string& name) { return Text(variables, name); };

    suite.Run("the capability and its origins go together", [&] {
        suite.Expect(!host.LoadExtensionManifest("Content/Extensions/halfnet.pxextension"),
                     "net without net.origins does not load", "");
        suite.Require(host.LoadExtensionManifest("Content/Extensions/scores.pxextension"), "scores loads");
        suite.Require(host.LoadExtensionManifest("Content/Extensions/nonet.pxextension"), "nonet loads");
        suite.Expect(!host.LoadExtensionManifest("Content/Extensions/future.pxextension") &&
                         !host.LoadExtensionManifest("Content/Extensions/badapi.pxextension") &&
                         !host.LoadExtensionManifest("Content/Extensions/oldapi.pxextension"),
                     "an API line newer than the Player's, or not a line, does not load", "");
    });

    suite.Run("a declared origin is asked once, and a restored checkpoint resumes with the answer", [&] {
        suite.Require(host.InvokeCommand(Ask("scores", "https://api.example.com/top?n=1")) &&
                          host.HasPendingCommand(),
                      "the command waits for the answer");
        const auto beforeSend = host.CapturePending();
        host.Update(0.016f);
        suite.Expect(http.sent.size() == 1 && http.sent[0].method == "POST" && http.sent[0].body == "{}" &&
                         http.sent[0].headers.size() == 2,
                     "the next frame sends it as written",
                     http.sent.empty() ? "nothing" : http.sent[0].method + " " + http.sent[0].body + " " +
                         std::to_string(http.sent[0].headers.size()));
        http.ready = true;
        host.Update(0.016f);
        suite.Expect(!host.HasPendingCommand() && text("scores.status") == "200" && text("scores.ok") == "true" &&
                         text("scores.text") == R"({"top":"Aoi"})",
                     "the answer resumes the command", text("scores.text"));
        // A checkpoint taken after the answer: the journal has it.
        suite.Require(host.InvokeCommand(Ask("scores", "https://api.example.com/top?n=2")),
                      "a second request waits");
        host.Update(0.016f);
        host.Update(0.016f);
        suite.Require(!host.HasPendingCommand(), "and is answered");
        http.ready = false;
        suite.Require(host.InvokeCommand(Ask("scores", "https://api.example.com/top?n=3")), "a third waits");
        host.Update(0.016f);
        const auto sentBefore = http.sent.size();
        // Restoring the checkpoint taken before the first one was sent
        // sends it again on the next frame (nothing was answered yet).
        suite.Require(static_cast<bool>(host.RestoreCheckpoint(beforeSend, {})), "the checkpoint restores");
        host.Update(0.016f);
        suite.Expect(http.sent.size() == sentBefore + 1, "an unanswered request is sent again after a load",
                     std::to_string(http.sent.size()));
        http.ready = true;
        host.Update(0.016f);
        suite.Expect(text("scores.status") == "200", "and answered", text("scores.status"));
    });

    suite.Run("an answered request replays from the journal without the network", [&] {
        host.CancelPending();
        http.ready = false;
        suite.Require(host.InvokeCommand(Ask("scores", "https://api.example.com/journal", "twice")), "waits");
        host.Update(0.016f);
        http.ready = true;
        host.Update(0.016f);  // the first answer; the handler sends for the second
        suite.Require(host.HasPendingCommand() && text("scores.first") == R"({"top":"Aoi"})",
                      "the first answer is in and the second is awaited");
        const auto afterFirst = host.CapturePending();
        const auto sent = http.sent.size();
        http.ready = false;
        suite.Require(static_cast<bool>(host.RestoreCheckpoint(afterFirst, {})), "the checkpoint restores");
        host.Update(0.016f);
        suite.Expect(http.sent.size() == sent + 1 && http.sent.back().url.ends_with("/journal/2"),
                     "only the unanswered second request is sent; the first comes from the journal",
                     std::to_string(http.sent.size() - sent));
        http.ready = true;
        host.Update(0.016f);
        suite.Expect(!host.HasPendingCommand() && text("scores.second") == "200", "and the command ends",
                     text("scores.second"));
    });

    suite.Run("a server that cannot be reached is an answer", [&] {
        host.CancelPending();
        http.ready = true;
        suite.Require(host.InvokeCommand(Ask("scores", "https://api.example.com/down")), "waits");
        host.Update(0.016f);
        host.Update(0.016f);
        suite.Expect(text("scores.ok") == "false" && text("scores.status") == "0" && text("scores.error") == "refused",
                     "ok false, status 0 and why", text("scores.error"));
    });

    suite.Run("other origins and extensions without the capability are refused before anything is sent", [&] {
        const auto sent = http.sent.size();
        suite.Require(host.InvokeCommand(Ask("scores", "https://evil.example.net/x")), "runs");
        host.Update(0.016f);
        suite.Expect(text("scores.refused").find("not among the origins") != std::string::npos,
                     "another origin", text("scores.refused"));
        (void)host.InvokeCommand(Ask("scores", "http://api.example.com/x"));
        host.Update(0.016f);
        suite.Expect(text("scores.refused").find("https://") != std::string::npos, "plain http", text("scores.refused"));
        (void)host.InvokeCommand(Ask("nonet", "https://api.example.com/x"));
        host.Update(0.016f);
        suite.Expect(text("nonet.refused") != "<unset>", "no capability", text("nonet.refused"));
        suite.Expect(http.sent.size() == sent, "nothing was sent", std::to_string(http.sent.size()));
    });

    suite.Run("without a client (previews) the answer says so", [&] {
        px::script::ScriptServices preview = services;
        preview.http = nullptr;
        px::vn::VariableStore previewVariables;
        preview.variables = &previewVariables;
        preview.commands = std::make_shared<px::vn::CommandRegistry>();
        px::script::ScriptHost previewHost(preview);
        suite.Require(previewHost.LoadExtensionManifest("Content/Extensions/scores.pxextension"), "loads");
        suite.Require(previewHost.InvokeCommand(Ask("scores", "https://api.example.com/x")), "runs");
        previewHost.Update(0.016f);
        previewHost.Update(0.016f);
        suite.Expect(Text(previewVariables, "scores.error").find("not available") != std::string::npos,
                     "not available here", Text(previewVariables, "scores.error"));
    });

    suite.Run("the platform client fetches from a local server", [&] {
        auto client = px::platform::CreatePlatformHttpClient();
#if defined(__linux__)
        if (!client->Unavailable().empty()) {
            // Linux without libcurl: the answer says what is missing. CI
            // runners have it, so there the client must work.
            suite.Expect(client->Unavailable().find("libcurl") != std::string::npos && !std::getenv("CI"),
                         "only a computer without libcurl has no client, and it says so", client->Unavailable());
            return;
        }
#else
        suite.Require(client->Unavailable().empty(), "this platform has a client");
#endif
        LocalServer server;
        const auto handle = client->Start({.url = "http://127.0.0.1:" + std::to_string(server.port) + "/score",
                                           .method = "POST", .headers = {{"X-Game", "test"}}, .body = "{\"n\":1}"});
        suite.Require(handle != 0, "the request starts");
        std::optional<px::platform::HttpResponse> answer;
        for (int frame = 0; frame < 1000 && !answer; ++frame) {
            answer = client->Poll(handle);
            if (!answer) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        suite.Require(answer.has_value(), "an answer within 10 s");
        suite.Expect(answer->status == 201 && answer->body == "{\"echo\":\"ok\"}" &&
                         answer->contentType == "application/json" && answer->error.empty(),
                     "status, body and type", answer->error + " " + std::to_string(answer->status));
        std::string lowered = server.received;
        for (char& character : lowered)
            if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
        suite.Expect(server.received.starts_with("POST /score HTTP/1.1") &&
                         lowered.find("x-game: test") != std::string::npos &&
                         lowered.find("cookie") == std::string::npos,
                     "the request as sent, without cookies", server.received);
    });
    return suite.Finish();
}
