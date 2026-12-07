// Renderer2D: images, textures, nine-patches, sprite batches, composition
// and alpha masks, and the raw drawing API of extensions.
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

SDL_Texture* NativeTexture(const TextureHandle texture) {
    return static_cast<SDL_Texture*>(
        texture.Native(TextureBackend::SdlRenderer));
}

SDL_BlendMode NativeBlendMode(const ImageBlendMode mode) {
    switch (mode) {
    case ImageBlendMode::Additive: return SDL_BLENDMODE_ADD;
    case ImageBlendMode::Multiply: return SDL_BLENDMODE_MUL;
    default: return SDL_BLENDMODE_BLEND;
    }
}

SDL_BlendMode AlphaCoverageBlendMode() {
    // The mask's alpha multiplies both existing premultiplied color and alpha.
    return SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
}

SDL_BlendMode InvertedCoverageBlendMode() {
    // One minus the mask's alpha multiplies color and alpha: the content
    // stays where the mask is not.
    return SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
}

SDL_BlendMode PremultipliedBlendMode() {
    // A render target drawn with normal alpha blending contains premultiplied
    // color, so compositing it with SDL_BLENDMODE_BLEND would square alpha.
    return SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
}

}  // namespace

void Renderer2D::Blit(SDL_Texture* texture, const Rect& dst, std::uint8_t alpha) {
    if (!texture) {
        return;
    }
    const auto p0 = TransformPoint({dst.x, dst.y}), p1 = TransformPoint({dst.x + dst.w, dst.y}),
               p2 = TransformPoint({dst.x + dst.w, dst.y + dst.h}),
               p3 = TransformPoint({dst.x, dst.y + dst.h});
    const Color color = TransformColor({255, 255, 255, alpha});
    const SDL_FColor fc = ToFColor(color);
    SDL_Vertex vertices[4]{{{p0.x, p0.y}, fc, {0, 0}},
                           {{p1.x, p1.y}, fc, {1, 0}},
                           {{p2.x, p2.y}, fc, {1, 1}},
                           {{p3.x, p3.y}, fc, {0, 1}}};
    constexpr int indices[6]{0, 1, 2, 0, 2, 3};
    RenderGeometry(texture, vertices, 4, indices, 6);
}

void Renderer2D::BlitRegion(SDL_Texture* texture, const Rect& sourcePixels, const Rect& dst,
                            const std::uint8_t alpha) {
    const auto finiteRect = [](const Rect& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.w) &&
               std::isfinite(value.h);
    };
    if (!texture || !finiteRect(dst) || !finiteRect(sourcePixels) || dst.w <= 0 || dst.h <= 0 ||
        sourcePixels.w <= 0 || sourcePixels.h <= 0)
        return;
    float nativeWidth = 0, nativeHeight = 0;
    if (!SDL_GetTextureSize(texture, &nativeWidth, &nativeHeight) || nativeWidth <= 0 || nativeHeight <= 0)
        return;
    const float sourceLeft = std::clamp(sourcePixels.x, 0.0f, nativeWidth),
                sourceTop = std::clamp(sourcePixels.y, 0.0f, nativeHeight),
                sourceRight = std::clamp(sourcePixels.x + sourcePixels.w, 0.0f, nativeWidth),
                sourceBottom = std::clamp(sourcePixels.y + sourcePixels.h, 0.0f, nativeHeight);
    if (sourceRight <= sourceLeft || sourceBottom <= sourceTop) return;
    const float xFraction = (sourceLeft - sourcePixels.x) / sourcePixels.w,
                yFraction = (sourceTop - sourcePixels.y) / sourcePixels.h,
                rightFraction = (sourceRight - sourcePixels.x) / sourcePixels.w,
                bottomFraction = (sourceBottom - sourcePixels.y) / sourcePixels.h;
    const Rect clippedDestination{dst.x + dst.w * xFraction, dst.y + dst.h * yFraction,
                                  dst.w * (rightFraction - xFraction), dst.h * (bottomFraction - yFraction)};
    const float u0 = sourceLeft / nativeWidth, v0 = sourceTop / nativeHeight, u1 = sourceRight / nativeWidth,
                v1 = sourceBottom / nativeHeight;
    const auto p0 = TransformPoint({clippedDestination.x, clippedDestination.y}),
               p1 = TransformPoint({clippedDestination.x + clippedDestination.w, clippedDestination.y}),
               p2 = TransformPoint({clippedDestination.x + clippedDestination.w,
                                    clippedDestination.y + clippedDestination.h}),
               p3 = TransformPoint({clippedDestination.x, clippedDestination.y + clippedDestination.h});
    const SDL_FColor color = ToFColor(TransformColor({255, 255, 255, alpha}));
    SDL_Vertex vertices[4]{{{p0.x, p0.y}, color, {u0, v0}},
                           {{p1.x, p1.y}, color, {u1, v0}},
                           {{p2.x, p2.y}, color, {u1, v1}},
                           {{p3.x, p3.y}, color, {u0, v1}}};
    constexpr int indices[6]{0, 1, 2, 0, 2, 3};
    RenderGeometry(texture, vertices, 4, indices, 6);
}

void Renderer2D::DrawImage(const std::string& path, const Rect& dst,
                           const std::uint8_t alpha) {
    Blit(NativeTexture(m_assets.Texture(path)), dst, alpha);
}

void Renderer2D::DrawImageBlended(const std::string& path, const Rect& dst,
                                  const std::uint8_t alpha,
                                  const ImageBlendMode blendMode) {
    if (blendMode == ImageBlendMode::Normal) return DrawImage(path, dst, alpha);
    SDL_Texture* texture = NativeTexture(m_assets.Texture(path));
    if (!texture) return;
    SDL_BlendMode previous = SDL_BLENDMODE_BLEND;
    if (!SDL_GetTextureBlendMode(texture, &previous) ||
        !SDL_SetTextureBlendMode(texture, NativeBlendMode(blendMode))) {
        Blit(texture, dst, alpha);
        return;
    }
    Blit(texture, dst, alpha);
    (void)SDL_SetTextureBlendMode(texture, previous);
}

void Renderer2D::DrawImageInRect(const std::string& path, const Rect& bounds,
                                 ContentScaleMode mode, HorizontalAlignment horizontal,
                                 VerticalAlignment vertical, std::uint8_t alpha) {
    const TextureHandle handle = m_assets.Texture(path);
    SDL_Texture* texture = NativeTexture(handle);
    if (!texture || bounds.w <= 0 || bounds.h <= 0) return;
    int tw = 0, th = 0;
    AssetCache::TextureSize(handle, tw, th);
    if (tw <= 0 || th <= 0) return;
    if (mode == ContentScaleMode::Stretch) {
        Blit(texture, bounds, alpha);
        return;
    }
    float scale = 1.0f;
    if (mode == ContentScaleMode::Fit)
        scale = std::min(bounds.w / static_cast<float>(tw), bounds.h / static_cast<float>(th));
    else if (mode == ContentScaleMode::Fill)
        scale = std::max(bounds.w / static_cast<float>(tw), bounds.h / static_cast<float>(th));
    const float w = tw * scale, h = th * scale;
    float x = bounds.x, y = bounds.y;
    if (horizontal == HorizontalAlignment::Center)
        x += (bounds.w - w) * .5f;
    else if (horizontal == HorizontalAlignment::Right)
        x += bounds.w - w;
    if (vertical == VerticalAlignment::Center)
        y += (bounds.h - h) * .5f;
    else if (vertical == VerticalAlignment::Bottom)
        y += bounds.h - h;
    PushClip(bounds);
    Blit(texture, {x, y, w, h}, alpha);
    PopClip();
}

void Renderer2D::DrawNinePatch(const std::string& path, const Rect& bounds, Rect margins,
                               const bool drawCenter, const std::uint8_t alpha, const float marginScale) {
    const TextureHandle handle = m_assets.Texture(path);
    SDL_Texture* texture = NativeTexture(handle);
    if (!texture || bounds.w <= 0 || bounds.h <= 0) return;
    int width = 0, height = 0;
    AssetCache::TextureSize(handle, width, height);
    if (width <= 0 || height <= 0) return;
    float left = std::clamp(margins.x, 0.0f, static_cast<float>(width)),
          top = std::clamp(margins.y, 0.0f, static_cast<float>(height));
    float right = std::clamp(margins.w, 0.0f, static_cast<float>(width) - left),
          bottom = std::clamp(margins.h, 0.0f, static_cast<float>(height) - top);
    const float scale = std::isfinite(marginScale) && marginScale > 0.0f ? marginScale : 1.0f;
    const float destinationLeft = std::min(left * scale, bounds.w * .5f),
                destinationRight = std::min(right * scale, bounds.w - destinationLeft);
    const float destinationTop = std::min(top * scale, bounds.h * .5f),
                destinationBottom = std::min(bottom * scale, bounds.h - destinationTop);
    const float sourceX[4]{0, left, static_cast<float>(width) - right, static_cast<float>(width)};
    const float sourceY[4]{0, top, static_cast<float>(height) - bottom, static_cast<float>(height)};
    const float destinationX[4]{bounds.x, bounds.x + destinationLeft, bounds.x + bounds.w - destinationRight,
                                bounds.x + bounds.w};
    const float destinationY[4]{bounds.y, bounds.y + destinationTop, bounds.y + bounds.h - destinationBottom,
                                bounds.y + bounds.h};
    // The stretched middle row and column sample half a texel inside their
    // own pixels, so filtering does not bleed the border into them.
    const auto inset = [](float from, float to) {
        return to - from > 1.0f ? std::pair{from + .5f, to - .5f} : std::pair{from, to};
    };
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x) {
            if (!drawCenter && x == 1 && y == 1) continue;
            auto [x0, x1] = x == 1 ? inset(sourceX[1], sourceX[2]) : std::pair{sourceX[x], sourceX[x + 1]};
            auto [y0, y1] = y == 1 ? inset(sourceY[1], sourceY[2]) : std::pair{sourceY[y], sourceY[y + 1]};
            if (x1 - x0 <= 0.0f || y1 - y0 <= 0.0f) continue;
            BlitRegion(texture, {x0, y0, x1 - x0, y1 - y0},
                       {destinationX[x], destinationY[y], destinationX[x + 1] - destinationX[x],
                        destinationY[y + 1] - destinationY[y]},
                       alpha);
        }
}

void Renderer2D::DrawTexture(const TextureHandle texture, const Rect& dst,
                             const std::uint8_t alpha) {
    Blit(NativeTexture(texture), dst, alpha);
}

void Renderer2D::DrawImageRegion(const std::string& path,
                                 const Rect& sourcePixels, const Rect& dst,
                                 const std::uint8_t alpha) {
    BlitRegion(NativeTexture(m_assets.Texture(path)), sourcePixels, dst, alpha);
}

void Renderer2D::DrawImageRegionBlended(const std::string& path,
                                        const Rect& sourcePixels, const Rect& dst,
                                        const std::uint8_t alpha,
                                        const ImageBlendMode blendMode) {
    if (blendMode == ImageBlendMode::Normal)
        return DrawImageRegion(path, sourcePixels, dst, alpha);
    SDL_Texture* texture = NativeTexture(m_assets.Texture(path));
    if (!texture) return;
    SDL_BlendMode previous = SDL_BLENDMODE_BLEND;
    if (!SDL_GetTextureBlendMode(texture, &previous) ||
        !SDL_SetTextureBlendMode(texture, NativeBlendMode(blendMode))) {
        BlitRegion(texture, sourcePixels, dst, alpha);
        return;
    }
    BlitRegion(texture, sourcePixels, dst, alpha);
    (void)SDL_SetTextureBlendMode(texture, previous);
}

void Renderer2D::DrawTextureRegion(const TextureHandle texture,
                                   const Rect& sourcePixels, const Rect& dst,
                                   const std::uint8_t alpha) {
    BlitRegion(NativeTexture(texture), sourcePixels, dst, alpha);
}

void Renderer2D::BlitUntransformed(SDL_Texture* texture) {
    if (!m_renderer || !texture) return;
#if defined(PRISMATIX_WEB_GL_EFFECTS)
    const SDL_FColor white{1, 1, 1, 1};
    const float width = static_cast<float>(m_logicalW), height = static_cast<float>(m_logicalH);
    const SDL_Vertex vertices[4]{{{0, 0}, white, {0, 0}}, {{width, 0}, white, {1, 0}},
        {{width, height}, white, {1, 1}}, {{0, height}, white, {0, 1}}};
    constexpr int indices[6]{0, 1, 2, 0, 2, 3};
    (void)RenderGeometry(texture, vertices, 4, indices, 6);
#else
    SDL_FRect destination{0.0f, 0.0f, static_cast<float>(m_logicalW),
                          static_cast<float>(m_logicalH)};
    MixDigest(reinterpret_cast<std::uintptr_t>(texture));
    (void)SDL_RenderTexture(m_renderer, texture, nullptr, &destination);
#endif
}

bool Renderer2D::BeginComposition() {
    if (!m_renderer || m_logicalW <= 0 || m_logicalH <= 0) return false;
    SDL_Texture* texture = SDL_CreateTexture(
        m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET,
        m_logicalW, m_logicalH);
    if (!texture) return false;
    (void)SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    (void)SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    if (!SDL_SetRenderTarget(m_renderer, texture)) {
        SDL_DestroyTexture(texture);
        return false;
    }

    std::uint8_t red = 0, green = 0, blue = 0, alpha = 0;
    (void)SDL_GetRenderDrawColor(m_renderer, &red, &green, &blue, &alpha);
    const bool clipEnabled = SDL_RenderClipEnabled(m_renderer);
    SDL_Rect clip{};
    if (clipEnabled) (void)SDL_GetRenderClipRect(m_renderer, &clip);
    (void)SDL_SetRenderClipRect(m_renderer, nullptr);
    (void)SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
    if (!SDL_RenderClear(m_renderer)) {
        (void)SDL_SetRenderTarget(m_renderer, previous);
        SDL_DestroyTexture(texture);
        (void)SDL_SetRenderDrawColor(m_renderer, red, green, blue, alpha);
        if (clipEnabled) (void)SDL_SetRenderClipRect(m_renderer, &clip);
        return false;
    }
    (void)SDL_SetRenderDrawColor(m_renderer, red, green, blue, alpha);
    if (clipEnabled) (void)SDL_SetRenderClipRect(m_renderer, &clip);
    m_compositionStack.push_back({texture, previous});
    return true;
}

bool Renderer2D::EndComposition(
    const std::string_view effect, const float progress,
    const float randomSeed,
    const std::array<std::array<float, 4>, 8>& parameters,
    const Rect& viewport, const bool premultiplied) {
    if (m_compositionStack.empty() || !m_renderer) return false;
    const CompositionState composition = m_compositionStack.back();
    m_compositionStack.pop_back();
    (void)SDL_SetRenderTarget(m_renderer, composition.previousTarget);
    if (premultiplied)
        (void)SDL_SetTextureBlendMode(composition.texture, PremultipliedBlendMode());
    const bool active = BeginNodeEffect(effect, progress, randomSeed,
                                        parameters, viewport);
    BlitUntransformed(composition.texture);
    if (active) EndNodeEffect();
    SDL_DestroyTexture(composition.texture);
    return active;
}

bool Renderer2D::ClearMaskTarget(SDL_Texture* texture) {
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    if (!SDL_SetRenderTarget(m_renderer, texture)) return false;
    std::uint8_t red = 0, green = 0, blue = 0, alpha = 0;
    (void)SDL_GetRenderDrawColor(m_renderer, &red, &green, &blue, &alpha);
    const bool clipEnabled = SDL_RenderClipEnabled(m_renderer);
    SDL_Rect clip{};
    if (clipEnabled) (void)SDL_GetRenderClipRect(m_renderer, &clip);
    (void)SDL_SetRenderClipRect(m_renderer, nullptr);
    (void)SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
    const bool cleared = SDL_RenderClear(m_renderer);
    (void)SDL_SetRenderDrawColor(m_renderer, red, green, blue, alpha);
    if (clipEnabled) (void)SDL_SetRenderClipRect(m_renderer, &clip);
    if (!cleared) (void)SDL_SetRenderTarget(m_renderer, previous);
    return cleared;
}

void Renderer2D::DestroyMaskTargets() {
    if (m_maskActive && m_renderer)
        (void)SDL_SetRenderTarget(m_renderer, m_maskPreviousTarget);
    m_maskActive = false;
    m_maskCoverageActive = false;
    m_maskPreviousTarget = nullptr;
    if (m_maskContentTarget) SDL_DestroyTexture(m_maskContentTarget);
    if (m_maskCoverageTarget) SDL_DestroyTexture(m_maskCoverageTarget);
    m_maskContentTarget = nullptr;
    m_maskCoverageTarget = nullptr;
}

bool Renderer2D::BeginAlphaMask() {
    if (!m_renderer || m_maskActive || m_logicalW <= 0 || m_logicalH <= 0)
        return false;
    if (!m_maskContentTarget || !m_maskCoverageTarget) {
        DestroyMaskTargets();
        m_maskContentTarget = SDL_CreateTexture(m_renderer, kRenderTargetFormat,
            SDL_TEXTUREACCESS_TARGET, m_logicalW, m_logicalH);
        m_maskCoverageTarget = SDL_CreateTexture(m_renderer, kRenderTargetFormat,
            SDL_TEXTUREACCESS_TARGET, m_logicalW, m_logicalH);
        if (!m_maskContentTarget || !m_maskCoverageTarget ||
            !SDL_SetTextureBlendMode(m_maskContentTarget, PremultipliedBlendMode()) ||
            !SDL_SetTextureBlendMode(m_maskCoverageTarget, AlphaCoverageBlendMode())) {
            DestroyMaskTargets();
            return false;
        }
        (void)SDL_SetTextureScaleMode(m_maskContentTarget, SDL_SCALEMODE_LINEAR);
        (void)SDL_SetTextureScaleMode(m_maskCoverageTarget, SDL_SCALEMODE_LINEAR);
    }
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    if (!ClearMaskTarget(m_maskContentTarget)) return false;
    m_maskPreviousTarget = previous;
    m_maskActive = true;
    m_maskCoverageActive = false;
    return true;
}

bool Renderer2D::BeginAlphaMaskCoverage() {
    if (!m_maskActive || m_maskCoverageActive || !m_maskCoverageTarget)
        return false;
    if (!ClearMaskTarget(m_maskCoverageTarget)) return false;
    m_maskCoverageActive = true;
    return true;
}

void Renderer2D::EndAlphaMask(const bool composite, const bool inverted) {
    if (!m_maskActive || !m_renderer) return;
    MixDigest((composite ? 2u : 0u) | (inverted ? 1u : 0u) | 0x40u);
    bool ready = composite && m_maskCoverageActive &&
        SDL_SetTextureBlendMode(m_maskCoverageTarget,
            inverted ? InvertedCoverageBlendMode() : AlphaCoverageBlendMode()) &&
        SDL_SetRenderTarget(m_renderer, m_maskContentTarget);
    if (ready) {
        const bool clipEnabled = SDL_RenderClipEnabled(m_renderer);
        SDL_Rect clip{};
        if (clipEnabled) (void)SDL_GetRenderClipRect(m_renderer, &clip);
        (void)SDL_SetRenderClipRect(m_renderer, nullptr);
        SDL_FRect destination{0, 0, static_cast<float>(m_logicalW),
                              static_cast<float>(m_logicalH)};
        ready = SDL_RenderTexture(m_renderer, m_maskCoverageTarget, nullptr,
                                  &destination);
        if (clipEnabled) (void)SDL_SetRenderClipRect(m_renderer, &clip);
    }
    const bool restored = SDL_SetRenderTarget(m_renderer, m_maskPreviousTarget);
    if (ready && restored) BlitUntransformed(m_maskContentTarget);
    m_maskPreviousTarget = nullptr;
    m_maskCoverageActive = false;
    m_maskActive = false;
}

void Renderer2D::DrawSpriteBatch(
    const std::string& texturePath,
    const std::vector<SpriteBatchItem>& items) {
    if (items.empty()) return;
    SDL_Texture* texture = texturePath.empty()
                               ? nullptr
                               : NativeTexture(m_assets.Texture(texturePath));
    if (!texturePath.empty() && !texture) return;
    float textureWidth = 1.0f;
    float textureHeight = 1.0f;
    if (texture &&
        (!SDL_GetTextureSize(texture, &textureWidth, &textureHeight) ||
         textureWidth <= 0.0f || textureHeight <= 0.0f))
        return;

    std::vector<SDL_Vertex> vertices;
    std::vector<int> indices;
    vertices.reserve(items.size() * 4u);
    indices.reserve(items.size() * 6u);
    for (const auto& item : items) {
        if (item.destination.w <= 0.0f || item.destination.h <= 0.0f ||
            !std::isfinite(item.rotation))
            continue;
        const float centerX = item.destination.x + item.destination.w * 0.5f;
        const float centerY = item.destination.y + item.destination.h * 0.5f;
        const float radians = item.rotation * 0.017453292519943295f;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        const auto corner = [&](const float x, const float y) {
            const float dx = x - centerX;
            const float dy = y - centerY;
            return TransformPoint({centerX + dx * cosine - dy * sine,
                                   centerY + dx * sine + dy * cosine});
        };
        const auto p0 = corner(item.destination.x, item.destination.y);
        const auto p1 = corner(item.destination.x + item.destination.w,
                               item.destination.y);
        const auto p2 = corner(item.destination.x + item.destination.w,
                               item.destination.y + item.destination.h);
        const auto p3 = corner(item.destination.x,
                               item.destination.y + item.destination.h);
        const SDL_FColor color = ToFColor(TransformColor(item.color));
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        if (texture && item.source.w > 0.0f && item.source.h > 0.0f) {
            const float divisorX = item.sourceNormalized ? 1.0f : textureWidth;
            const float divisorY = item.sourceNormalized ? 1.0f : textureHeight;
            u0 = item.source.x / divisorX;
            v0 = item.source.y / divisorY;
            u1 = (item.source.x + item.source.w) / divisorX;
            v1 = (item.source.y + item.source.h) / divisorY;
        }
        const int base = static_cast<int>(vertices.size());
        vertices.insert(vertices.end(),
                        {{{p0.x, p0.y}, color, {u0, v0}},
                         {{p1.x, p1.y}, color, {u1, v0}},
                         {{p2.x, p2.y}, color, {u1, v1}},
                         {{p3.x, p3.y}, color, {u0, v1}}});
        indices.insert(indices.end(),
                       {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    if (vertices.empty()) return;
    SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    if (RenderGeometry(texture, vertices.data(),
                           static_cast<int>(vertices.size()), indices.data(),
                           static_cast<int>(indices.size()))) {
        ++m_geometryBatchCount;
        m_geometryBatchItems += vertices.size() / 4u;
    }
}

Rect Renderer2D::DrawImageAuto(const std::string& path, DisplayMode mode, std::uint8_t alpha, int offsetX,
                               int offsetY, float scale, Shadow shadow) {
    const TextureHandle handle = m_assets.Texture(path);
    SDL_Texture* tex = NativeTexture(handle);
    if (!tex) {
        return {};
    }
    int tw = 0, th = 0;
    AssetCache::TextureSize(handle, tw, th);
    if (tw <= 0 || th <= 0) {
        return {};
    }

    const float rw = static_cast<float>(m_logicalW);
    const float rh = static_cast<float>(m_logicalH);
    float w = tw * scale;
    float h = th * scale;
    float x = 0.0f, y = 0.0f;

    switch (mode) {
        case DisplayMode::TopLeft:
            x = 0, y = 0;
            break;
        case DisplayMode::TopRight:
            x = rw - w, y = 0;
            break;
        case DisplayMode::BottomLeft:
            x = 0, y = rh - h;
            break;
        case DisplayMode::BottomRight:
            x = rw - w, y = rh - h;
            break;
        case DisplayMode::Top:
            x = (rw - w) * 0.5f, y = 0;
            break;
        case DisplayMode::Bottom:
            x = (rw - w) * 0.5f, y = rh - h;
            break;
        case DisplayMode::Left:
            x = 0, y = (rh - h) * 0.5f;
            break;
        case DisplayMode::Right:
            x = rw - w, y = (rh - h) * 0.5f;
            break;
        case DisplayMode::Center:
            x = (rw - w) * 0.5f, y = (rh - h) * 0.5f;
            break;
        case DisplayMode::FitWidthBottom: {
            const float s = (rw / tw) * scale;
            w = tw * s, h = th * s, x = 0, y = rh - h;
            break;
        }
        case DisplayMode::Fit: {
            const float s = std::min(rw / tw, rh / th) * scale;
            w = tw * s, h = th * s, x = (rw - w) * 0.5f, y = (rh - h) * 0.5f;
            break;
        }
        case DisplayMode::Fill: {
            const float s = std::max(rw / tw, rh / th) * scale;
            w = tw * s, h = th * s, x = (rw - w) * 0.5f, y = (rh - h) * 0.5f;
            break;
        }
    }

    x += offsetX;
    y += offsetY;
    const Rect dst{ x, y, w, h };

    if (shadow.enabled) {
        SDL_SetTextureColorMod(tex, 0, 0, 0);
        Blit(tex, Rect{ x + shadow.offsetX, y + shadow.offsetY, w, h }, shadow.alpha);
        SDL_SetTextureColorMod(tex, 255, 255, 255);
    }
    Blit(tex, dst, alpha);
    return dst;
}

// Raw extension drawing ------------------------------------------------------

namespace {

SDL_BlendMode RawNativeBlend(const RawBlendMode mode) {
    switch (mode) {
    case RawBlendMode::Premultiplied: return PremultipliedBlendMode();
    case RawBlendMode::Additive: return SDL_BLENDMODE_ADD;
    case RawBlendMode::Multiply: return SDL_BLENDMODE_MUL;
    case RawBlendMode::Replace: return SDL_BLENDMODE_NONE;
    case RawBlendMode::Normal: break;
    }
    return SDL_BLENDMODE_BLEND;
}

}  // namespace

TextureResource Renderer2D::CreateRawTexture(const int width, const int height,
                                             const bool linear) {
    if (!m_renderer || width <= 0 || height <= 0) return {};
    auto texture = TextureResource::CreateStreaming(
        TextureBackend::SdlRenderer, m_renderer, StreamingTextureFormat::Rgba32,
        width, height);
    if (!texture) return {};
    (void)texture.SetLinearSampling(linear);
    (void)texture.SetAlphaBlend(true);
    // A new streaming texture's contents are undefined: start transparent.
    const std::vector<std::uint8_t> clear(
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0);
    (void)texture.Update(clear.data(), static_cast<std::size_t>(width) * 4u);
    return texture;
}

TextureResource Renderer2D::CreateRawTarget(const int width, const int height,
                                            const bool linear) {
    if (!m_renderer || width <= 0 || height <= 0) return {};
    SDL_Texture* native = SDL_CreateTexture(m_renderer, kRenderTargetFormat,
                                            SDL_TEXTUREACCESS_TARGET, width, height);
    auto texture = TextureResource::Adopt(TextureBackend::SdlRenderer, native,
                                          width, height);
    if (!texture) return {};
    (void)texture.SetLinearSampling(linear);
    (void)SDL_SetTextureBlendMode(native, PremultipliedBlendMode());
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    if (SDL_SetRenderTarget(m_renderer, native)) {
        (void)SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
        (void)SDL_RenderClear(m_renderer);
    }
    (void)SDL_SetRenderTarget(m_renderer, previous);
    return texture;
}

bool Renderer2D::UpdateRawTexture(TextureResource& texture, const Rect& region,
                                  const std::uint8_t* pixels,
                                  const std::size_t pitchBytes) {
    auto* native = static_cast<SDL_Texture*>(
        texture.Native(TextureBackend::SdlRenderer));
    if (!native || !pixels || pitchBytes == 0 ||
        pitchBytes > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return false;
    const SDL_Rect rect{static_cast<int>(region.x), static_cast<int>(region.y),
                        static_cast<int>(region.w), static_cast<int>(region.h)};
    if (rect.x < 0 || rect.y < 0 || rect.w <= 0 || rect.h <= 0 ||
        rect.x > texture.Handle().Width() - rect.w ||
        rect.y > texture.Handle().Height() - rect.h)
        return false;
    // New pixels under the same texture: the frames that draw it change.
    MixDigest(++m_rawUploads);
    return SDL_UpdateTexture(native, &rect, pixels, static_cast<int>(pitchBytes));
}

bool Renderer2D::BeginRawTarget(const TextureHandle target,
                                const std::optional<Color> clear) {
    auto* native = NativeTexture(target);
    if (!m_renderer || !native || m_rawTarget) return false;
    MixDigest(reinterpret_cast<std::uintptr_t>(native));
    if (clear) MixDigest(&*clear, sizeof(Color));
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    if (!SDL_SetRenderTarget(m_renderer, native)) return false;
    // SDL keeps viewport and clip per target; the renderer's own transform,
    // camera and clip stack describe the screen, so they are set aside.
    m_rawTarget = RawTargetState{previous, std::move(m_transformStack),
                                 std::move(m_clipStack)};
    m_transformStack = {TransformState{}};
    m_clipStack.clear();
    std::swap(m_camX, m_rawTargetCamera.first);
    std::swap(m_camY, m_rawTargetCamera.second);
    (void)SDL_SetRenderClipRect(m_renderer, nullptr);
    if (clear) {
        (void)SDL_SetRenderDrawColor(m_renderer, clear->r, clear->g, clear->b,
                                     clear->a);
        (void)SDL_RenderClear(m_renderer);
    }
    return true;
}

void Renderer2D::EndRawTarget() {
    if (!m_rawTarget) return;
    (void)SDL_SetRenderTarget(m_renderer, m_rawTarget->previousTarget);
    m_transformStack = std::move(m_rawTarget->transforms);
    m_clipStack = std::move(m_rawTarget->clips);
    std::swap(m_camX, m_rawTargetCamera.first);
    std::swap(m_camY, m_rawTargetCamera.second);
    m_rawTarget.reset();
}

void Renderer2D::DrawRawGeometry(const TextureHandle texture,
                                 const RawVertex* vertices, const int vertexCount,
                                 const int* indices, const int indexCount,
                                 const RawBlendMode blend,
                                 const AffineTransform2D& transform) {
    if (!m_renderer || !vertices || vertexCount <= 0) return;
    SDL_Texture* native = NativeTexture(texture);
    if (texture && !native) return;
    const Color modulate = TransformColor({255, 255, 255, 255});
    const float mr = modulate.r / 255.0f, mg = modulate.g / 255.0f,
                mb = modulate.b / 255.0f, ma = modulate.a / 255.0f;
    std::vector<SDL_Vertex> converted(static_cast<std::size_t>(vertexCount));
    for (int index = 0; index < vertexCount; ++index) {
        const auto& source = vertices[index];
        const Vec2 local{transform.a * source.x + transform.c * source.y + transform.tx,
                         transform.b * source.x + transform.d * source.y + transform.ty};
        const Vec2 point = TransformPoint(local);
        auto& out = converted[static_cast<std::size_t>(index)];
        out.position = SDL_FPoint{point.x, point.y};
        out.color = SDL_FColor{std::clamp(source.r, 0.0f, 1.0f) * mr,
                               std::clamp(source.g, 0.0f, 1.0f) * mg,
                               std::clamp(source.b, 0.0f, 1.0f) * mb,
                               std::clamp(source.a, 0.0f, 1.0f) * ma};
        out.tex_coord = SDL_FPoint{source.u, source.v};
    }
    const SDL_BlendMode mode = RawNativeBlend(blend);
    if (native) {
        SDL_BlendMode previous = SDL_BLENDMODE_BLEND;
        if (!SDL_GetTextureBlendMode(native, &previous) ||
            !SDL_SetTextureBlendMode(native, mode))
            return;
        (void)RenderGeometry(native, converted.data(), vertexCount, indices,
                             indexCount);
        (void)SDL_SetTextureBlendMode(native, previous);
    } else {
        (void)SDL_SetRenderDrawBlendMode(m_renderer, mode);
        (void)RenderGeometry(nullptr, converted.data(), vertexCount, indices,
                             indexCount);
        (void)SDL_SetRenderDrawBlendMode(m_renderer, SDL_BLENDMODE_BLEND);
    }
    ++m_geometryBatchCount;
    m_geometryBatchItems += static_cast<std::uint64_t>(vertexCount);
}

void Renderer2D::DrawSpriteBatch(const TextureHandle texture,
                                 const std::vector<SpriteBatchItem>& items,
                                 const RawBlendMode blend) {
    if (items.empty()) return;
    std::vector<RawVertex> vertices;
    std::vector<int> indices;
    vertices.reserve(items.size() * 4u);
    indices.reserve(items.size() * 6u);
    for (const auto& item : items) {
        if (item.destination.w <= 0.0f || item.destination.h <= 0.0f || !std::isfinite(item.rotation) ||
            item.color.a == 0)
            continue;
        const float centerX = item.destination.x + item.destination.w * 0.5f;
        const float centerY = item.destination.y + item.destination.h * 0.5f;
        const float radians = item.rotation * 0.017453292519943295f;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        const float r = item.color.r / 255.0f, g = item.color.g / 255.0f, b = item.color.b / 255.0f,
                    a = item.color.a / 255.0f;
        const float u0 = item.source.x, v0 = item.source.y;
        const float u1 = item.source.x + item.source.w, v1 = item.source.y + item.source.h;
        const auto corner = [&](const float x, const float y, const float u, const float v) {
            const float dx = x - centerX;
            const float dy = y - centerY;
            return RawVertex{centerX + dx * cosine - dy * sine, centerY + dx * sine + dy * cosine, u, v, r, g, b, a};
        };
        const int base = static_cast<int>(vertices.size());
        const Rect& d = item.destination;
        vertices.push_back(corner(d.x, d.y, u0, v0));
        vertices.push_back(corner(d.x + d.w, d.y, u1, v0));
        vertices.push_back(corner(d.x + d.w, d.y + d.h, u1, v1));
        vertices.push_back(corner(d.x, d.y + d.h, u0, v1));
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    if (vertices.empty()) return;
    DrawRawGeometry(texture, vertices.data(), static_cast<int>(vertices.size()), indices.data(),
                    static_cast<int>(indices.size()), blend, {});
}

TextureHandle Renderer2D::BuiltinParticleAtlas() {
    if (m_particleAtlas || !m_renderer) return m_particleAtlas.Handle();
    constexpr int kCell = 64;
    constexpr int kWidth = kCell * 4;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kWidth) * kCell * 4u, 0);
    const auto put = [&](const int cell, const int x, const int y, const float shade, const float alpha) {
        const std::size_t at = (static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(cell * kCell + x)) * 4u;
        const auto byte = [](const float value) {
            return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
        };
        pixels[at] = pixels[at + 1] = pixels[at + 2] = byte(shade);
        pixels[at + 3] = byte(alpha);
    };
    const auto smooth = [](const float edge0, const float edge1, const float value) {
        const float t = std::clamp((value - edge0) / (edge1 - edge0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    for (int y = 0; y < kCell; ++y) {
        for (int x = 0; x < kCell; ++x) {
            // -1 .. 1 across the cell, sampled at pixel centres.
            const float nx = (static_cast<float>(x) + 0.5f) / kCell * 2.0f - 1.0f;
            const float ny = (static_cast<float>(y) + 0.5f) / kCell * 2.0f - 1.0f;
            const float r = std::sqrt(nx * nx + ny * ny);
            // 0: a soft dot (snow), solid in the middle, feathered edge.
            put(0, x, y, 1.0f, 1.0f - smooth(0.35f, 1.0f, r));
            // 1: a rain streak, thin across, tapering at both ends, the
            // lower end brighter (the drop's head).
            // Wide across the cell: a streak is drawn a few pixels wide,
            // so the cell's width is all of its width.
            const float across = std::exp(-(nx * nx) / (2.0f * 0.42f * 0.42f));
            const float along = smooth(-1.0f, -0.2f, ny) * (1.0f - smooth(0.75f, 1.0f, ny));
            put(1, x, y, 1.0f, across * along * (0.55f + 0.45f * (ny * 0.5f + 0.5f)));
            // 2: a petal, an oval with a notch at its tip, lighter at the
            // heart and a little darker at the edge.
            const float oval = std::sqrt((nx / 0.62f) * (nx / 0.62f) + (ny / 0.92f) * (ny / 0.92f));
            const float notch = std::sqrt(nx * nx * 9.0f + (ny + 0.98f) * (ny + 0.98f) * 4.0f);
            const float petal = (1.0f - smooth(0.88f, 1.0f, oval)) * smooth(0.55f, 0.75f, notch);
            put(2, x, y, 1.0f - 0.16f * smooth(0.2f, 1.0f, oval), petal);
            // 3: a glow (dust, embers): a bright core in a soft halo.
            put(3, x, y, 1.0f, std::clamp(std::exp(-r * r * 4.0f) + 0.3f * std::exp(-r * r * 1.5f) - 0.06f, 0.0f, 1.0f));
        }
    }
    m_particleAtlas = CreateRawTexture(kWidth, kCell, true);
    if (m_particleAtlas)
        (void)UpdateRawTexture(m_particleAtlas, {0.0f, 0.0f, static_cast<float>(kWidth), static_cast<float>(kCell)},
                               pixels.data(), static_cast<std::size_t>(kWidth) * 4u);
    return m_particleAtlas.Handle();
}

std::string Renderer2D::BackendName() const {
    const char* name = m_renderer ? SDL_GetRendererName(m_renderer) : nullptr;
    return name ? name : "none";
}

}  // namespace px::graphics
