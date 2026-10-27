#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>

namespace px::vn {

void Stage::Shake(int durationMs, float amplitude) {
    m_shakeDuration = m_shakeRemaining = std::max(0.0f, durationMs / 1000.0f);
    m_shakeAmplitude = amplitude;
    m_shakePhase = 0.0f;
    m_shakeAxis = 0;
    m_shakeCount = 0;
}

void Stage::Quake(const int durationMs, const float amplitude, const char axis, const int count) {
    Shake(durationMs, amplitude);
    m_shakeAxis = axis == 'h' || axis == 'v' ? axis : 'r';
    m_shakeCount = std::clamp(count, 1, 100);
}

bool Stage::SetCamera(const float x, const float y, const float zoom) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(zoom) ||
        zoom <= 0.0f)
        return false;
    m_cameraX = x;
    m_cameraY = y;
    m_cameraZoom = zoom;
    std::erase_if(m_tweens, [](const Tween& active) {
        return active.name == "$camera";
    });
    return true;
}

bool Stage::SetScreenEffect(const std::string_view effect, const float amount) {
    if (!std::isfinite(amount)) return false;
    if (effect != "flash" && effect != "fade" && effect != "blur" &&
        effect != "vignette" && effect != "color-grade" && effect != "grayscale")
        return false;
    if ((effect == "blur" || effect == "vignette" ||
         effect == "color-grade" || effect == "grayscale") &&
        !m_renderer.SupportsStagePostEffects())
        return false;
    m_screenEffects[std::string(effect)] = std::clamp(amount, 0.0f, 1.0f);
    return true;
}

void Stage::ClearScreenEffect(const std::string_view effect) {
    m_screenEffects.erase(std::string(effect));
}

bool Stage::SetCustomEffect(
    const std::string_view effect, const float progress,
    const std::array<std::array<float, 4>, 8>* parameters) {
    if (!m_renderer.HasCustomEffect(effect, "stage") ||
        !std::isfinite(progress))
        return false;
    if (m_customEffect != effect) {
        const auto defaults = m_renderer.CustomEffectDefaults(effect);
        if (!defaults) return false;
        m_customEffect = std::string(effect);
        m_customEffectParameters = *defaults;
        ++m_customEffectSequence;
        m_customEffectSeed = m_customEffectSeed * 1664525u +
                             1013904223u + m_customEffectSequence;
    }
    if (parameters) {
        for (const auto& slot : *parameters)
            for (const float component : slot)
                if (!std::isfinite(component)) return false;
        m_customEffectParameters = *parameters;
    }
    m_customEffectProgress = std::clamp(progress, 0.0f, 1.0f);
    return true;
}

bool Stage::SetCustomEffect(
    const std::string_view effect, const float progress,
    const graphics::CustomEffectNamedParameters& parameters) {
    const auto resolved =
        m_renderer.ResolveCustomEffectParameters(effect, parameters);
    return resolved && SetCustomEffect(effect, progress, &*resolved);
}

void Stage::ClearCustomEffect() {
    m_customEffect.clear();
    m_customEffectProgress = 0.0f;
    m_customEffectParameters = {};
}

void Stage::Flash(const Color color, const float peak, const int halfMs, const int cycles) {
    if (halfMs <= 0 || cycles <= 0 || peak <= 0.0f) {
        m_flash = {};
        return;
    }
    m_flash.color = color;
    m_flash.peak = std::clamp(peak, 0.0f, 1.0f);
    m_flash.halfSeconds = static_cast<float>(halfMs) / 1000.0f;
    m_flash.elapsed = 0.0f;
    m_flash.total = m_flash.halfSeconds * 2.0f * static_cast<float>(std::min(cycles, 50));
}

}  // namespace px::vn
