#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Animation/MotionRenderer.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>

namespace px::vn {

using namespace stage_detail;

namespace {
// Longest a background change waits for its texture before fading anyway.
constexpr float kMaxBackgroundWait = 1.5f;
constexpr float kAlphaSpeed = 6.0f;
}  // namespace

Stage::Stage(graphics::Renderer2D& renderer, graphics::AssetCache& assets)
    : m_renderer(renderer), m_assets(assets), m_particles(renderer) {}

Stage::~Stage() {
    if (m_motion && m_motion->preloadBatch)
        (void)m_assets.CancelTexturePreload(m_motion->preloadBatch);
    EndRuleTransition();
}

void Stage::ClearAll() {
    if (m_motion && m_motion->preloadBatch)
        (void)m_assets.CancelTexturePreload(m_motion->preloadBatch);
    m_motion.reset();
    m_credits.reset();
    m_actors.clear();
    m_layers.clear();
    m_nodes.clear();
    m_nextNodeOrder = 1;
    m_particles.ClearAll();
    m_tweens.clear();
    EndRuleTransition();
    m_bgPath.clear();
    m_prevBgPath.clear();
    m_bgFade = 1.0f;
    m_bgFadeSpeed = kBgFadeSpeed;
    m_bgPlacement.reset();
    m_prevBgPlacement.reset();
    m_bgAction = {};
    m_bgInstant = false;
    m_bgWait = 0.0f;
    m_shakeRemaining = 0.0f;
    m_flash = {};
    m_cameraX = m_cameraY = 0.0f;
    m_cameraZoom = 1.0f;
    m_screenEffects.clear();
    m_customEffect.clear();
    m_customEffectProgress = 0.0f;
    m_customEffectSeed = 0x6d2b79f5u;
    m_customEffectSequence = 0;
    m_customEffectParameters = {};
    m_autoArrange = true;
    m_renderer.ResetCamera();
}

void Stage::SettleTransitions() {
    const bool fastForward = m_fastForward;
    m_fastForward = true;
    EndRuleTransition();
    if (m_bgFade < 1.0f) {
        // The incoming image may still be decoding; it is drawn (loaded on
        // demand) once fast-forward is off, never the outgoing one.
        m_bgFade = 1.0f;
        m_prevBgPath.clear();
        m_prevBgPlacement.reset();
        m_bgInstant = false;
        m_bgWait = 0.0f;
    }
    Update(0.0f);
    m_fastForward = fastForward;
}

void Stage::Update(float dt) {
    if (m_flash.total > 0.0f) {
        m_flash.elapsed += dt;
        if (m_flash.elapsed >= m_flash.total) m_flash = {};
    }
    HarvestPortraitReads();
    // The roll keeps real time even while skipping; the VM decides whether
    // a click or skip may end it.
    if (m_credits) {
        m_credits->elapsedMs += dt * 1000.0f;
        if (m_credits->elapsedMs >= static_cast<float>(m_credits->roll.durationMs)) m_credits.reset();
    }
    if (m_fastForward) {
        // Large enough to finish any authored tween, fade, or shake.
        dt = std::max(dt, 60.0f);
        if (m_ruleState.active) EndRuleTransition();
    }
    float shakeX = 0.0f;
    float shakeY = 0.0f;
    if (m_shakeRemaining > 0.0f) {
        m_shakeRemaining = std::max(0.0f, m_shakeRemaining - dt);
        m_shakePhase += dt * 55.0f;
        if (m_shakeRemaining <= 0.0f) {
        } else if (m_shakeAxis != 0) {
            const QuakeCurve curve{m_shakeAxis, m_shakeAmplitude,
                                   m_shakeDuration / (m_shakeCount + 0.5), m_shakeCount};
            std::tie(shakeX, shakeY) = SampleQuake(curve, m_shakeDuration - m_shakeRemaining);
        } else {
            const float falloff = m_shakeDuration > 0.0f ? m_shakeRemaining / m_shakeDuration : 0.0f;
            const float amp = m_shakeAmplitude * falloff;
            shakeX = std::sin(m_shakePhase) * amp;
            shakeY = std::cos(m_shakePhase * 1.3f) * amp * 0.6f;
        }
    }
    m_renderer.SetCameraOffset(static_cast<int>(std::lround(m_cameraX + shakeX)),
                               static_cast<int>(std::lround(m_cameraY + shakeY)));

    std::erase_if(m_retiredRulePreparations,
                  [](const jobs::Job<RulePreparation>& work) { return work.Ready(); });
    if (m_ruleState.active && !m_ruleState.ready) FinishRulePreparation();
    // Fades hold while the incoming texture decodes (bounded, so a missing
    // decode result can never freeze the Stage) instead of popping in
    // partway through.
    const bool preparingRule = m_ruleState.active && !m_ruleState.ready;
    const bool incomingSettled = (m_bgFade >= 1.0f && !m_ruleState.active) ||
                                 BackgroundSettled(m_bgPath);
    const bool waiting = !incomingSettled && m_bgWait < kMaxBackgroundWait;
    if (waiting && (m_bgFade < 1.0f || m_ruleState.active)) m_bgWait += dt;

    if (diag::FrameProfiler::Instance().Enabled()) {
        if (m_bgFade < 1.0f && waiting) diag::FrameProfiler::Instance().Note("bg-wait-decode");
        if (m_bgFade < 1.0f && !m_bgInstant) diag::FrameProfiler::Instance().MarkTransition("bg-dissolve", m_bgFade);
    }
    if (m_bgFade < 1.0f && !preparingRule && !waiting) {
        m_bgFade = m_bgInstant ? 1.0f : std::min(1.0f, m_bgFade + m_bgFadeSpeed * dt);
        if (m_bgFade >= 1.0f) {
            m_prevBgPath.clear();
            m_prevBgPlacement.reset();
            m_bgInstant = false;
        }
    }

    if (m_ruleState.active && m_ruleState.ready && !waiting) {
        m_ruleState.progress += dt / m_ruleState.duration;
        if (m_ruleState.progress >= 1.0f) {
            EndRuleTransition();
        }
    }

    AdvanceActorAction(m_bgAction, dt);
    for (auto& [_, layer] : m_layers) AdvanceActorAction(layer.action, dt);
    std::vector<std::string> expiredActors;
    for (auto it = m_actors.begin(); it != m_actors.end();) {
        Actor& a = it->second;
        AdvanceActorAction(a.action, dt);
        UpdateFace(it->first, a, dt);
        if (a.fadeSeconds > 0.0f) {
            // An authored fade time: linear, all of it in that time.
            const float step = 255.0f * dt / a.fadeSeconds;
            a.alpha = a.alpha < a.targetAlpha ? std::min(a.targetAlpha, a.alpha + step)
                                              : std::max(a.targetAlpha, a.alpha - step);
        } else {
            a.alpha = Approach(a.alpha, a.targetAlpha, kAlphaSpeed, dt);
        }
        if (!a.prevImagePath.empty()) {
            a.prevAlpha = a.fadeSeconds > 0.0f ? std::max(0.0f, a.prevAlpha - 255.0f * dt / a.fadeSeconds)
                                               : Approach(a.prevAlpha, 0.0f, kAlphaSpeed, dt);
            if (a.prevAlpha <= 1.0f) {
                a.prevImagePath.clear();
                a.prevAlpha = 0.0f;
            }
        }
        if (a.exiting && a.alpha <= 1.0f) {
            expiredActors.push_back(it->first);
            it = m_actors.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& name : expiredActors) RemoveNode(name);
    UpdateMoves(dt);

    // Tweens run last so an animated property wins over the slot position.
    UpdateTweens(dt);
    m_particles.Update(dt);
    UpdateMotion(dt);
}

}  // namespace px::vn
