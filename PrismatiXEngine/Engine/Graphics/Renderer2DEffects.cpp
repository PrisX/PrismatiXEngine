// Renderer2D: custom and built-in screen effects, rule transitions and the
// presentation hold.
#include "Engine/Graphics/Renderer2D.h"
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

Status Renderer2D::RegisterScreenEffect(ScreenEffectDefinition definition) {
    const bool validId = !definition.id.empty() && definition.id.size() <= 128 &&
                         std::ranges::all_of(definition.id, [](const unsigned char c) {
                             return std::isalnum(c) || c == '.' || c == '_' || c == '-';
                         });
    const bool validOperation =
        definition.operation == "none" || definition.operation == "fade" ||
        definition.operation == "crossfade" ||
        definition.operation == "slide-left" ||
        definition.operation == "slide-right" || definition.operation == "tiles" ||
        (definition.operation == "custom" &&
         m_compositor.HasCustomEffect(definition.customEffect, "transition"));
    if (!validId || !validOperation || definition.columns < 1 ||
        definition.columns > 64 || definition.rows < 1 || definition.rows > 64 ||
        !std::isfinite(definition.stagger) || definition.stagger < 0.0f ||
        definition.stagger > 1.0f ||
        (definition.order != "row-major" && definition.order != "column-major" &&
         definition.order != "reverse")) {
        return Status::Fail(diag::Diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXGFX7610",
            .category = "Graphics.ScreenEffect",
            .message = "Screen effect definition is invalid",
            .details = definition.id});
    }
    m_screenEffectDefinitions.insert_or_assign(definition.id,
                                                std::move(definition));
    return Status::Ok();
}

bool Renderer2D::LoadCustomEffects(
    const std::vector<CustomEffectDescriptor>& effects, const io::VFS& vfs) {
    for (const auto& effect : effects) {
        if (effect.targetLayer != "transition") continue;
        const auto existing = m_screenEffectDefinitions.find(effect.id);
        if (existing != m_screenEffectDefinitions.end() &&
            existing->second.operation != "custom")
            return false;
    }
    if (!m_compositor.LoadCustomEffects(effects, vfs)) return false;
    std::erase_if(m_screenEffectDefinitions, [](const auto& entry) {
        return entry.second.operation == "custom";
    });
    for (const auto& id : m_compositor.CustomEffectIds()) {
        if (m_compositor.CustomEffectTarget(id) != "transition") continue;
        if (const auto existing = m_screenEffectDefinitions.find(id);
            existing != m_screenEffectDefinitions.end())
            return false;
        ScreenEffectDefinition definition;
        definition.id = id;
        definition.operation = "custom";
        definition.customEffect = id;
        m_screenEffectDefinitions.emplace(id, std::move(definition));
    }
    return true;
}

bool Renderer2D::HasScreenEffect(const std::string_view id) const {
    return m_screenEffectDefinitions.contains(std::string(id));
}

std::vector<std::string> Renderer2D::ScreenEffectIds() const {
    std::vector<std::string> result;
    result.reserve(m_screenEffectDefinitions.size());
    for (const auto& [id, _] : m_screenEffectDefinitions) result.push_back(id);
    std::ranges::sort(result);
    return result;
}

bool Renderer2D::BeginPresentationHold() {
    if (!EnsureFrameTargets()) return false;
    if (!m_presentationHoldTarget) {
        m_presentationHoldTarget = SDL_CreateTexture(
            m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET,
            m_logicalW, m_logicalH);
        if (!m_presentationHoldTarget) return false;
        (void)SDL_SetTextureBlendMode(m_presentationHoldTarget,
                                      SDL_BLENDMODE_BLEND);
        (void)SDL_SetTextureScaleMode(m_presentationHoldTarget,
                                      SDL_SCALEMODE_LINEAR);
    }
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    if (!SDL_SetRenderTarget(m_renderer, m_presentationHoldTarget)) return false;
    std::uint8_t red = 0, green = 0, blue = 0, alpha = 0;
    (void)SDL_GetRenderDrawColor(m_renderer, &red, &green, &blue, &alpha);
    (void)SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
    (void)SDL_RenderClear(m_renderer);
    const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                             static_cast<float>(m_logicalH)};
    const bool copied = SDL_RenderTexture(m_renderer, m_presentedTarget,
                                          nullptr, &viewport);
    (void)SDL_SetRenderTarget(m_renderer, previous);
    (void)SDL_SetRenderDrawColor(m_renderer, red, green, blue, alpha);
    if (copied) m_presentationHoldActive = true;
    return copied;
}

ScreenEffectHandle Renderer2D::PlayScreenEffect(const std::string_view id,
    const float durationSeconds,
    const CustomEffectNamedParameters* parameters,
    const bool easeInOut) {
    const auto found = m_screenEffectDefinitions.find(std::string(id));
    if (found == m_screenEffectDefinitions.end() ||
        !std::isfinite(durationSeconds) || durationSeconds < 0.0f)
        return 0;
    std::array<std::array<float, 4>, 8> resolvedParameters{};
    if (found->second.operation == "custom") {
        const auto resolved = parameters
            ? m_compositor.ResolveCustomEffectParameters(
                  found->second.customEffect, *parameters)
            : m_compositor.CustomEffectDefaults(found->second.customEffect);
        if (!resolved) return 0;
        resolvedParameters = *resolved;
    } else if (parameters) {
        return 0;
    }
    if (m_activeScreenEffect)
        FinishScreenEffect(ScreenEffectStatus::Cancelled);
    const ScreenEffectHandle handle = m_nextScreenEffectHandle++;
    if (found->second.operation == "none" || durationSeconds <= 0.0f) {
        m_screenEffectStates[handle] = ScreenEffectStatus::Completed;
        return handle;
    }
    if (!EnsureFrameTargets()) return 0;
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    SDL_SetRenderTarget(m_renderer, m_outgoingTarget);
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
    SDL_RenderClear(m_renderer);
    const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                             static_cast<float>(m_logicalH)};
    SDL_RenderTexture(m_renderer, m_presentedTarget, nullptr, &viewport);
    SDL_SetRenderTarget(m_renderer, previous);
    ScreenEffectPlayback playback;
    playback.handle = handle;
    playback.effect = found->second.id;
    playback.durationSeconds = durationSeconds;
    playback.easeInOut = easeInOut;
    playback.status = ScreenEffectStatus::Playing;
    playback.randomSeed = static_cast<float>(
        (handle * 2654435761ull) & 0x00ffffffu);
    playback.parameters = resolvedParameters;
    m_activeScreenEffect = std::move(playback);
    m_screenEffectStates[handle] = ScreenEffectStatus::Playing;
    return handle;
}

namespace {
// The rule's red channel, resampled to the screen; reversed, light parts
// change first.
std::shared_ptr<const RuleMask> BuildRuleMask(SDL_Surface* rgba, const bool reverse) {
    auto mask = std::make_shared<RuleMask>();
    const int width = rgba->w;
    const int height = rgba->h;
    mask->width = width;
    mask->height = height;
    mask->values.resize(static_cast<std::size_t>(width) * height);
    mask->rowMin.assign(static_cast<std::size_t>(height), 255);
    mask->rowMax.assign(static_cast<std::size_t>(height), 0);
    const auto* pixels = static_cast<const std::uint8_t*>(rgba->pixels);
    for (int row = 0; row < height; ++row) {
        const std::uint8_t* line = pixels + static_cast<std::size_t>(row) * rgba->pitch;
        std::uint8_t* out = mask->values.data() + static_cast<std::size_t>(row) * width;
        std::uint8_t low = 255, high = 0;
        for (int col = 0; col < width; ++col) {
            const std::uint8_t value = reverse ? static_cast<std::uint8_t>(255 - line[col * 4]) : line[col * 4];
            out[col] = value;
            low = std::min(low, value);
            high = std::max(high, value);
        }
        mask->rowMin[static_cast<std::size_t>(row)] = low;
        mask->rowMax[static_cast<std::size_t>(row)] = high;
    }
    return mask;
}
}  // namespace

ScreenEffectHandle Renderer2D::PlayRuleScreenTransition(
    const std::string& rulePath, const float durationSeconds, const float softness, const bool reverse) {
    if (!std::isfinite(durationSeconds) || durationSeconds <= 0.0f ||
        m_logicalW <= 0 || m_logicalH <= 0)
        return PlayScreenEffect("crossfade", durationSeconds);
    const int width = m_logicalW;
    const int height = m_logicalH;
    RuleMaskKey key{rulePath, width, height, reverse};
    std::shared_ptr<const RuleMask> mask = m_ruleMasks.Find(key);
    if (!mask) {
        if (diag::FrameProfiler::Instance().Enabled())
            diag::FrameProfiler::Instance().Note("rule-build:" + rulePath);
        SDL_Surface* rule = LoadRuleSurface(rulePath);
        if (!rule) return PlayScreenEffect("crossfade", durationSeconds);
        SDL_Surface* scaled = rule->w == width && rule->h == height
            ? rule : SDL_ScaleSurface(rule, width, height, SDL_SCALEMODE_LINEAR);
        if (scaled != rule) SDL_DestroySurface(rule);
        if (!scaled) return PlayScreenEffect("crossfade", durationSeconds);
        mask = BuildRuleMask(scaled, reverse);
        SDL_DestroySurface(scaled);
        m_ruleMasks.Insert(std::move(key), mask);
    }
    const float edge = std::isfinite(softness) ? std::clamp(softness, 0.0f, 1.0f) : 0.25f;
    m_ruleScreen = RuleScreenTransition{
        .mask = std::move(mask),
        .edgeLevels = std::max(1, static_cast<int>(std::lround(edge * 255.0f)))};
    m_ruleScreenPixels.assign(static_cast<std::size_t>(width) * height * 4u, 255);
    if (!m_ruleScreenMask) {
        m_ruleScreenMask = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_ABGR8888,
                                             SDL_TEXTUREACCESS_STREAMING, width, height);
        m_ruleScreenMasked = SDL_CreateTexture(m_renderer, kRenderTargetFormat,
                                               SDL_TEXTUREACCESS_TARGET, width, height);
        // Keeps the outgoing colour and multiplies its alpha by the mask.
        const SDL_BlendMode maskAlpha = SDL_ComposeCustomBlendMode(
            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
            SDL_BLENDFACTOR_DST_ALPHA, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD);
        if (!m_ruleScreenMask || !m_ruleScreenMasked ||
            !SDL_SetTextureBlendMode(m_ruleScreenMask, maskAlpha)) {
            DestroyRuleScreenTargets();
            return PlayScreenEffect("crossfade", durationSeconds);
        }
        (void)SDL_SetTextureBlendMode(m_ruleScreenMasked, SDL_BLENDMODE_BLEND);
    }
    return PlayScreenEffect("rule", durationSeconds);
}

void Renderer2D::RenderRuleScreenTransition(const float progress) {
    const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                             static_cast<float>(m_logicalH)};
    if (!m_ruleScreen || !m_ruleScreen->mask || !m_ruleScreenMask || !m_ruleScreenMasked) {
        SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
        return;
    }
    auto& rule = *m_ruleScreen;
    const RuleMask& mask = *rule.mask;
    // Rule values below the sweeping threshold have dissolved; edgeLevels
    // rule levels form the soft edge. Only rows holding a changed level are
    // rewritten, so a sweeping band costs a band, not the whole mask.
    const float edgeLevels = static_cast<float>(rule.edgeLevels);
    const float threshold = progress * (255.0f + edgeLevels);
    std::array<std::uint8_t, 256> alpha{};
    int changedLow = 256;
    int changedHigh = -1;
    for (int value = 0; value < 256; ++value) {
        const float a = (static_cast<float>(value) + edgeLevels - threshold) *
                        (255.0f / edgeLevels);
        alpha[static_cast<std::size_t>(value)] =
            static_cast<std::uint8_t>(std::clamp(a, 0.0f, 255.0f));
        if (!rule.uploaded || alpha[static_cast<std::size_t>(value)] !=
                                  rule.alphaByRule[static_cast<std::size_t>(value)]) {
            changedLow = std::min(changedLow, value);
            changedHigh = std::max(changedHigh, value);
        }
    }
    if (changedHigh >= 0) {
        const auto width = static_cast<std::size_t>(mask.width);
        int firstRow = -1;
        int lastRow = -1;
        for (int row = 0; row < mask.height; ++row) {
            const auto index = static_cast<std::size_t>(row);
            if (rule.uploaded && (mask.rowMax[index] < changedLow ||
                                  mask.rowMin[index] > changedHigh))
                continue;
            const std::uint8_t* values = mask.values.data() + index * width;
            std::uint8_t* pixels = m_ruleScreenPixels.data() + index * width * 4u;
            for (std::size_t col = 0; col < width; ++col)
                pixels[col * 4u + 3u] = alpha[values[col]];
            if (firstRow < 0) firstRow = row;
            lastRow = row;
        }
        if (firstRow >= 0) {
            const SDL_Rect rows{0, firstRow, mask.width, lastRow - firstRow + 1};
            (void)SDL_UpdateTexture(
                m_ruleScreenMask, &rows,
                m_ruleScreenPixels.data() + static_cast<std::size_t>(firstRow) * width * 4u,
                static_cast<int>(width * 4u));
        }
        rule.alphaByRule = alpha;
        rule.uploaded = true;
    }
    SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
    SDL_SetRenderTarget(m_renderer, m_ruleScreenMasked);
    (void)SDL_SetTextureBlendMode(m_outgoingTarget, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(m_renderer, m_outgoingTarget, nullptr, &viewport);
    (void)SDL_SetTextureBlendMode(m_outgoingTarget, SDL_BLENDMODE_BLEND);
    SDL_RenderTexture(m_renderer, m_ruleScreenMask, nullptr, &viewport);
    SDL_SetRenderTarget(m_renderer, previous);
    SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
    SDL_RenderTexture(m_renderer, m_ruleScreenMasked, nullptr, &viewport);
}

void Renderer2D::DestroyRuleScreenTargets() {
    if (m_ruleScreenMask) SDL_DestroyTexture(m_ruleScreenMask);
    if (m_ruleScreenMasked) SDL_DestroyTexture(m_ruleScreenMasked);
    if (m_pixellateTarget) SDL_DestroyTexture(m_pixellateTarget);
    m_ruleScreenMask = m_ruleScreenMasked = m_pixellateTarget = nullptr;
    m_ruleScreen.reset();
    m_ruleScreenPixels.clear();
}

bool Renderer2D::StopScreenEffect(const ScreenEffectHandle handle) {
    if (!m_activeScreenEffect || m_activeScreenEffect->handle != handle) return false;
    FinishScreenEffect(ScreenEffectStatus::Stopped);
    return true;
}

bool Renderer2D::CancelScreenEffect(const ScreenEffectHandle handle) {
    if (!m_activeScreenEffect || m_activeScreenEffect->handle != handle) return false;
    FinishScreenEffect(ScreenEffectStatus::Cancelled);
    return true;
}

bool Renderer2D::PauseScreenEffect(const ScreenEffectHandle handle,
                                   const bool paused) {
    if (!m_activeScreenEffect || m_activeScreenEffect->handle != handle)
        return false;
    m_activeScreenEffect->paused = paused;
    return true;
}

bool Renderer2D::ScreenEffectPlaying(const ScreenEffectHandle handle) const {
    return m_activeScreenEffect && m_activeScreenEffect->handle == handle &&
           m_activeScreenEffect->status == ScreenEffectStatus::Playing;
}

ScreenEffectStatus Renderer2D::ScreenEffectState(
    const ScreenEffectHandle handle) const {
    const auto found = m_screenEffectStates.find(handle);
    return found == m_screenEffectStates.end() ? ScreenEffectStatus::Unknown
                                               : found->second;
}

std::optional<ScreenEffectPlayback> Renderer2D::ActiveScreenEffect() const {
    return m_activeScreenEffect;
}

void Renderer2D::UpdateScreenEffects(const float deltaSeconds) {
    if (!m_activeScreenEffect || m_activeScreenEffect->paused ||
        m_presentationHoldActive ||
        !std::isfinite(deltaSeconds) ||
        deltaSeconds < 0.0f)
        return;
    m_activeScreenEffect->elapsedSeconds = std::min(
        m_activeScreenEffect->durationSeconds,
        m_activeScreenEffect->elapsedSeconds + deltaSeconds);
    if (m_activeScreenEffect->elapsedSeconds >=
        m_activeScreenEffect->durationSeconds)
        FinishScreenEffect(ScreenEffectStatus::Completed);
}

void Renderer2D::FinishScreenEffect(const ScreenEffectStatus status) {
    if (!m_activeScreenEffect) return;
    m_screenEffectStates[m_activeScreenEffect->handle] = status;
    m_activeScreenEffect.reset();
    constexpr std::size_t kTerminalHistoryLimit = 256;
    if (m_screenEffectStates.size() > kTerminalHistoryLimit) {
        const ScreenEffectHandle floor =
            m_nextScreenEffectHandle > kTerminalHistoryLimit
                ? m_nextScreenEffectHandle - kTerminalHistoryLimit
                : 0;
        std::erase_if(m_screenEffectStates, [floor](const auto& entry) { return entry.first < floor; });
    }
}

void Renderer2D::PresentScreenFrame() {
    SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 255);
    SDL_RenderClear(m_renderer);
    if (m_presentationHoldActive) {
        const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                                 static_cast<float>(m_logicalH)};
        SDL_RenderTexture(m_renderer, m_presentationHoldTarget,
                          nullptr, &viewport);
        return;
    }
    if (!m_activeScreenEffect) {
        const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                                 static_cast<float>(m_logicalH)};
        SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
        return;
    }
    const auto definition =
        m_screenEffectDefinitions.find(m_activeScreenEffect->effect);
    if (definition == m_screenEffectDefinitions.end()) {
        FinishScreenEffect(ScreenEffectStatus::Cancelled);
        const SDL_FRect viewport{0.0f, 0.0f, static_cast<float>(m_logicalW),
                                 static_cast<float>(m_logicalH)};
        SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
        return;
    }
    float progress = std::clamp(
        m_activeScreenEffect->elapsedSeconds /
            std::max(0.0001f, m_activeScreenEffect->durationSeconds),
        0.0f, 1.0f);
    const std::string& operation = definition->second.operation;
    if (m_activeScreenEffect->easeInOut &&
        (operation == "fade" || operation == "crossfade" ||
         operation == "slide-left" || operation == "slide-right"))
        progress = progress * progress * (3.0f - 2.0f * progress);
    diag::FrameProfiler::Instance().MarkTransition(m_activeScreenEffect->effect, progress);
    RenderScreenEffect(definition->second, progress);
}

void Renderer2D::RenderScreenEffect(const ScreenEffectDefinition& definition,
                                    const float progress) {
    const float width = static_cast<float>(m_logicalW);
    const float height = static_cast<float>(m_logicalH);
    const SDL_FRect viewport{0.0f, 0.0f, width, height};
    const auto drawAlpha = [&](SDL_Texture* texture, const float alpha,
                               const SDL_FRect& destination) {
        SDL_SetTextureAlphaMod(texture, static_cast<std::uint8_t>(
                                            std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
        SDL_RenderTexture(m_renderer, texture, nullptr, &destination);
        SDL_SetTextureAlphaMod(texture, 255);
    };
    if (definition.operation == "custom") {
        if (!m_compositor.ApplyCustomTransition(
                definition.customEffect, m_outgoingTarget, m_frameTarget,
                progress,
                m_activeScreenEffect ? m_activeScreenEffect->randomSeed : 0.0f,
                m_activeScreenEffect ? m_activeScreenEffect->parameters
                                     : std::array<std::array<float, 4>, 8>{})) {
            drawAlpha(m_outgoingTarget, 1.0f, viewport);
            drawAlpha(m_frameTarget, progress, viewport);
        }
        return;
    }
    if (definition.operation == "fade") {
        // Out to the colour, hold on it, in from it (black and no hold
        // unless a Story transition says otherwise).
        const Color color = m_activeScreenEffect ? m_activeScreenEffect->color : Color{0, 0, 0, 255};
        const float hold = m_activeScreenEffect ? m_activeScreenEffect->holdFraction : 0.0f;
        const float half = (1.0f - hold) * 0.5f;
        SDL_SetRenderDrawColor(m_renderer, color.r, color.g, color.b, 255);
        SDL_RenderFillRect(m_renderer, &viewport);
        if (progress < half)
            drawAlpha(m_outgoingTarget, 1.0f - progress / std::max(0.0001f, half), viewport);
        else if (progress > half + hold)
            drawAlpha(m_frameTarget, (progress - half - hold) / std::max(0.0001f, half), viewport);
        return;
    }
    if (definition.operation == "slide" || definition.operation == "push" ||
        definition.operation == "pixellate") {
        RenderStoryTransition(definition.operation, progress);
        return;
    }
    if (definition.operation == "crossfade") {
        drawAlpha(m_outgoingTarget, 1.0f, viewport);
        drawAlpha(m_frameTarget, progress, viewport);
        return;
    }
    if (definition.operation == "rule") {
        RenderRuleScreenTransition(progress);
        return;
    }
    if (definition.operation == "slide-left" ||
        definition.operation == "slide-right") {
        const float direction = definition.operation == "slide-left" ? -1.0f : 1.0f;
        SDL_FRect outgoing{direction * progress * width, 0.0f, width, height};
        SDL_FRect incoming{direction * (progress - 1.0f) * width, 0.0f, width,
                           height};
        SDL_RenderTexture(m_renderer, m_outgoingTarget, nullptr, &outgoing);
        SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &incoming);
        return;
    }
    if (definition.operation == "tiles") {
        const int columns = definition.columns;
        const int rows = definition.rows;
        const int tileCount = columns * rows;
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                int order = row * columns + column;
                if (definition.order == "column-major") order = column * rows + row;
                else if (definition.order == "reverse") order = tileCount - 1 - order;
                const float delay = tileCount <= 1
                                        ? 0.0f
                                        : static_cast<float>(order) /
                                              static_cast<float>(tileCount - 1);
                const float local = std::clamp(
                    (progress * (1.0f + definition.stagger) -
                     delay * definition.stagger),
                    0.0f, 1.0f);
                const float x0 = width * static_cast<float>(column) / columns;
                const float x1 = width * static_cast<float>(column + 1) / columns;
                const float y0 = height * static_cast<float>(row) / rows;
                const float y1 = height * static_cast<float>(row + 1) / rows;
                const float scale = std::abs(std::cos(local * 3.14159265358979323846f));
                const SDL_FRect source{x0, y0, x1 - x0, y1 - y0};
                const SDL_FRect destination{x0 + (x1 - x0) * (1.0f - scale) * 0.5f,
                                            y0, (x1 - x0) * scale, y1 - y0};
                SDL_RenderTexture(m_renderer,
                                  local < 0.5f ? m_outgoingTarget : m_frameTarget,
                                  &source, &destination);
            }
        }
        return;
    }
    SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
}

}  // namespace px::graphics
