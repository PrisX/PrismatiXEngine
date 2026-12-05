// Renderer2D: construction, the frame, shapes, transforms and clipping.
// Images and masks are in Renderer2DImages.cpp, screen effects and
// transitions in Renderer2DEffects.cpp, text in Renderer2DText.cpp.
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Graphics/Renderer2DInternal.h"
#include "Engine/Graphics/WebBackend.h"
#include "Engine/Diagnostics/FrameProfiler.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Support/Logger.h"
#include "Engine/Text/Typography.h"

#include "Engine/Platform/Web/WebEffects.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace px::graphics {

namespace {

#if defined(PRISMATIX_WEB_GL_EFFECTS)
// The WebGL effects layer samples canonical RGBA (see
// CreateWebTextureFromSurface).
constexpr auto kGlyphAtlasFormat = SDL_PIXELFORMAT_ABGR8888;
#else
constexpr auto kGlyphAtlasFormat = SDL_PIXELFORMAT_ARGB8888;
#endif

// Strings drawn from the glyph atlas: CPU-side layouts only, so a backlog of
// thousands of lines stays far below this.
constexpr std::size_t kAtlasLayoutBudgetBytes = 8u * 1024u * 1024u;

bool TextAtlasByDefault(SDL_Renderer* renderer) {
    if (const char* value = SDL_getenv("PRISMATIX_TEXT_ATLAS"); value && *value)
        return std::strcmp(value, "0") != 0;
#if defined(__EMSCRIPTEN__)
    // Not yet verified on the WebGL2 and WebGPU Web Players or the WASM
    // Preview; they keep the per-string textures.
    (void)renderer;
    return false;
#else
    // SDL's software renderer rounds every quad to whole pixels on its own,
    // so at fractional scales atlas glyphs may land a pixel from where the
    // one texture put them; it keeps the per-string textures.
    const char* name = renderer ? SDL_GetRendererName(renderer) : nullptr;
    return !name || std::strcmp(name, SDL_SOFTWARE_RENDERER) != 0;
#endif
}

void AppendArc(std::vector<SDL_Vertex>& out, float cx, float cy, float radius, float a0, float a1, SDL_FColor color, int segments) {
    for (int i = 0; i <= segments; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(std::max(segments, 1));
        const float a = a0 + (a1 - a0) * t;
        SDL_Vertex v{};
        v.position = SDL_FPoint{ cx + std::cos(a) * radius, cy + std::sin(a) * radius };
        v.color = color;
        out.push_back(v);
    }
}

// The outline of a rounded rectangle, clockwise from the top-right corner.
// Corners get more segments as they grow so large radii stay smooth.
std::vector<SDL_FPoint> RoundedOutline(const Rect& rect, float radius) {
    constexpr float kPi = 3.14159265358979323846f;
    const float r = std::clamp(radius, 0.0f, std::min(rect.w, rect.h) * 0.5f);
    const int segments = std::clamp(static_cast<int>(r * 0.5f), 6, 32);
    const float left = rect.x, top = rect.y, right = rect.x + rect.w, bottom = rect.y + rect.h;
    std::vector<SDL_FPoint> out;
    out.reserve(4 * (segments + 1));
    const auto arc = [&](float cx, float cy, float a0, float a1) {
        for (int i = 0; i <= segments; ++i) {
            const float a = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segments);
            out.push_back({cx + std::cos(a) * r, cy + std::sin(a) * r});
        }
    };
    arc(right - r, top + r, -kPi * 0.5f, 0.0f);
    arc(right - r, bottom - r, 0.0f, kPi * 0.5f);
    arc(left + r, bottom - r, kPi * 0.5f, kPi);
    arc(left + r, top + r, kPi, kPi * 1.5f);
    return out;
}

SDL_FColor LerpColor(SDL_FColor a, SDL_FColor b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
            a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

}  // namespace

void Renderer2D::MixDigest(const void* data, const std::size_t bytes) {
    // Eight bytes a step: a VN frame is a few thousand vertices, so this
    // costs microseconds.
    const auto* at = static_cast<const std::uint8_t*>(data);
    std::size_t left = bytes;
    while (left >= 8) {
        std::uint64_t word = 0;
        std::memcpy(&word, at, 8);
        MixDigest(word);
        at += 8;
        left -= 8;
    }
    if (left > 0) {
        std::uint64_t word = 0;
        std::memcpy(&word, at, left);
        MixDigest(word ^ (static_cast<std::uint64_t>(left) << 56));
    }
}

bool Renderer2D::RenderGeometry(SDL_Texture* texture, const SDL_Vertex* vertices,
                                const int count, const int* indices, const int indexCount) {
    MixDigest(reinterpret_cast<std::uintptr_t>(texture));
    if (vertices && count > 0) MixDigest(vertices, sizeof(SDL_Vertex) * static_cast<std::size_t>(count));
    if (indices && indexCount > 0) MixDigest(indices, sizeof(int) * static_cast<std::size_t>(indexCount));
    MixDigest((static_cast<std::uint64_t>(count) << 32) | static_cast<std::uint32_t>(indexCount));
#if defined(PRISMATIX_WEB_GL_EFFECTS)
    if (m_compositor.DrawWebGeometry(texture, vertices, count, indices, indexCount)) return true;
#endif
    return SDL_RenderGeometry(m_renderer, texture, vertices, count, indices, indexCount);
}

Renderer2D::Renderer2D(SDL_Renderer* renderer, AssetCache& assets,
                       const bool gpuEffects)
    : m_renderer(renderer), m_assets(assets), m_textLayout(assets),
      m_compositor(renderer, gpuEffects),
      m_textCache(DefaultTextCacheBudgetBytes(), [](CachedText& entry) {
          if (entry.texture) SDL_DestroyTexture(entry.texture);
          entry.texture = nullptr;
      }),
      m_glyphAtlas(renderer, DefaultGlyphAtlasBudgetBytes(), kGlyphAtlasFormat),
      m_atlasTexts(kAtlasLayoutBudgetBytes, nullptr),
      m_textAtlasEnabled(TextAtlasByDefault(renderer)) {
    // slide, push and pixellate are the Story's (PlayScreenTransition gives
    // their direction); slide-left and slide-right are the UI route presets.
    for (const char* operation : {"none", "fade", "crossfade", "slide-left",
                                  "slide-right", "rule", "slide", "push", "pixellate"}) {
        ScreenEffectDefinition definition;
        definition.id = operation;
        definition.operation = operation;
        m_screenEffectDefinitions.emplace(definition.id, std::move(definition));
    }
}

Renderer2D::~Renderer2D() {
    DestroyMaskTargets();
    while (!m_compositionStack.empty()) {
        const CompositionState composition = m_compositionStack.back();
        m_compositionStack.pop_back();
        if (m_renderer)
            (void)SDL_SetRenderTarget(m_renderer, composition.previousTarget);
        if (composition.texture) SDL_DestroyTexture(composition.texture);
    }
    ClearTextCache();
    DestroyFrameTargets();
}

void Renderer2D::SetLogicalSize(int width, int height, bool updateTextDensity) {
    DestroyMaskTargets();
    m_logicalW = width;
    m_logicalH = height;
    SDL_SetRenderLogicalPresentation(m_renderer, width, height, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    m_compositor.SetLogicalSize(width, height);
    DestroyFrameTargets();
    if(updateTextDensity)UpdateTextDensity();
}

void Renderer2D::UpdateTextDensity() {
    if (m_textSamplingMode != TextSamplingMode::Auto || m_logicalW <= 0 || m_logicalH <= 0)
        return;
    // Glyphs are rasterized at the output resolution: 1x when the window is at
    // or below the logical size, 2x and up on high-density or 4K output.
    int outputW = m_logicalW, outputH = m_logicalH;
    (void)SDL_GetCurrentRenderOutputSize(m_renderer, &outputW, &outputH);
    const float density = std::min(static_cast<float>(outputW) / m_logicalW,
                                   static_cast<float>(outputH) / m_logicalH);
    const int effective = std::clamp(static_cast<int>(std::ceil(density - 0.05f)), 1, 4);
    if (effective != m_effectiveTextSupersample) {
        m_effectiveTextSupersample = effective;
        ClearTextCache();
    }
}

void Renderer2D::GetLogicalSize(int& width, int& height) const {
    width = m_logicalW;
    height = m_logicalH;
}

void Renderer2D::DrawRect(const Rect& rect, Color color) {
    color = TransformColor(color);
    const auto p0 = TransformPoint({rect.x, rect.y}), p1 = TransformPoint({rect.x + rect.w, rect.y}),
               p2 = TransformPoint({rect.x + rect.w, rect.y + rect.h}),
               p3 = TransformPoint({rect.x, rect.y + rect.h});
    const SDL_FColor fc = ToFColor(color);
    SDL_Vertex vertices[4]{
        {{p0.x, p0.y}, fc, {}}, {{p1.x, p1.y}, fc, {}}, {{p2.x, p2.y}, fc, {}}, {{p3.x, p3.y}, fc, {}}};
    constexpr int indices[6]{0, 1, 2, 0, 2, 3};
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    RenderGeometry(nullptr, vertices, 4, indices, 6);
}

void Renderer2D::DrawRoundedRect(const Rect& rect, float radius, Color color) {
    if (rect.w <= 0.0f || rect.h <= 0.0f) {
        return;
    }
    const float r = std::clamp(radius, 0.0f, std::min(rect.w, rect.h) * 0.5f);
    if (r <= 0.5f) {
        DrawRect(rect, color);
        return;
    }

    const SDL_FColor fc = ToFColor(TransformColor(color));
    const float left = rect.x;
    const float top = rect.y;
    const float right = left + rect.w;
    const float bottom = top + rect.h;
    constexpr float kPi = 3.14159265358979323846f;
    constexpr int kSeg = 6;

    std::vector<SDL_Vertex> ring;
    ring.reserve(4 * (kSeg + 1));
    AppendArc(ring, right - r, top + r, r, -kPi * 0.5f, 0.0f, fc, kSeg);
    AppendArc(ring, right - r, bottom - r, r, 0.0f, kPi * 0.5f, fc, kSeg);
    AppendArc(ring, left + r, bottom - r, r, kPi * 0.5f, kPi, fc, kSeg);
    AppendArc(ring, left + r, top + r, r, kPi, kPi * 1.5f, fc, kSeg);

    SDL_Vertex center{};
    center.position = SDL_FPoint{ left + rect.w * 0.5f, top + rect.h * 0.5f };
    center.color = fc;

    std::vector<SDL_Vertex> fan;
    fan.reserve(ring.size() * 3);
    for (std::size_t i = 0; i < ring.size(); ++i) {
        fan.push_back(center);
        fan.push_back(ring[i]);
        fan.push_back(ring[(i + 1) % ring.size()]);
    }

    for (auto& vertex : fan) {
        const auto transformed = TransformPoint({vertex.position.x, vertex.position.y});
        vertex.position = {transformed.x, transformed.y};
    }
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    RenderGeometry(nullptr, fan.data(), static_cast<int>(fan.size()), nullptr, 0);
}

void Renderer2D::DrawRoundedRectGradient(const Rect& rect, float radius, Color from,
                                         Color to, bool horizontal) {
    if (rect.w <= 0.0f || rect.h <= 0.0f) return;
    const SDL_FColor a = ToFColor(TransformColor(from));
    const SDL_FColor b = ToFColor(TransformColor(to));
    const auto colorAt = [&](SDL_FPoint p) {
        return LerpColor(a, b, horizontal ? (p.x - rect.x) / rect.w : (p.y - rect.y) / rect.h);
    };
    // A fan from the centre reproduces a linear gradient exactly, because
    // the colour is a linear function of position.
    const auto ring = RoundedOutline(rect, radius);
    const SDL_FPoint centre{rect.x + rect.w * 0.5f, rect.y + rect.h * 0.5f};
    std::vector<SDL_Vertex> fan;
    fan.reserve(ring.size() * 3);
    const auto vertex = [&](SDL_FPoint p) {
        const auto t = TransformPoint({p.x, p.y});
        return SDL_Vertex{{t.x, t.y}, colorAt(p), {}};
    };
    for (std::size_t i = 0; i < ring.size(); ++i) {
        fan.push_back(vertex(centre));
        fan.push_back(vertex(ring[i]));
        fan.push_back(vertex(ring[(i + 1) % ring.size()]));
    }
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    RenderGeometry(nullptr, fan.data(), static_cast<int>(fan.size()), nullptr, 0);
}

void Renderer2D::DrawRoundedBorder(const Rect& rect, float width, float radius,
                                   Color color) {
    if (rect.w <= 0.0f || rect.h <= 0.0f || width <= 0.0f) return;
    const float r = std::clamp(radius, 0.0f, std::min(rect.w, rect.h) * 0.5f);
    const float stroke = std::min(width, std::min(rect.w, rect.h) * 0.5f);
    // Both outlines use the outer radius's segment count so their points pair up.
    auto outer = RoundedOutline(rect, r);
    const Rect inset{rect.x + stroke, rect.y + stroke,
                     std::max(0.0f, rect.w - stroke * 2), std::max(0.0f, rect.h - stroke * 2)};
    std::vector<SDL_FPoint> inner;
    inner.reserve(outer.size());
    const float innerRadius = std::max(0.0f, r - stroke);
    // Shrink each outer point toward its corner centre instead of rebuilding,
    // so the inner outline has exactly as many points.
    const int perCorner = static_cast<int>(outer.size() / 4);
    const float cr = std::clamp(r, 0.0f, std::min(rect.w, rect.h) * 0.5f);
    const SDL_FPoint centres[4]{{rect.x + rect.w - cr, rect.y + cr},
                                {rect.x + rect.w - cr, rect.y + rect.h - cr},
                                {rect.x + cr, rect.y + rect.h - cr},
                                {rect.x + cr, rect.y + cr}};
    const SDL_FPoint innerCentres[4]{
        {inset.x + inset.w - innerRadius, inset.y + innerRadius},
        {inset.x + inset.w - innerRadius, inset.y + inset.h - innerRadius},
        {inset.x + innerRadius, inset.y + inset.h - innerRadius},
        {inset.x + innerRadius, inset.y + innerRadius}};
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const int corner = std::min(3, static_cast<int>(i) / std::max(1, perCorner));
        const SDL_FPoint c = centres[corner];
        const float dx = outer[i].x - c.x, dy = outer[i].y - c.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        const float ux = length > 0.0f ? dx / length : 0.0f;
        const float uy = length > 0.0f ? dy / length : 0.0f;
        inner.push_back({innerCentres[corner].x + ux * innerRadius,
                         innerCentres[corner].y + uy * innerRadius});
    }
    const SDL_FColor fc = ToFColor(TransformColor(color));
    std::vector<SDL_Vertex> strip;
    strip.reserve(outer.size() * 6);
    const auto vertex = [&](SDL_FPoint p) {
        const auto t = TransformPoint({p.x, p.y});
        return SDL_Vertex{{t.x, t.y}, fc, {}};
    };
    for (std::size_t i = 0; i < outer.size(); ++i) {
        const std::size_t j = (i + 1) % outer.size();
        strip.push_back(vertex(outer[i]));
        strip.push_back(vertex(outer[j]));
        strip.push_back(vertex(inner[i]));
        strip.push_back(vertex(inner[i]));
        strip.push_back(vertex(outer[j]));
        strip.push_back(vertex(inner[j]));
    }
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    RenderGeometry(nullptr, strip.data(), static_cast<int>(strip.size()), nullptr, 0);
}

void Renderer2D::DrawSoftShadow(const Rect& rect, float radius, float blur, Color color) {
    if (rect.w <= 0.0f || rect.h <= 0.0f || color.a == 0) return;
    if (blur <= 0.5f) {
        DrawRoundedRect(rect, radius, color);
        return;
    }
    // Stacked translucent rounded rectangles, widest and faintest first: a
    // cheap blur that needs no offscreen pass and works on every tier.
    const int layers = std::clamp(static_cast<int>(blur / 2.0f), 3, 12);
    const float total = static_cast<float>(color.a);
    for (int i = layers; i >= 1; --i) {
        const float spread = blur * static_cast<float>(i) / static_cast<float>(layers);
        Color layer = color;
        layer.a = static_cast<std::uint8_t>(std::clamp(total / static_cast<float>(layers) * 1.6f, 1.0f, 255.0f));
        DrawRoundedRect({rect.x - spread * 0.5f, rect.y - spread * 0.5f,
                         rect.w + spread, rect.h + spread},
                        radius + spread * 0.5f, layer);
    }
}

bool Renderer2D::EnsureFrameTargets() {
    if (!m_renderer || m_logicalW <= 0 || m_logicalH <= 0) return false;
    if (m_frameTarget && m_presentedTarget && m_outgoingTarget) return true;
    const auto create = [this]() {
        SDL_Texture* texture = SDL_CreateTexture(
            m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET,
            m_logicalW, m_logicalH);
        if (texture) {
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        }
        return texture;
    };
    m_frameTarget = create();
    m_presentedTarget = create();
    m_outgoingTarget = create();
    if (!m_frameTarget || !m_presentedTarget || !m_outgoingTarget) {
        DestroyFrameTargets();
        return false;
    }
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    SDL_SetRenderTarget(m_renderer, m_presentedTarget);
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
    SDL_RenderClear(m_renderer);
    SDL_SetRenderTarget(m_renderer, m_outgoingTarget);
    SDL_RenderClear(m_renderer);
    SDL_SetRenderTarget(m_renderer, previous);
    return true;
}

void Renderer2D::DestroyFrameTargets() {
    m_compositor.InvalidateCustomTransitionTargets();
    if (m_frameTarget) SDL_DestroyTexture(m_frameTarget);
    if (m_presentedTarget) SDL_DestroyTexture(m_presentedTarget);
    if (m_outgoingTarget) SDL_DestroyTexture(m_outgoingTarget);
    if (m_presentationHoldTarget) SDL_DestroyTexture(m_presentationHoldTarget);
    m_frameTarget = m_presentedTarget = m_outgoingTarget = nullptr;
    m_presentationHoldTarget = nullptr;
    DestroyRuleScreenTargets();
    m_presentationHoldActive = false;
    m_framePreviousTarget = nullptr;
    m_frameRecording = false;
    FinishScreenEffect(ScreenEffectStatus::Cancelled);
}

void Renderer2D::ResetRenderTargets() {
    if (m_frameRecording) return;
    DestroyMaskTargets();
    DestroyFrameTargets();
    // A device reset loses texture contents too; the atlas pages refill as
    // text is drawn (its layouts see the epoch change).
    m_glyphAtlas.Release();
    PX_LOG_INFO("Renderer2D render targets reset; recreating on next frame");
}

bool Renderer2D::BeginFrame(const Color clearColor) {
    if (!EnsureFrameTargets() || m_frameRecording) return false;
    m_framePreviousTarget = SDL_GetRenderTarget(m_renderer);
    if (!SDL_SetRenderTarget(m_renderer, m_frameTarget)) return false;
    SDL_SetRenderDrawColor(m_renderer, clearColor.r, clearColor.g, clearColor.b,
                           clearColor.a);
    SDL_RenderClear(m_renderer);
    m_frameRecording = true;
    ++m_frameIndex;
    m_frameTextRasters = 0;
    m_glyphAtlas.BeginFrame(m_frameIndex);
    m_frameDigest = 0xcbf29ce484222325ull;
    MixDigest((static_cast<std::uint64_t>(clearColor.r) << 24) | (clearColor.g << 16) |
              (clearColor.b << 8) | clearColor.a);
    return true;
}

void Renderer2D::EndFrame() {
    if (!m_frameRecording) return;
    m_frameRecording = false;
    // A screen effect composites the frame outside the hashed draws.
    if (m_activeScreenEffect) {
        MixDigest(m_activeScreenEffect->handle);
        MixDigest(&m_activeScreenEffect->elapsedSeconds, sizeof(float));
    }
    MixDigest(m_presentationHoldActive ? 1u : 0u);
    m_lastFrameDigest = m_frameDigest;
    // Keep the composited result, not merely the incoming scene, as the
    // outgoing snapshot for a transition started while another is playing.
    SDL_SetRenderTarget(m_renderer, m_presentedTarget);
    PresentScreenFrame();
    SDL_SetRenderTarget(m_renderer, m_framePreviousTarget);
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);
    const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                             static_cast<float>(m_logicalH)};
    SDL_RenderTexture(m_renderer, m_presentedTarget, nullptr, &viewport);
    m_framePreviousTarget = nullptr;
    auto& profiler = diag::FrameProfiler::Instance();
    if (profiler.Enabled()) {
        // Whole KiB, as the profiler shows it.
        profiler.Counter("textCacheKiB", static_cast<double>(m_textCache.Bytes() / 1024u));  // NOLINT(bugprone-integer-division)
        profiler.Counter("textCacheEntries", static_cast<double>(m_textCache.Size()));
        profiler.Counter("textRasters", static_cast<double>(m_frameTextRasters));
        profiler.Counter("glyphAtlasKiB", static_cast<double>(m_glyphAtlas.Bytes() / 1024u));
        profiler.Counter("glyphAtlasGlyphs", static_cast<double>(m_glyphAtlas.Glyphs()));
    }
}

Vec2 Renderer2D::TransformPoint(const Vec2 point) const {
    const auto& t = m_transformStack.back();
    return {t.a * point.x + t.c * point.y + t.tx + m_camX, t.b * point.x + t.d * point.y + t.ty + m_camY};
}
Color Renderer2D::TransformColor(const Color color) const {
    const auto tint = m_transformStack.back().modulate;
    return {static_cast<std::uint8_t>((static_cast<unsigned>(color.r) * tint.r) / 255),
            static_cast<std::uint8_t>((static_cast<unsigned>(color.g) * tint.g) / 255),
            static_cast<std::uint8_t>((static_cast<unsigned>(color.b) * tint.b) / 255),
            static_cast<std::uint8_t>((static_cast<unsigned>(color.a) * tint.a) / 255)};
}
Rect Renderer2D::TransformBounds(const Rect rect) const {
    const std::array<Vec2, 4> points{TransformPoint({rect.x, rect.y}),
                                     TransformPoint({rect.x + rect.w, rect.y}),
                                     TransformPoint({rect.x + rect.w, rect.y + rect.h}),
                                     TransformPoint({rect.x, rect.y + rect.h})};
    float left = points[0].x, right = left, top = points[0].y, bottom = top;
    for (const auto point : points) {
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        top = std::min(top, point.y);
        bottom = std::max(bottom, point.y);
    }
    return {left, top, right - left, bottom - top};
}
void Renderer2D::PushTransform(const Vec2 pivot, const Vec2 scale, const float rotationDegrees,
                               const Color modulate) {
    const float radians = rotationDegrees * 3.14159265358979323846f / 180.0f, cs = std::cos(radians),
                sn = std::sin(radians);
    TransformState local{cs * scale.x, sn * scale.x, -sn * scale.y, cs * scale.y, 0, 0, modulate};
    local.tx = pivot.x - (local.a * pivot.x + local.c * pivot.y);
    local.ty = pivot.y - (local.b * pivot.x + local.d * pivot.y);
    const auto& parent = m_transformStack.back();
    TransformState combined;
    combined.a = parent.a * local.a + parent.c * local.b;
    combined.b = parent.b * local.a + parent.d * local.b;
    combined.c = parent.a * local.c + parent.c * local.d;
    combined.d = parent.b * local.c + parent.d * local.d;
    combined.tx = parent.a * local.tx + parent.c * local.ty + parent.tx;
    combined.ty = parent.b * local.tx + parent.d * local.ty + parent.ty;
    combined.modulate = {
        static_cast<std::uint8_t>((static_cast<unsigned>(parent.modulate.r) * modulate.r) / 255),
        static_cast<std::uint8_t>((static_cast<unsigned>(parent.modulate.g) * modulate.g) / 255),
        static_cast<std::uint8_t>((static_cast<unsigned>(parent.modulate.b) * modulate.b) / 255),
        static_cast<std::uint8_t>((static_cast<unsigned>(parent.modulate.a) * modulate.a) / 255)};
    m_transformStack.push_back(combined);
}

bool Renderer2D::BeginRuleMask(const std::string& rulePath,
                               const float threshold, const float vague) {
    if (!m_compositor.RuleMaskSupported() || !m_assets.HasResidentTexture(rulePath))
        return false;
    const TextureHandle rule = m_assets.Texture(rulePath);
    auto* native = static_cast<SDL_Texture*>(rule.Native(TextureBackend::SdlRenderer));
    MixDigest(reinterpret_cast<std::uintptr_t>(native));
    MixDigest(&threshold, sizeof threshold);
    MixDigest(&vague, sizeof vague);
    return native && m_compositor.BeginRuleMask(native, threshold, vague);
}

void Renderer2D::PushAffineTransform(const AffineTransform2D& transform,
                                     const Color modulate) {
    const auto finite = [](const float value) { return std::isfinite(value); };
    if (!finite(transform.a) || !finite(transform.b) ||
        !finite(transform.c) || !finite(transform.d) ||
        !finite(transform.tx) || !finite(transform.ty)) {
        // Preserve stack balance for retained draw command streams. An invalid
        // transform is a no-op rather than a source of NaN renderer geometry.
        m_transformStack.push_back(m_transformStack.back());
        return;
    }
    const auto& parent = m_transformStack.back();
    TransformState combined;
    combined.a = parent.a * transform.a + parent.c * transform.b;
    combined.b = parent.b * transform.a + parent.d * transform.b;
    combined.c = parent.a * transform.c + parent.c * transform.d;
    combined.d = parent.b * transform.c + parent.d * transform.d;
    combined.tx = parent.a * transform.tx + parent.c * transform.ty +
                  parent.tx;
    combined.ty = parent.b * transform.tx + parent.d * transform.ty +
                  parent.ty;
    combined.modulate = {
        static_cast<std::uint8_t>(
            (static_cast<unsigned>(parent.modulate.r) * modulate.r) / 255),
        static_cast<std::uint8_t>(
            (static_cast<unsigned>(parent.modulate.g) * modulate.g) / 255),
        static_cast<std::uint8_t>(
            (static_cast<unsigned>(parent.modulate.b) * modulate.b) / 255),
        static_cast<std::uint8_t>(
            (static_cast<unsigned>(parent.modulate.a) * modulate.a) / 255)};
    m_transformStack.push_back(combined);
}
void Renderer2D::PopTransform() {
    if (m_transformStack.size() > 1) m_transformStack.pop_back();
}

void Renderer2D::SetPreviewContext(float displayPixelsPerLogical, bool clarityCompensation) {
    m_displayPixelsPerLogical = std::max(0.01f, displayPixelsPerLogical);
    m_clarityCompensation = clarityCompensation;
}

void Renderer2D::DrawBorder(const Rect& rect, float width, float, Color color) {
    if (rect.w <= 0.0f || rect.h <= 0.0f || width <= 0.0f) return;
    const float pixel = 1.0f / m_displayPixelsPerLogical;
    const float stroke = m_clarityCompensation ? std::max(width, pixel) : width;
    const auto align = [&](float value) {
        return m_clarityCompensation ? std::round(value / pixel) * pixel : value;
    };
    const float left = align(rect.x), top = align(rect.y), right = align(rect.x + rect.w),
                bottom = align(rect.y + rect.h);
    DrawRect({left, top, std::max(0.0f, right - left), stroke}, color);
    DrawRect({left, std::max(top, bottom - stroke), std::max(0.0f, right - left), stroke}, color);
    DrawRect({left, top + stroke, stroke, std::max(0.0f, bottom - top - stroke * 2)}, color);
    DrawRect({std::max(left, right - stroke), top + stroke, stroke,
              std::max(0.0f, bottom - top - stroke * 2)},
             color);
}

namespace {

// The renderer's scissor, kept inside the viewport. Vulkan and Metal draw
// nothing through a scissor that starts left of or above the target (italic
// text or a shadow reaching past the screen's edge grows its clip there);
// Direct3D clamps it.
void SetClipRect(SDL_Renderer* renderer, const Rect& clip) {
    int left = static_cast<int>(std::floor(clip.x)), top = static_cast<int>(std::floor(clip.y));
    int right = static_cast<int>(std::ceil(clip.x + clip.w)), bottom = static_cast<int>(std::ceil(clip.y + clip.h));
    if (SDL_Rect viewport{}; SDL_GetRenderViewport(renderer, &viewport)) {
        left = std::max(left, 0);
        top = std::max(top, 0);
        right = std::min(right, viewport.w);
        bottom = std::min(bottom, viewport.h);
    }
    const SDL_Rect value{left, top, std::max(0, right - left), std::max(0, bottom - top)};
    SDL_SetRenderClipRect(renderer, &value);
}

}  // namespace

void Renderer2D::PushClip(const Rect& requested) {
    const bool valid = std::isfinite(requested.x) &&
                       std::isfinite(requested.y) &&
                       std::isfinite(requested.w) &&
                       std::isfinite(requested.h) && requested.w > 0.0f &&
                       requested.h > 0.0f;
    Rect clip = valid ? TransformBounds(requested) : Rect{};
    if (!m_clipStack.empty()) {
        const Rect parent = m_clipStack.back();
        const float left = std::max(parent.x, clip.x);
        const float top = std::max(parent.y, clip.y);
        const float right = std::min(parent.x + parent.w, clip.x + clip.w);
        const float bottom = std::min(parent.y + parent.h, clip.y + clip.h);
        clip = {left, top, std::max(0.0f, right - left), std::max(0.0f, bottom - top)};
    }
    m_clipStack.push_back(clip);
    MixDigest(&clip, sizeof clip);
    SetClipRect(m_renderer, clip);
}

void Renderer2D::PopClip() {
    if (m_clipStack.empty()) return;
    m_clipStack.pop_back();
    MixDigest(0x9e3779b97f4a7c15ull);
    if (m_clipStack.empty()) {
        SDL_SetRenderClipRect(m_renderer, nullptr);
    } else {
        SetClipRect(m_renderer, m_clipStack.back());
    }
}

}  // namespace px::graphics
