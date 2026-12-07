// Stage: where characters stand. Named positions are fractions of the stage
// width; characters shown without one are spread evenly and close up when one
// leaves; moves ease over a duration; z, facing and the picture's own anchor.
#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/AssetCache.h"
#include "Engine/Support/Easing.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace px::vn {

using namespace stage_detail;

namespace {
// Seconds the others take to close up or make room.
constexpr float kArrangeSeconds = 0.3f;
constexpr float kDirectedArrangeSeconds = 0.45f;
}  // namespace

float Stage::SlotFraction(const int slot) {
    switch (slot) {
        case 1: return 0.25f;
        case 2: return 0.5f;
        case 3: return 0.75f;
        case 4: return 0.125f;
        case 5: return 0.375f;
        case 6: return 0.625f;
        case 7: return 0.875f;
        default: return -1.0f;
    }
}

float Stage::ActorWidth(const Actor& actor) const {
    int logicalW = 0, logicalH = 0;
    m_renderer.GetLogicalSize(logicalW, logicalH);
    float width = 0.0f;
    if (const auto portrait = m_layeredPortraits.find(actor.imagePath); portrait != m_layeredPortraits.end()) {
        width = static_cast<float>(portrait->second.width);
    } else if (!actor.imagePath.empty() && !actor.imagePath.ends_with(".pxportrait")) {
        int textureWidth = 0, textureHeight = 0;
        graphics::AssetCache::TextureSize(m_assets.Texture(actor.imagePath), textureWidth, textureHeight);
        width = static_cast<float>(textureWidth);
    }
    // Not decoded yet: a generous guess, so an entrance starts out of sight.
    if (width <= 0.0f) return static_cast<float>(logicalW) * 0.6f;
    return width * actor.scale * std::max(0.01f, actor.effectScale);
}

float Stage::SlotX(const int slot, const Actor& actor) const {
    int logicalW = 0, logicalH = 0;
    m_renderer.GetLogicalSize(logicalW, logicalH);
    const float width = static_cast<float>(logicalW);
    // x is where the picture's anchor point stands.
    if (slot == kSlotOffstageLeft) return -(1.0f - actor.anchorX) * ActorWidth(actor);
    if (slot == kSlotOffstageRight) return width + actor.anchorX * ActorWidth(actor);
    const float fraction = SlotFraction(slot);
    return width * (fraction < 0.0f ? 0.5f : fraction);
}

void Stage::StartMove(Actor& actor, const float target, const float seconds, const std::string& ease) {
    actor.targetX = target;
    if (seconds <= 0.0f || m_fastForward || std::abs(actor.x - target) < 0.01f) {
        actor.x = target;
        actor.moveDuration = 0.0f;
        actor.moveElapsed = 0.0f;
        return;
    }
    actor.moveFrom = actor.x;
    actor.moveElapsed = 0.0f;
    actor.moveDuration = seconds;
    actor.moveEase = ease.empty() ? std::string("outCubic") : ease;
}

void Stage::Arrange(const std::string& entering) {
    if (!m_autoArrange) {
        // Off: an arranged newcomer stands at the centre; nobody else moves.
        if (const auto found = m_actors.find(entering);
            found != m_actors.end() && found->second.slot == kSlotArranged) {
            found->second.targetX = found->second.x = SlotX(2, found->second);
            found->second.moveDuration = 0.0f;
        }
        return;
    }
    std::vector<std::tuple<int, std::string, Actor*>> arranged;
    for (auto& [name, actor] : m_actors) {
        if (actor.exiting || actor.slot != kSlotArranged) continue;
        const auto node = m_nodes.find(name);
        arranged.emplace_back(node == m_nodes.end() ? 0 : node->second.order, name, &actor);
    }
    // In the order they came on stage, left to right.
    std::ranges::sort(arranged);
    int logicalW = 0, logicalH = 0;
    m_renderer.GetLogicalSize(logicalW, logicalH);
    const float count = static_cast<float>(arranged.size());
    for (std::size_t index = 0; index < arranged.size(); ++index) {
        auto& [order, name, actor] = arranged[index];
        const float target = static_cast<float>(logicalW) * (static_cast<float>(index) + 1.0f) / (count + 1.0f);
        if (name == entering) {
            actor->targetX = actor->x = target;
            actor->moveDuration = 0.0f;
        } else if (std::abs(actor->targetX - target) >= 0.5f) {
            // With automatic direction the others make room unhurried,
            // easing out of and into rest.
            if (DirectionMotion()) StartMove(*actor, target, kDirectedArrangeSeconds, "inOutSine");
            else StartMove(*actor, target, kArrangeSeconds, "outCubic");
        }
    }
}

void Stage::UpdateMoves(const float dt) {
    for (auto& [_, actor] : m_actors) {
        if (actor.moveDuration <= 0.0f) {
            actor.x = actor.targetX;
            continue;
        }
        actor.moveElapsed = std::min(actor.moveDuration, actor.moveElapsed + dt);
        const float t = support::Ease(actor.moveEase, actor.moveElapsed / actor.moveDuration);
        actor.x = actor.moveFrom + (actor.targetX - actor.moveFrom) * t;
        if (actor.moveElapsed >= actor.moveDuration) {
            actor.x = actor.targetX;
            actor.moveDuration = 0.0f;
            actor.moveElapsed = 0.0f;
        }
    }
}

void Stage::SetCharacterLook(const std::string& name, const CharacterLook& look) {
    const auto found = m_actors.find(name);
    if (found == m_actors.end()) return;
    Actor& actor = found->second;
    if (look.flip) actor.flip = *look.flip;
    if (look.z) {
        actor.z = std::clamp(*look.z, -99, 99);
        if (const auto node = m_nodes.find(name); node != m_nodes.end()) node->second.z = actor.z;
    }
    if (look.anchor && std::isfinite(*look.anchor) && std::abs(*look.anchor - actor.anchorX) > 1e-4f) {
        actor.anchorX = std::clamp(*look.anchor, 0.0f, 1.0f);
        // An offstage position depends on the anchor.
        if (actor.slot == kSlotOffstageLeft || actor.slot == kSlotOffstageRight)
            StartMove(actor, SlotX(actor.slot, actor), 0.0f, actor.moveEase);
    }
}

void Stage::SetCharacterFade(const std::string& name, const int durationMs) {
    if (const auto found = m_actors.find(name); found != m_actors.end())
        found->second.fadeSeconds = static_cast<float>(std::max(0, durationMs)) / 1000.0f;
}

void Stage::SetAutoArrange(const bool enabled) {
    if (m_autoArrange == enabled) return;
    m_autoArrange = enabled;
    if (enabled) Arrange();
}

std::vector<Stage::ActorView> Stage::ActorViews() const {
    std::vector<ActorView> views;
    for (const auto& [name, actor] : m_actors) {
        if (actor.exiting) continue;
        views.push_back({name, actor.slot, actor.x, actor.targetX, actor.alpha, actor.z, actor.flip,
                         actor.moveDuration > 0.0f});
    }
    std::ranges::sort(views, [](const ActorView& left, const ActorView& right) { return left.x < right.x; });
    return views;
}

void Stage::FinishFades() {
    if (m_bgFade < 1.0f) {
        m_bgFade = 1.0f;
        m_prevBgPath.clear();
        m_prevBgPlacement.reset();
        m_bgInstant = false;
        m_bgWait = 0.0f;
    }
    std::vector<std::string> gone;
    for (auto& [name, actor] : m_actors) {
        actor.alpha = actor.targetAlpha;
        actor.prevImagePath.clear();
        actor.prevAlpha = 0.0f;
        if (actor.exiting) gone.push_back(name);
    }
    for (const auto& name : gone) RemoveNode(name);
    SettleDirection();
    SettleDressing();
}

}  // namespace px::vn
