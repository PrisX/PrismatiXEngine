// Renderer2D: the Story's transitions. Each one draws the last presented
// frame and the live one with the 2D renderer alone (no shader), so it plays
// the same on the basic tier, the GPU-effects tier and the web player; where
// one cannot run it falls back to a dissolve, never to a broken frame.
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Graphics/WebBackend.h"

#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <string_view>

namespace px::graphics {

namespace builtin_rules {
struct Rule {
    std::string_view name;
    std::span<const std::uint8_t> png;
};
extern const Rule kRules[];
extern const std::size_t kRuleCount;
}  // namespace builtin_rules

namespace {
// A Story rule path naming one of the Player's own rule images.
constexpr std::string_view kBuiltinRulePrefix = "PrismatiX-rule:";
}  // namespace

std::vector<std::string> Renderer2D::BuiltinRuleNames() {
    std::vector<std::string> names;
    for (std::size_t index = 0; index < builtin_rules::kRuleCount; ++index)
        names.emplace_back(builtin_rules::kRules[index].name);
    return names;
}

SDL_Surface* Renderer2D::LoadRuleSurface(const std::string& path) {
    if (!path.starts_with(kBuiltinRulePrefix)) return m_assets.LoadSurface(path);
    const std::string_view name = std::string_view(path).substr(kBuiltinRulePrefix.size());
    for (std::size_t index = 0; index < builtin_rules::kRuleCount; ++index) {
        const auto& rule = builtin_rules::kRules[index];
        if (rule.name != name) continue;
        SDL_IOStream* io = SDL_IOFromConstMem(rule.png.data(), rule.png.size());
        SDL_Surface* decoded = io ? IMG_Load_IO(io, /*closeio=*/true) : nullptr;
        if (!decoded) return nullptr;
        SDL_Surface* rgba = SDL_ConvertSurface(decoded, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(decoded);
        return rgba;
    }
    PX_LOG_WARN("Renderer2D: no built-in rule image '{}'", name);
    return nullptr;
}

ScreenEffectHandle Renderer2D::PlayScreenTransition(const ScreenTransitionSpec& spec) {
    const float seconds = std::isfinite(spec.seconds) ? std::max(0.0f, spec.seconds) : 0.0f;
    if (spec.style == "none" || seconds <= 0.0f) return PlayScreenEffect("none", 0.0f);
    if (spec.style == "wipe") {
        const std::string rule = spec.pattern.empty() ? spec.rulePath
                                                      : std::string(kBuiltinRulePrefix) + spec.pattern;
        const int vague = static_cast<int>(std::lround(std::clamp(spec.softness, 0.0f, 1.0f) * 255.0f));
        return PlayRuleScreenTransition(rule, seconds, std::max(1, vague), spec.reverse);
    }
    const auto direction = [&spec]() -> char {
        const auto dash = spec.style.rfind('-');
        const std::string_view way = dash == std::string::npos ? std::string_view{}
                                                               : std::string_view(spec.style).substr(dash + 1);
        return way == "right" ? 'r' : way == "up" ? 'u' : way == "down" ? 'd' : 'l';
    };
    std::string_view effect = "crossfade";
    if (spec.style == "fade") effect = "fade";
    else if (spec.style.starts_with("slide-")) effect = "slide";
    else if (spec.style.starts_with("push-")) effect = "push";
    else if (spec.style == "pixellate") effect = "pixellate";
    else if (spec.style != "dissolve")
        PX_LOG_WARN("Renderer2D: unknown transition '{}' dissolves", spec.style);
    // Pixellate needs one more render target; without it, a dissolve.
    if (effect == "pixellate" && !m_pixellateTarget && m_renderer && m_logicalW > 0 && m_logicalH > 0) {
        diag::FrameProfiler::Instance().Note("pixellate-target");
        m_pixellateTarget = SDL_CreateTexture(m_renderer, kRenderTargetFormat, SDL_TEXTUREACCESS_TARGET,
                                              m_logicalW, m_logicalH);
        if (m_pixellateTarget) (void)SDL_SetTextureScaleMode(m_pixellateTarget, SDL_SCALEMODE_NEAREST);
    }
    if (effect == "pixellate" && !m_pixellateTarget) effect = "crossfade";
    const ScreenEffectHandle handle = PlayScreenEffect(effect, seconds);
    if (handle != 0 && m_activeScreenEffect && m_activeScreenEffect->handle == handle) {
        m_activeScreenEffect->color = spec.color;
        m_activeScreenEffect->holdFraction =
            std::clamp(spec.holdSeconds / seconds, 0.0f, 0.95f);
        m_activeScreenEffect->direction = direction();
    }
    return handle;
}

void Renderer2D::RenderStoryTransition(const std::string& operation, const float progress) {
    const float width = static_cast<float>(m_logicalW);
    const float height = static_cast<float>(m_logicalH);
    const SDL_FRect viewport{0.0f, 0.0f, width, height};
    const char direction = m_activeScreenEffect ? m_activeScreenEffect->direction : 'l';
    // Where the incoming frame enters from: moving left, it comes from the right.
    const float dx = direction == 'l' ? -1.0f : direction == 'r' ? 1.0f : 0.0f;
    const float dy = direction == 'u' ? -1.0f : direction == 'd' ? 1.0f : 0.0f;
    if (operation == "slide" || operation == "push") {
        const float eased = 1.0f - (1.0f - progress) * (1.0f - progress);
        const SDL_FRect incoming{dx * (eased - 1.0f) * width, dy * (eased - 1.0f) * height, width, height};
        if (operation == "push") {
            // Both move: the new frame pushes the old one out.
            const SDL_FRect outgoing{dx * eased * width, dy * eased * height, width, height};
            SDL_RenderTexture(m_renderer, m_outgoingTarget, nullptr, &outgoing);
        } else {
            // The new frame slides in over the old one, which stays put.
            SDL_RenderTexture(m_renderer, m_outgoingTarget, nullptr, &viewport);
        }
        SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &incoming);
        return;
    }
    if (operation == "pixellate") {
        // The old frame breaks into blocks that grow, then the new one
        // gathers from blocks that shrink (Ren'Py pixellate).
        const bool second = progress >= 0.5f;
        const float half = second ? (1.0f - progress) * 2.0f : progress * 2.0f;
        const float largest = std::max(8.0f, height / 20.0f);
        const float block = std::max(1.0f, std::round(std::pow(largest, half)));
        SDL_Texture* source = second ? m_frameTarget : m_outgoingTarget;
        const SDL_FRect small{0.0f, 0.0f, std::max(1.0f, std::ceil(width / block)),
                              std::max(1.0f, std::ceil(height / block))};
        SDL_Texture* previous = SDL_GetRenderTarget(m_renderer);
        if (!m_pixellateTarget || !SDL_SetRenderTarget(m_renderer, m_pixellateTarget)) {
            SDL_RenderTexture(m_renderer, m_outgoingTarget, nullptr, &viewport);
            SDL_SetTextureAlphaMod(m_frameTarget, static_cast<std::uint8_t>(progress * 255.0f));
            SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
            SDL_SetTextureAlphaMod(m_frameTarget, 255);
            return;
        }
        SDL_SetRenderDrawColor(m_renderer, 0, 0, 0, 0);
        SDL_RenderClear(m_renderer);
        (void)SDL_SetTextureBlendMode(source, SDL_BLENDMODE_NONE);
        SDL_RenderTexture(m_renderer, source, nullptr, &small);
        (void)SDL_SetTextureBlendMode(source, SDL_BLENDMODE_BLEND);
        SDL_SetRenderTarget(m_renderer, previous);
        SDL_RenderTexture(m_renderer, m_pixellateTarget, &small, &viewport);
        return;
    }
    SDL_RenderTexture(m_renderer, m_frameTarget, nullptr, &viewport);
}

}  // namespace px::graphics
