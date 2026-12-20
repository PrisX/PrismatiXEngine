#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Support/Easing.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace px::vn {

using namespace stage_detail;

bool Stage::Animate(const std::string& target, const TweenSpec& spec) {
    if (target.empty()) {
        return false;
    }
    if (target == "$camera" && ((spec.hasScale &&
        (!std::isfinite(spec.scale) || spec.scale <= 0.0f)) ||
        (spec.hasX && !std::isfinite(spec.x)) ||
        (spec.hasY && !std::isfinite(spec.y))))
        return false;
    // Skipping or seeking, a running animation has already ended: it lands
    // before this one starts from where it left the target.
    if (m_fastForward) UpdateTweens(60.0f);
    Tween tween;
    tween.name = target;
    tween.spec = spec;
    // Reduced motion: the camera lands where it was going, without moving.
    if (target == "$camera" && m_reducedMotion) tween.spec.durationMs = 0;
    tween.duration = std::max(0.001f, static_cast<float>(spec.durationMs) / 1000.0f);

    if (target == "$camera") {
        tween.isLayer = false;
        tween.fromX = m_cameraX;
        tween.fromY = m_cameraY;
        tween.fromScale = m_cameraZoom;
        if (tween.spec.durationMs <= 0) {
            if (spec.hasX) m_cameraX = spec.x;
            if (spec.hasY) m_cameraY = spec.y;
            if (spec.hasScale) m_cameraZoom = spec.scale;
            std::erase_if(m_tweens, [](const Tween& active) {
                return active.name == "$camera";
            });
            return true;
        }
    } else if (auto it = m_actors.find(target); it != m_actors.end()) {
        Actor& actor = it->second;
        tween.isLayer = false;
        tween.fromX = actor.offsetX;
        tween.fromY = actor.offsetY;
        tween.fromScale = actor.scale;
        tween.fromAlpha = actor.alpha;
        tween.fromRotation = actor.rotation;
        if (spec.hasAlpha) {
            // Keep the per-frame Approach in agreement so nothing snaps back
            // once the tween finishes.
            actor.targetAlpha = spec.alpha;
        }
    } else if (auto lit = m_layers.find(target); lit != m_layers.end()) {
        const Layer& layer = lit->second;
        tween.isLayer = true;
        tween.fromX = layer.x;
        tween.fromY = layer.y;
        tween.fromScale = layer.scale;
        tween.fromRotation = layer.rotation;
        tween.fromAlpha = static_cast<float>(layer.alpha);
    } else {
        return false;
    }

    // One tween per target: a new animation replaces the running one.
    m_tweens.erase(std::remove_if(m_tweens.begin(), m_tweens.end(),
                                  [&](const Tween& t) { return t.name == target; }),
                   m_tweens.end());
    m_tweens.push_back(std::move(tween));
    return true;
}

bool Stage::ApplyAnimationProperty(const std::string& target, const std::string& property,
                                   const Variant& value) {
    const auto number = [&value]() -> std::optional<float> {
        if (const auto* integer = value.TryGet<std::int64_t>()) return static_cast<float>(*integer);
        if (const auto* real = value.TryGet<double>()) return static_cast<float>(*real);
        return std::nullopt;
    }();
    if (!number) return false;
    if (target == "$camera" || target == "camera") {
        if (property == "x") m_cameraX = *number;
        else if (property == "y") m_cameraY = *number;
        else if(property=="zoom")m_cameraZoom=std::max(.01f,*number);
        else if(property=="shake"){m_screenEffects[property]=*number;if(*number>0)Shake(120,*number*18.0f);}
        else if(property=="pan")m_cameraX=*number*120.0f;
        else if(property=="flash"||property=="fade")m_screenEffects[property]=std::clamp(*number,0.0f,1.0f);
        else if(property=="blur"||property=="vignette"||property=="color-grade"||property=="grayscale"){
            if(!m_renderer.SupportsStagePostEffects())return false;
            m_screenEffects[property]=std::clamp(*number,0.0f,1.0f);
        }
        else if (m_renderer.HasCustomEffect(property, "stage")) {
            if (m_customEffect != property) {
                const auto defaults = m_renderer.CustomEffectDefaults(property);
                if (!defaults) return false;
                m_customEffect = property;
                m_customEffectParameters = *defaults;
                ++m_customEffectSequence;
                m_customEffectSeed = m_customEffectSeed * 1664525u +
                                     1013904223u + m_customEffectSequence;
            }
            m_customEffectProgress = std::clamp(*number, 0.0f, 1.0f);
        }
        else return false;
        return true;
    }
    if (auto actor = m_actors.find(target); actor != m_actors.end()) {
        if (property == "x") actor->second.offsetX = *number;
        else if (property == "y") actor->second.offsetY = *number;
        else if (property == "scale") actor->second.scale = *number;
        else if (property == "alpha") actor->second.alpha = std::clamp(*number, 0.0f, 255.0f);
        else if (property == "fade" || property == "expression-crossfade")
            actor->second.effectAlpha = std::clamp(*number, 0.0f, 1.0f);
        else if (property == "enter-left")
            actor->second.effectOffsetX = (*number - 1.0f) * 500.0f;
        else if (property == "enter-right")
            actor->second.effectOffsetX = (1.0f - *number) * 500.0f;
        else if (property == "exit-left")
            actor->second.effectOffsetX = -*number * 500.0f;
        else if (property == "exit-right")
            actor->second.effectOffsetX = *number * 500.0f;
        else if (property == "hop" || property == "shake")
            actor->second.effectOffsetY =
                std::sin(*number * 18.8495559f) * (property == "hop" ? -24.0f : 7.0f);
        else if (property == "breathing")
            actor->second.effectScale = 1.0f + std::sin(*number * 6.2831853f) * .018f;
        else if (property == "blink") {
            const float phase = std::sin(std::clamp(*number, 0.0f, 1.0f) * 3.14159265f);
            actor->second.effectAlpha = 1.0f - std::pow(std::abs(phase), 8.0f) * .92f;
        } else if (property == "lip-sync") {
            const float mouth = std::abs(std::sin(*number * 18.8495559f));
            actor->second.effectScale = 1.0f + mouth * .018f;
            actor->second.effectOffsetY = -mouth * 2.5f;
        }
        else return false;
        return true;
    }
    if (auto layer = m_layers.find(target); layer != m_layers.end()) {
        if (property == "x") layer->second.x = *number;
        else if (property == "y") layer->second.y = *number;
        else if (property == "scale" || property == "scaleX") layer->second.scale = *number;
        else if (property == "scaleY") layer->second.scaleY = *number;
        else if (property == "rotation") layer->second.rotation = *number;
        else if (property == "alpha") layer->second.alpha = static_cast<std::uint8_t>(
            std::clamp(*number, 0.0f, 255.0f));
        else if (property == "opacity") layer->second.alpha = static_cast<std::uint8_t>(
            std::clamp(*number, 0.0f, 1.0f) * 255.0f);
        else return false;
        if (auto node = m_nodes.find(target); node != m_nodes.end()) {
            node->second.transform.x = layer->second.x;
            node->second.transform.y = layer->second.y;
            node->second.transform.scaleX = layer->second.scale;
            node->second.transform.scaleY = layer->second.scaleY;
            node->second.transform.rotation = layer->second.rotation;
            node->second.transform.opacity =
                static_cast<float>(layer->second.alpha) / 255.0f;
        }
        return true;
    }
    return false;
}

void Stage::UpdateTweens(float dt) {
    for (auto it = m_tweens.begin(); it != m_tweens.end();) {
        Tween& tween = *it;
        tween.elapsed += dt;
        // A looping tween starts its next pass instead of finishing; yoyo
        // passes alternate direction.
        bool lastPass = tween.spec.loop >= 0 && tween.passes + 1 >= std::max(1, tween.spec.loop);
        while (!lastPass && tween.elapsed >= tween.duration) {
            tween.elapsed -= tween.duration;
            ++tween.passes;
            lastPass = tween.spec.loop >= 0 && tween.passes + 1 >= tween.spec.loop;
        }
        const float raw = std::clamp(tween.elapsed / tween.duration, 0.0f, 1.0f);
        const bool backwards = tween.spec.yoyo && tween.passes % 2 == 1;
        const float t = support::Ease(tween.spec.ease, backwards ? 1.0f - raw : raw);
        const TweenSpec& spec = tween.spec;

        bool alive = true;
        if (tween.name == "$camera") {
            if (spec.hasX) m_cameraX = support::Lerp(tween.fromX, spec.x, t);
            if (spec.hasY) m_cameraY = support::Lerp(tween.fromY, spec.y, t);
            if (spec.hasScale) m_cameraZoom = support::Lerp(tween.fromScale, spec.scale, t);
        } else if (tween.name == "$bg") {
            if (!m_bgPlacement) {
                alive = false;
            } else {
                if (spec.hasX) m_bgPlacement->x = support::Lerp(tween.fromX, spec.x, t);
                if (spec.hasY) m_bgPlacement->y = support::Lerp(tween.fromY, spec.y, t);
                if (spec.hasScale)
                    m_bgPlacement->zoom = support::Lerp(tween.fromScale, spec.scale, t);
            }
        } else if (!tween.isLayer) {
            auto ait = m_actors.find(tween.name);
            if (ait == m_actors.end()) {
                alive = false;  // actor was cleared mid-tween
            } else {
                Actor& actor = ait->second;
                if (spec.hasX) actor.offsetX = support::Lerp(tween.fromX, spec.x, t);
                if (spec.hasY) actor.offsetY = support::Lerp(tween.fromY, spec.y, t);
                if (spec.hasScale) actor.scale = support::Lerp(tween.fromScale, spec.scale, t);
                if (spec.hasAlpha) actor.alpha = support::Lerp(tween.fromAlpha, spec.alpha, t);
                if (spec.hasRotation)
                    actor.rotation = support::Lerp(tween.fromRotation, spec.rotation, t);
            }
        } else {
            auto lit = m_layers.find(tween.name);
            if (lit == m_layers.end()) {
                alive = false;
            } else {
                Layer& layer = lit->second;
                if (spec.hasX) layer.x = support::Lerp(tween.fromX, spec.x, t);
                if (spec.hasY) layer.y = support::Lerp(tween.fromY, spec.y, t);
                if (spec.hasScale) {
                    // Layers zoom uniformly.
                    layer.scale = support::Lerp(tween.fromScale, spec.scale, t);
                    layer.scaleY = layer.scale;
                }
                if (spec.hasRotation)
                    layer.rotation = support::Lerp(tween.fromRotation, spec.rotation, t);
                if (spec.hasAlpha) {
                    layer.alpha = static_cast<std::uint8_t>(
                        std::clamp(support::Lerp(tween.fromAlpha, spec.alpha, t), 0.0f, 255.0f));
                }
                if (auto node = m_nodes.find(tween.name); node != m_nodes.end()) {
                    node->second.transform.x = layer.x;
                    node->second.transform.y = layer.y;
                    node->second.transform.scaleX = layer.scale;
                    node->second.transform.scaleY = layer.scaleY;
                    node->second.transform.rotation = layer.rotation;
                    node->second.transform.opacity =
                        static_cast<float>(layer.alpha) / 255.0f;
                }
            }
        }

        if (!alive || (lastPass && raw >= 1.0f)) {
            const bool remove = alive && tween.removeWhenDone;
            const std::string name = tween.name;
            it = m_tweens.erase(it);
            if (remove) ClearLayer(name);
        } else {
            ++it;
        }
    }
}

}  // namespace px::vn
