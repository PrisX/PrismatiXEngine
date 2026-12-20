// Renderer2D: the depth-of-field blur of a Stage layer. What is drawn between
// BeginLayerBlur and EndLayerBlur goes into a transparent logical-size
// target; EndLayerBlur blurs it with a separable Gaussian at half resolution
// (a horizontal pass, then a vertical one, each summing weighted, offset
// copies with additive blending) and composites the result, premultiplied,
// where the drawing would have gone. It needs only render targets and custom
// blend modes, so it runs on every graphics tier and in the Web Player; a
// renderer without them (SDL's software renderer) draws the layer sharp.
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Graphics/Renderer2DInternal.h"
#include "Engine/Graphics/WebBackend.h"
#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace px::graphics {

namespace {

// Source and destination both counted once: the passes sum premultiplied
// colour and alpha.
SDL_BlendMode AccumulateBlendMode() {
    return SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
}

SDL_BlendMode PremultipliedOverBlendMode() {
    return SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
}

// Nine taps of a Gaussian whose sigma is half the radius, spread over two
// sigmas each side; the weights sum to one.
constexpr int kTaps = 9;
std::array<float, kTaps> GaussianWeights() {
    std::array<float, kTaps> weights{};
    float sum = 0.0f;
    for (int index = 0; index < kTaps; ++index) {
        const float x = static_cast<float>(index - kTaps / 2) / static_cast<float>(kTaps / 2) * 2.0f;
        weights[static_cast<std::size_t>(index)] = std::exp(-0.5f * x * x);
        sum += weights[static_cast<std::size_t>(index)];
    }
    for (float& weight : weights) weight /= sum;
    return weights;
}

bool ClearTarget(SDL_Renderer* renderer, SDL_Texture* target) {
    if (!SDL_SetRenderTarget(renderer, target)) return false;
    std::uint8_t red = 0, green = 0, blue = 0, alpha = 0;
    (void)SDL_GetRenderDrawColor(renderer, &red, &green, &blue, &alpha);
    (void)SDL_SetRenderClipRect(renderer, nullptr);
    (void)SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
    const bool cleared = SDL_RenderClear(renderer);
    (void)SDL_SetRenderDrawColor(renderer, red, green, blue, alpha);
    return cleared;
}

}  // namespace

void Renderer2D::DestroyBlurTargets() {
    for (SDL_Texture** target : {&m_blurCapture, &m_blurHalfA, &m_blurHalfB}) {
        if (*target) SDL_DestroyTexture(*target);
        *target = nullptr;
    }
    m_blurTargetWidth = 0;
    m_blurTargetHeight = 0;
}

bool Renderer2D::EnsureBlurTargets() {
    if (!m_renderer || m_logicalW <= 0 || m_logicalH <= 0) return false;
    if (m_blurCapture && m_blurTargetWidth == m_logicalW && m_blurTargetHeight == m_logicalH) return true;
    DestroyBlurTargets();
    const int halfW = std::max(1, (m_logicalW + 1) / 2);
    const int halfH = std::max(1, (m_logicalH + 1) / 2);
    m_blurCapture = SDL_CreateTexture(m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET,
                                      m_logicalW, m_logicalH);
    m_blurHalfA = SDL_CreateTexture(m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET, halfW, halfH);
    m_blurHalfB = SDL_CreateTexture(m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET, halfW, halfH);
    bool ready = m_blurCapture && m_blurHalfA && m_blurHalfB;
    for (SDL_Texture* target : {m_blurCapture, m_blurHalfA, m_blurHalfB}) {
        if (!ready) break;
        ready = SDL_SetTextureScaleMode(target, SDL_SCALEMODE_LINEAR) &&
                SDL_SetTextureBlendMode(target, AccumulateBlendMode());
    }
    if (ready) ready = SDL_SetTextureBlendMode(m_blurHalfB, PremultipliedOverBlendMode());
    if (!ready) {
        DestroyBlurTargets();
        return false;
    }
    m_blurTargetWidth = m_logicalW;
    m_blurTargetHeight = m_logicalH;
    return true;
}

bool Renderer2D::LayerBlurAvailable() {
    if (m_layerBlurDisabled) return false;
    if (!EnsureBlurTargets()) {
        // Once refused (no targets or blend modes), it stays refused.
        m_layerBlurDisabled = true;
        PX_LOG_WARN("Renderer2D: depth of field draws sharp here: this renderer has no render targets or "
                    "custom blending");
        return false;
    }
    return true;
}

bool Renderer2D::BeginLayerBlur() {
    if (m_blurActive || !LayerBlurAvailable()) return false;
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    m_blurClipEnabled = SDL_RenderClipEnabled(m_renderer);
    SDL_Rect clip{};
    if (m_blurClipEnabled) (void)SDL_GetRenderClipRect(m_renderer, &clip);
    m_blurClip = {clip.x, clip.y, clip.w, clip.h};
    if (!ClearTarget(m_renderer, m_blurCapture)) {
        (void)SDL_SetRenderTarget(m_renderer, previous);
        if (m_blurClipEnabled) (void)SDL_SetRenderClipRect(m_renderer, &clip);
        return false;
    }
    // The Renderer2D clip stack still holds logical rectangles: the capture
    // is logical size, so the same clip applies inside it.
    if (m_blurClipEnabled) (void)SDL_SetRenderClipRect(m_renderer, &clip);
    m_blurPrevious = previous;
    m_blurActive = true;
    return true;
}

void Renderer2D::BlurPass(SDL_Texture* source, const float targetWidth, const float targetHeight,
                          const float stepX, const float stepY) {
    static const auto weights = GaussianWeights();
    for (int index = 0; index < kTaps; ++index) {
        const float weight = weights[static_cast<std::size_t>(index)];
        const float offset = static_cast<float>(index - kTaps / 2);
        const float dx = offset * stepX, dy = offset * stepY;
        const SDL_FColor color{weight, weight, weight, weight};
        const SDL_Vertex vertices[4]{{{dx, dy}, color, {0, 0}},
                                     {{dx + targetWidth, dy}, color, {1, 0}},
                                     {{dx + targetWidth, dy + targetHeight}, color, {1, 1}},
                                     {{dx, dy + targetHeight}, color, {0, 1}}};
        constexpr int indices[6]{0, 1, 2, 0, 2, 3};
        (void)RenderGeometry(source, vertices, 4, indices, 6);
    }
}

void Renderer2D::EndLayerBlur(const float radius) {
    if (!m_blurActive || !m_renderer) return;
    m_blurActive = false;
    const float halfW = static_cast<float>(std::max(1, (m_logicalW + 1) / 2));
    const float halfH = static_cast<float>(std::max(1, (m_logicalH + 1) / 2));
    const float logicalW = static_cast<float>(m_logicalW), logicalH = static_cast<float>(m_logicalH);
    // Two sigmas each side over four taps: one tap is radius / 4 logical
    // pixels, radius / 8 half-resolution pixels.
    const float step = std::clamp(radius, 0.0f, 64.0f) / 8.0f;
    MixDigest(&step, sizeof step);
    bool drawn = ClearTarget(m_renderer, m_blurHalfA);
    if (drawn) BlurPass(m_blurCapture, halfW, halfH, step, 0.0f);
    drawn = drawn && ClearTarget(m_renderer, m_blurHalfB);
    if (drawn) BlurPass(m_blurHalfA, halfW, halfH, 0.0f, step);
    (void)SDL_SetRenderTarget(m_renderer, m_blurPrevious);
    const SDL_Rect clip{m_blurClip[0], m_blurClip[1], m_blurClip[2], m_blurClip[3]};
    (void)SDL_SetRenderClipRect(m_renderer, m_blurClipEnabled ? &clip : nullptr);
    m_blurPrevious = nullptr;
    SDL_Texture* result = drawn ? m_blurHalfB : m_blurCapture;
    if (!drawn) (void)SDL_SetTextureBlendMode(m_blurCapture, PremultipliedOverBlendMode());
    const SDL_FColor white{1, 1, 1, 1};
    const SDL_Vertex vertices[4]{{{0, 0}, white, {0, 0}}, {{logicalW, 0}, white, {1, 0}},
                                 {{logicalW, logicalH}, white, {1, 1}}, {{0, logicalH}, white, {0, 1}}};
    constexpr int indices[6]{0, 1, 2, 0, 2, 3};
    (void)RenderGeometry(result, vertices, 4, indices, 6);
    if (!drawn) (void)SDL_SetTextureBlendMode(m_blurCapture, AccumulateBlendMode());
}

}  // namespace px::graphics
