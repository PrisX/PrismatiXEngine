// The native Preview's entry point: stdin reader, parent-process watch and the
// log sink that forwards runtime output as protocol events; the preview itself
// is px::preview_host::PreviewHost (PreviewHost/PreviewHost.h).
#include "Applications/PreviewHost/PreviewHost.h"

#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace {

using namespace px::preview_host;

class RuntimeOutputSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit RuntimeOutputSink(std::shared_ptr<AsyncEventChannel> events) : m_events(std::move(events)) {}

protected:
    void sink_it_(const spdlog::details::log_msg& message) override {
        spdlog::memory_buf_t formatted;
        formatter_->format(message, formatted);
        std::string text(formatted.data(), formatted.size());
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
            text.pop_back();
        }
        const auto level = spdlog::level::to_string_view(message.level);
        m_events->Push("output", Json{ { "stream", "runtime" }, { "level", std::string(level.data(), level.size()) }, { "message", std::move(text) } });
    }

    void flush_() override {}

private:
    std::shared_ptr<AsyncEventChannel> m_events;
};

void ReadRequests(RequestQueue& queue) {
    std::string line;
    while (std::getline(std::cin, line)) {
        Json request = Json::parse(line, nullptr, false);
        if (request.is_discarded() || !request.is_object()) {
            request = Json{{"protocol", kProtocol},
                           {"schemaRevision", kSchemaRevision},
                           {"protocolVersion", kProtocolVersion},
                           {"sessionId", ""},
                           {"requestId", ""},
                           {"documentId", ""},
                           {"revision", 0},
                           {"type", "invalidJson"}};
        }
        const bool shutdown = request.value("type", std::string{}) == "shutdown";
        {
            std::lock_guard lock(queue.mutex);
            queue.requests.push_back(std::move(request));
        }
        queue.condition.notify_one();
        if (shutdown) break;
    }
    {
        std::lock_guard lock(queue.mutex);
        queue.inputClosed = true;
        queue.readerFinished = true;
    }
    queue.condition.notify_one();
}

// The protocol client owns PreviewHost through stdin. Killing the client
// normally closes that pipe, but a copy of its write end can outlive the
// client in another process (an inherited handle), which left Preview windows
// open after `prismatix dev` died. Treat the parent's exit as end of input too.
std::unique_ptr<px::platform::ProcessExitWatch> WatchParentProcess(RequestQueue& queue) {
    const auto parent = px::platform::ParentProcessId();
    if (!parent) return nullptr;
    return px::platform::ProcessExitWatch::Start(
        px::platform::ProcessAliveProbe(*parent), [&queue] {
            {
                std::lock_guard lock(queue.mutex);
                queue.inputClosed = true;
                queue.parentExited = true;
            }
            queue.condition.notify_one();
        });
}

}  // namespace

int main() {
    auto events = std::make_shared<AsyncEventChannel>();
    auto stderrSink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
    auto outputSink = std::make_shared<RuntimeOutputSink>(events);
    outputSink->set_pattern("%v");
    std::vector<spdlog::sink_ptr> sinks{ stderrSink, outputSink };
    auto logger = std::make_shared<spdlog::logger>("PrismatiXPreviewHost", sinks.begin(), sinks.end());
    logger->set_level(spdlog::level::info);
    spdlog::set_default_logger(std::move(logger));

    RequestQueue queue;
    std::thread reader([&queue] { ReadRequests(queue); });
    auto parentWatch = WatchParentProcess(queue);
    PreviewHost host(queue, std::move(events));
    const int result = host.Run();
    spdlog::shutdown();
    // After the window closes the client may still hold stdin open; stay (with
    // no window) until it closes the pipe or itself goes away, as before.
    bool readerFinished = false;
    {
        std::unique_lock lock(queue.mutex);
        queue.condition.wait(lock, [&queue] {
            return queue.readerFinished || queue.parentExited;
        });
        readerFinished = queue.readerFinished;
    }
    parentWatch.reset();
    if (readerFinished) {
        reader.join();
        return result;
    }
    // The parent is gone but another process still holds the stdin pipe, so
    // the reader never returns. Joining it, or exit(), which flushes stdin
    // under the lock the blocked reader holds, would keep this process alive.
    std::cout.flush();
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(result);
}
