// The WASM Preview's C exports (px_preview_*), which the Studio calls; the
// preview itself is px::preview_wasm::WasmPreview (PreviewWasm/WasmPreview.h).
#include "Applications/PreviewWasm/WasmPreview.h"

#include <cstdint>

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#include <SDL3/SDL_hints.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

namespace {

using px::preview_wasm::Json;
using px::preview_wasm::WasmPreview;

WasmPreview* Instance(const std::uintptr_t handle) {
    return reinterpret_cast<WasmPreview*>(handle);
}

}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE std::uintptr_t px_preview_create(const char* optionsUtf8) {
    return reinterpret_cast<std::uintptr_t>(new WasmPreview(optionsUtf8));
}

EMSCRIPTEN_KEEPALIVE int px_preview_apply(const std::uintptr_t handle,
                                         const char* envelopeUtf8) {
    return Instance(handle) ? Instance(handle)->Apply(envelopeUtf8, false) : 0;
}

// The next px_preview_apply or px_preview_patch's Runtime IR: the host writes
// byteLength bytes of UTF-8 at the returned address and leaves runtimeIr out
// of the envelope's payload. Null when the size is not accepted.
EMSCRIPTEN_KEEPALIVE char* px_preview_stage_runtime_ir(
    const std::uintptr_t handle, const std::uint32_t byteLength) {
    return Instance(handle) ? Instance(handle)->StageRuntimeIr(byteLength)
                            : nullptr;
}

EMSCRIPTEN_KEEPALIVE int px_preview_patch(const std::uintptr_t handle,
                                         const char* envelopeUtf8) {
    return Instance(handle) ? Instance(handle)->Apply(envelopeUtf8, true) : 0;
}

EMSCRIPTEN_KEEPALIVE int px_preview_control(const std::uintptr_t handle,
                                           const char* envelopeUtf8) {
    return Instance(handle) ? Instance(handle)->Control(envelopeUtf8) : 0;
}

EMSCRIPTEN_KEEPALIVE int px_preview_resize(const std::uintptr_t handle,
                                          const int cssWidth,
                                          const int cssHeight,
                                          const double devicePixelRatio,
                                          const int visible) {
    return Instance(handle)
               ? Instance(handle)->Resize(cssWidth, cssHeight,
                                          devicePixelRatio, visible != 0)
               : 0;
}

EMSCRIPTEN_KEEPALIVE int px_preview_tick(const std::uintptr_t handle,
                                        const double nowMs) {
    return Instance(handle) ? Instance(handle)->Tick(nowMs) : 0;
}

EMSCRIPTEN_KEEPALIVE const std::uint32_t* px_preview_frame(
    const std::uintptr_t handle) {
    return Instance(handle) ? Instance(handle)->Frame() : nullptr;
}

EMSCRIPTEN_KEEPALIVE const char* px_preview_drain_events(
    const std::uintptr_t handle) {
    return Instance(handle) ? Instance(handle)->DrainEvents() : "[]";
}

// Private CI probe: executes the code compiled into the actual Preview module
// without requiring a browser canvas. It is deliberately absent from the
// public preview contract and only covers deterministic protocol/text logic.
EMSCRIPTEN_KEEPALIVE const char* px_preview_test_conformance(
    const char* requestUtf8) {
    static std::string response;
    try {
        const Json request = Json::parse(requestUtf8 ? requestUtf8 : "{}",
                                         nullptr, false);
        if (!request.is_object()) {
            response = Json{{"ok", false}, {"error", "invalid request"}}.dump();
            return response.c_str();
        }
        const std::string kind = request.value("kind", std::string{});
        if (kind == "unicode") {
            const std::string value = request.value("text", std::string{});
            const std::string language =
                request.value("language", std::string("und"));
            const auto graphemes = px::text::GraphemeBoundaries(value);
            const auto lineBreaks =
                px::text::LineBreakBoundaries(value, language);
            const auto bidi = px::text::ResolveBidiDirections(
                value, request.value("localeRightToLeft", false));
            Json clusters = Json::array();
            for (std::size_t index = 0; index + 1 < graphemes.size(); ++index)
                clusters.push_back(value.substr(
                    graphemes[index], graphemes[index + 1] - graphemes[index]));
            Json directions = Json::array();
            for (const auto& direction : bidi.directions)
                directions.push_back({{"byteStart", direction.byteStart},
                                      {"rightToLeft", direction.rightToLeft}});
            response = Json{{"ok", true},
                            {"kind", kind},
                            {"graphemeBoundaries", graphemes},
                            {"clusters", std::move(clusters)},
                            {"lineBreakBoundaries", lineBreaks},
                            {"baseRightToLeft", bidi.baseRightToLeft},
                            {"directions", std::move(directions)}}
                           .dump();
            return response.c_str();
        }
        if (kind == "protocol" && request.contains("envelope")) {
            px::preview::PreviewProtocol protocol;
            const bool patch = request.value("patch", false);
            const auto accepted = protocol.AcceptApply(
                request.at("envelope").dump(), patch);
            if (accepted.Accepted()) protocol.CommitApply(*accepted.request);
            response = Json{{"ok", true},
                            {"kind", kind},
                            {"accepted", accepted.Accepted()},
                            {"resyncRequired", accepted.resyncRequired},
                            {"revision", protocol.Revision()},
                            {"events", Json::parse(protocol.DrainEvents())}}
                           .dump();
            return response.c_str();
        }
        response = Json{{"ok", false}, {"error", "unknown probe kind"}}.dump();
    } catch (const std::exception& error) {
        response = Json{{"ok", false}, {"error", error.what()}}.dump();
    }
    return response.c_str();
}

EMSCRIPTEN_KEEPALIVE void px_preview_destroy(const std::uintptr_t handle) {
    delete Instance(handle);
}

}  // extern "C"

int main() { return 0; }
