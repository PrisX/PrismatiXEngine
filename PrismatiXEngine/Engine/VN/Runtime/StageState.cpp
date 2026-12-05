#include "Engine/VN/Runtime/StageInternal.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <ranges>
#include <unordered_set>

namespace px::vn {

using namespace stage_detail;

namespace {

// Where an actor stands and how it moves: kept by saves and rollback.
template <typename ActorT>
void CopyActorPlacement(const ActorT& actor, Stage::SavedActor& saved) {
    saved.rotation = actor.rotation;
    saved.z = actor.z;
    saved.flip = actor.flip;
    saved.anchorX = actor.anchorX;
    saved.moveFrom = actor.moveFrom;
    saved.moveElapsed = actor.moveElapsed;
    saved.moveDuration = actor.moveDuration;
    saved.moveEase = actor.moveDuration > 0.0f ? actor.moveEase : std::string{};
    saved.fadeSeconds = actor.fadeSeconds;
}

template <typename ActorT>
void RestoreActorPlacement(const Stage::SavedActor& saved, ActorT& actor) {
    const auto finite = [](const float value) { return std::isfinite(value); };
    actor.z = std::clamp(saved.z, -99, 99);
    actor.flip = saved.flip;
    actor.anchorX = finite(saved.anchorX) ? std::clamp(saved.anchorX, 0.0f, 1.0f) : 0.5f;
    const bool moving = finite(saved.moveDuration) && saved.moveDuration > 0.0f &&
                        finite(saved.moveElapsed) && finite(saved.moveFrom) &&
                        saved.moveElapsed >= 0.0f && saved.moveElapsed < saved.moveDuration;
    actor.moveFrom = moving ? saved.moveFrom : 0.0f;
    actor.moveElapsed = moving ? saved.moveElapsed : 0.0f;
    actor.moveDuration = moving ? saved.moveDuration : 0.0f;
    actor.moveEase = moving && !saved.moveEase.empty() ? saved.moveEase : std::string("outCubic");
    actor.fadeSeconds = finite(saved.fadeSeconds) ? std::clamp(saved.fadeSeconds, 0.0f, 600.0f) : 0.0f;
}

}  // namespace

std::vector<Stage::SavedNode> Stage::SnapshotNodes() const {
    std::vector<SavedNode> out;
    out.reserve(m_nodes.size());
    for (const auto& [name, node] : m_nodes) {
        SavedNode saved;
        saved.name = name;
        saved.kind = node.kind;
        saved.parent = node.parent;
        saved.children = node.children;
        saved.transform = node.transform;
        saved.z = node.z;
        saved.order = node.order;
        saved.visible = node.visible;
        saved.effect = node.effect;
        saved.effectProgress = node.effectProgress;
        saved.effectSeed = node.effectSeed;
        saved.effectParameters = node.effectParameters;
        out.push_back(std::move(saved));
    }
    std::ranges::sort(out, [](const SavedNode& left, const SavedNode& right) {
        if (left.order != right.order) return left.order < right.order;
        return left.name < right.name;
    });
    return out;
}

std::vector<Stage::SavedActor> Stage::Snapshot() const {
    std::vector<SavedActor> out;
    out.reserve(m_actors.size());
    for (const auto& [name, actor] : m_actors) {
        if (!actor.exiting) {
            out.push_back(SavedActor{ name, actor.imagePath, actor.slot, actor.offsetX,
                                      actor.offsetY, actor.scale, actor.prevImagePath,
                                      actor.alpha, actor.targetAlpha, actor.prevAlpha,
                                      actor.x, actor.targetX, actor.exiting,
                                      actor.effectOffsetX, actor.effectOffsetY,
                                      actor.effectScale, actor.effectAlpha,
                                      actor.action.request, actor.action.elapsed });
            CopyActorPlacement(actor, out.back());
        }
    }
    // By name, not in the hash table's order: the same stage saves the same
    // bytes with every standard library.
    std::ranges::sort(out, {}, &SavedActor::name);
    return out;
}

void Stage::Restore(const std::vector<SavedActor>& actors) {
    for (auto it = m_nodes.begin(); it != m_nodes.end();) {
        if (it->second.kind == NodeKind::Character) it = m_nodes.erase(it);
        else ++it;
    }
    for (auto& [_, node] : m_nodes) {
        std::erase_if(node.children, [this](const std::string& child) {
            return !m_nodes.contains(child);
        });
    }
    m_actors.clear();
    m_restoringActors = true;
    for (const SavedActor& s : actors) {
        SetCharacter(s.name, s.imagePath, s.slot, /*transition=*/false, s.offsetX, s.offsetY,
                     s.scale);
        auto restored = m_actors.find(s.name);
        if (restored == m_actors.end()) continue;
        RestoreActorPlacement(s, restored->second);
        restored->second.x = s.x;
        restored->second.targetX = s.targetX;
        if (auto node = m_nodes.find(s.name); node != m_nodes.end()) node->second.z = restored->second.z;
        restored->second.effectOffsetX = s.effectOffsetX;
        restored->second.effectOffsetY = s.effectOffsetY;
        restored->second.effectScale = s.effectScale;
        restored->second.effectAlpha = s.effectAlpha;
        restored->second.rotation = std::isfinite(s.rotation) ? s.rotation : 0.0f;
        if (s.action) (void)ResumeActorAction(restored->second.action, *s.action,
                                              s.actionElapsed);
    }
    m_restoringActors = false;
}

std::vector<Stage::SavedLayer> Stage::SnapshotLayers() const {
    std::vector<SavedLayer> out;
    out.reserve(m_layers.size());
    for (const auto& [name, layer] : m_layers) {
        out.push_back(SavedLayer{ name, layer.imagePath, layer.x, layer.y, layer.scale,
                                  layer.alpha, layer.z, layer.scaleY, layer.rotation,
                                  layer.anchored, layer.anchorX, layer.anchorY,
                                  layer.action.request, layer.action.elapsed });
    }
    std::ranges::sort(out, {}, &SavedLayer::name);
    return out;
}

void Stage::RestoreLayers(const std::vector<SavedLayer>& layers) {
    for (auto it = m_nodes.begin(); it != m_nodes.end();) {
        if (it->second.kind == NodeKind::Image) it = m_nodes.erase(it);
        else ++it;
    }
    for (auto& [_, node] : m_nodes) {
        std::erase_if(node.children, [this](const std::string& child) {
            return !m_nodes.contains(child);
        });
    }
    m_layers.clear();
    for (const SavedLayer& s : layers) {
        SetLayerTransform(s.name, s.imagePath, s.x, s.y, s.scale, s.scaleY,
                          s.rotation,
                          static_cast<std::uint8_t>(std::clamp(s.alpha, 0, 255)),
                          s.z);
        SetLayerAnchor(s.name, s.anchored, s.anchorX, s.anchorY);
        if (const auto layer = m_layers.find(s.name); layer != m_layers.end() && s.action)
            (void)ResumeActorAction(layer->second.action, *s.action, s.actionElapsed);
    }
}

Status Stage::RestoreNodes(const std::vector<SavedNode>& nodes) {
    if (nodes.size() > 4'096) {
        return Status::Fail(StageRestoreError(
            "PXSTAGE7521", "Saved stage graph exceeds the node limit"));
    }
    const auto finite = [](const float value) { return std::isfinite(value); };
    std::unordered_map<std::string, Node> candidate;
    int nextOrder = 1;
    for (const SavedNode& saved : nodes) {
        const auto& t = saved.transform;
        const bool validKind = saved.kind == NodeKind::Group ||
                               saved.kind == NodeKind::Image ||
                               saved.kind == NodeKind::Character;
        bool validEffect = std::isfinite(saved.effectProgress) &&
                           saved.effectProgress >= 0.0f &&
                           saved.effectProgress <= 1.0f &&
                           (saved.effect.empty() ||
                            m_renderer.HasCustomEffect(saved.effect, "node"));
        for (const auto& slot : saved.effectParameters)
            for (const float component : slot)
                validEffect = validEffect && std::isfinite(component);
        Node restored;
        restored.kind = saved.kind;
        restored.parent = saved.parent;
        restored.children = saved.children;
        restored.transform = saved.transform;
        restored.z = saved.z;
        restored.order = saved.order;
        restored.visible = saved.visible;
        restored.effect = saved.effect;
        restored.effectProgress = saved.effectProgress;
        restored.effectSeed = saved.effectSeed;
        restored.effectParameters = saved.effectParameters;
        if (!validKind || !validEffect || saved.name.empty() ||
            saved.name.size() > 128 ||
            saved.parent.size() > 128 || !finite(t.x) || !finite(t.y) ||
            !finite(t.scaleX) || !finite(t.scaleY) || !finite(t.rotation) ||
            !finite(t.opacity) || t.scaleX <= 0.0f || t.scaleY <= 0.0f ||
            t.opacity < 0.0f || t.opacity > 1.0f ||
            saved.z < -kNodeOrderLimit || saved.z > kNodeOrderLimit ||
            saved.order < -kNodeOrderLimit ||
            saved.order > kNodeOrderLimit ||
            !candidate.emplace(saved.name, std::move(restored))
                 .second) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7522", "Saved stage node is invalid", saved.name));
        }
        nextOrder = std::max(nextOrder, saved.order + 1);
    }
    std::unordered_map<std::string, std::unordered_set<std::string>> derived;
    for (const auto& [name, node] : candidate) {
        if (!node.parent.empty()) {
            const auto parent = candidate.find(node.parent);
            if (parent == candidate.end() || parent->second.kind != NodeKind::Group ||
                !derived[node.parent].insert(name).second) {
                return Status::Fail(StageRestoreError(
                    "PXSTAGE7523", "Saved stage node parent is invalid", name));
            }
        }
    }
    for (const auto& [name, node] : candidate) {
        if (node.kind == NodeKind::Image && !m_layers.contains(name)) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7524", "Saved image node has no layer payload", name));
        }
        if (node.kind == NodeKind::Character && !m_actors.contains(name)) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7525", "Saved character node has no actor payload", name));
        }
        std::unordered_set<std::string> declared;
        for (const auto& child : node.children) {
            if (!declared.insert(child).second) {
                return Status::Fail(StageRestoreError(
                    "PXSTAGE7526", "Saved stage node repeats a child", name));
            }
        }
        if (declared != derived[name]) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7527", "Saved stage parent/children links disagree",
                name));
        }
        std::string cursor = node.parent;
        for (std::size_t depth = 0; !cursor.empty() && depth <= candidate.size();
             ++depth) {
            if (cursor == name) {
                return Status::Fail(StageRestoreError(
                    "PXSTAGE7528", "Saved stage graph contains a cycle", name));
            }
            cursor = candidate.at(cursor).parent;
        }
        if (!cursor.empty()) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7528", "Saved stage graph contains a cycle", name));
        }
    }
    for (const auto& [name, _] : m_layers) {
        if (!candidate.contains(name) ||
            candidate.at(name).kind != NodeKind::Image)
            return Status::Fail(StageRestoreError(
                "PXSTAGE7529", "Saved stage graph omits a layer", name));
    }
    for (const auto& [name, _] : m_actors) {
        if (!candidate.contains(name) ||
            candidate.at(name).kind != NodeKind::Character)
            return Status::Fail(StageRestoreError(
                "PXSTAGE7530", "Saved stage graph omits an actor", name));
    }
    m_nodes = std::move(candidate);
    m_nextNodeOrder = nextOrder;
    return Status::Ok();
}

Stage::RuntimeState Stage::CaptureState() const {
    RuntimeState state;
    state.background = m_bgPath;
    state.previousBackground = m_prevBgPath;
    state.backgroundFade = m_bgFade;
    state.backgroundFadeSpeed = m_bgFadeSpeed;
    state.backgroundPlacement = m_bgPlacement;
    state.previousBackgroundPlacement = m_prevBgPlacement;
    state.backgroundAction = m_bgAction.request;
    state.backgroundActionElapsed = m_bgAction.elapsed;
    state.ruleActive = m_ruleState.active;
    state.ruleOldBackground = m_ruleState.oldBackgroundPath;
    state.ruleNewBackground = m_ruleState.newBackgroundPath;
    state.ruleMask = m_ruleState.rulePath;
    state.ruleProgress = m_ruleState.progress;
    state.ruleDuration = m_ruleState.duration;
    state.ruleVague = m_ruleState.vague;
    state.cameraX = m_cameraX;
    state.cameraY = m_cameraY;
    state.cameraZoom = m_cameraZoom;
    state.shakeRemaining = m_shakeRemaining;
    state.shakeDuration = m_shakeDuration;
    state.shakeAmplitude = m_shakeAmplitude;
    state.shakePhase = m_shakePhase;
    state.shakeAxis = m_shakeAxis;
    state.shakeCount = m_shakeCount;
    state.screenEffects = m_screenEffects;
    state.customEffect = m_customEffect;
    state.customEffectProgress = m_customEffectProgress;
    state.customEffectSeed = m_customEffectSeed;
    state.customEffectSequence = m_customEffectSequence;
    state.customEffectParameters = m_customEffectParameters;
    state.actors = Snapshot();
    // Exiting actors still affect the next frame and therefore must not be
    // discarded by the creator-oriented Snapshot() helper.
    for (const auto& [name, actor] : m_actors) {
        if (!actor.exiting) continue;
        state.actors.push_back(SavedActor{name, actor.imagePath, actor.slot, actor.offsetX,
                                           actor.offsetY, actor.scale, actor.prevImagePath,
                                           actor.alpha, actor.targetAlpha, actor.prevAlpha,
                                           actor.x, actor.targetX, true,
                                           actor.effectOffsetX, actor.effectOffsetY,
                                           actor.effectScale, actor.effectAlpha});
        CopyActorPlacement(actor, state.actors.back());
    }
    state.layers = SnapshotLayers();
    state.nodes = SnapshotNodes();
    state.autoArrange = m_autoArrange;
    state.particleEmitters = m_particles.Capture();
    if (m_motion) {
        state.motion = SavedMotion{m_motion->path, m_motion->position,
                                   m_motion->speed, m_motion->playing,
                                   m_motion->awaiting,
                                   m_motion->startMarkersPending};
    }
    state.tweens.reserve(m_tweens.size());
    for (const Tween& tween : m_tweens) {
        state.tweens.push_back(SavedTween{tween.isLayer, tween.name, tween.spec,
                                          tween.fromX, tween.fromY, tween.fromScale,
                                          tween.fromAlpha, tween.elapsed, tween.duration,
                                          tween.removeWhenDone, tween.fromRotation,
                                          tween.passes});
    }
    return state;
}

Status Stage::RestoreState(const RuntimeState& state) {
    const auto finite = [](const float value) { return std::isfinite(value); };
    if (!finite(state.backgroundFade) || !finite(state.ruleProgress) ||
        !finite(state.ruleDuration) ||
        (state.ruleActive &&
         (state.ruleOldBackground.empty() || state.ruleNewBackground.empty() ||
          state.ruleMask.empty() || state.ruleProgress < 0.0f ||
          state.ruleProgress >= 1.0f || state.ruleDuration <= 0.0f ||
          state.ruleVague < 1)) ||
        !finite(state.cameraX) ||
        !finite(state.cameraY) || !finite(state.cameraZoom) || state.cameraZoom <= 0.0f ||
        !finite(state.shakeRemaining) || !finite(state.shakeDuration) ||
        !finite(state.shakeAmplitude) || !finite(state.shakePhase) ||
        !finite(state.customEffectProgress) ||
        state.customEffectProgress < 0.0f || state.customEffectProgress > 1.0f ||
        (!state.customEffect.empty() &&
         !m_renderer.HasCustomEffect(state.customEffect, "stage"))) {
        return Status::Fail(StageRestoreError(
            "PXSTAGE7510", "Saved stage state contains invalid numbers"));
    }
    ClearAll();
    m_bgPath = state.background;
    m_prevBgPath = state.previousBackground;
    m_bgFade = std::clamp(state.backgroundFade, 0.0f, 1.0f);
    m_bgFadeSpeed = std::isfinite(state.backgroundFadeSpeed) &&
                            state.backgroundFadeSpeed > 0.0f
                        ? state.backgroundFadeSpeed
                        : kBgFadeSpeed;
    const auto validPlacement = [&finite](const std::optional<Placement>& value) {
        return !value || (finite(value->x) && finite(value->y) &&
                          finite(value->zoom) && value->zoom > 0.0f &&
                          finite(value->rotation) && finite(value->anchorX) &&
                          finite(value->anchorY));
    };
    if (!validPlacement(state.backgroundPlacement) ||
        !validPlacement(state.previousBackgroundPlacement))
        return Status::Fail(StageRestoreError(
            "PXSTAGE7510", "Saved background framing contains invalid numbers"));
    m_bgPlacement = state.backgroundPlacement;
    m_prevBgPlacement = state.previousBackgroundPlacement;
    m_bgInstant = false;
    m_bgWait = 0.0f;
    m_cameraX = state.cameraX;
    m_cameraY = state.cameraY;
    m_cameraZoom = state.cameraZoom;
    m_shakeRemaining = std::max(0.0f, state.shakeRemaining);
    m_shakeDuration = std::max(0.0f, state.shakeDuration);
    m_shakeAmplitude = state.shakeAmplitude;
    m_shakePhase = state.shakePhase;
    m_shakeAxis = state.shakeAxis == 'h' || state.shakeAxis == 'v' || state.shakeAxis == 'r'
        ? state.shakeAxis : 0;
    m_shakeCount = m_shakeAxis ? std::clamp(state.shakeCount, 1, 100) : 0;
    m_screenEffects = state.screenEffects;
    m_customEffect = state.customEffect;
    m_customEffectProgress = state.customEffectProgress;
    m_customEffectSeed = state.customEffectSeed;
    m_customEffectSequence = state.customEffectSequence;
    m_customEffectParameters = state.customEffectParameters;
    for (const auto& slot : m_customEffectParameters)
        for (const float component : slot)
            if (!finite(component))
                return Status::Fail(StageRestoreError(
                    "PXSTAGE7510",
                    "Saved custom effect parameters contain invalid numbers"));
    for (const SavedActor& saved : state.actors) {
        if (saved.name.empty() || !finite(saved.alpha) || !finite(saved.targetAlpha) ||
            !finite(saved.previousAlpha) || !finite(saved.x) || !finite(saved.targetX) ||
            !finite(saved.offsetX) || !finite(saved.offsetY) || !finite(saved.scale) ||
            saved.scale <= 0.0f || !finite(saved.effectOffsetX) ||
            !finite(saved.effectOffsetY) || !finite(saved.effectScale) ||
            saved.effectScale <= 0.0f || !finite(saved.effectAlpha) ||
            saved.effectAlpha < 0.0f || saved.effectAlpha > 1.0f) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7511", "Saved actor state is invalid", saved.name));
        }
        Actor actor;
        actor.imagePath = saved.imagePath;
        actor.prevImagePath = saved.previousImagePath;
        actor.slot = saved.slot;
        actor.alpha = saved.alpha;
        actor.targetAlpha = saved.targetAlpha;
        actor.prevAlpha = saved.previousAlpha;
        actor.x = saved.x;
        actor.targetX = saved.targetX;
        actor.offsetX = saved.offsetX;
        actor.offsetY = saved.offsetY;
        actor.scale = saved.scale;
        actor.effectOffsetX = saved.effectOffsetX;
        actor.effectOffsetY = saved.effectOffsetY;
        actor.effectScale = saved.effectScale;
        actor.effectAlpha = saved.effectAlpha;
        actor.rotation = std::isfinite(saved.rotation) ? saved.rotation : 0.0f;
        RestoreActorPlacement(saved, actor);
        actor.exiting = saved.exiting;
        if (saved.action) (void)ResumeActorAction(actor.action, *saved.action,
                                                  saved.actionElapsed);
        m_actors.emplace(saved.name, std::move(actor));
        Node& node = EnsureNode(saved.name, NodeKind::Character);
        node.z = actor.z;
    }
    m_autoArrange = state.autoArrange;
    RestoreLayers(state.layers);
    if (!state.nodes.empty()) {
        if (Status restored = RestoreNodes(state.nodes); !restored) return restored;
    }
    if (Status particles = m_particles.Restore(state.particleEmitters); !particles)
        return particles;
    m_tweens.clear();
    for (const SavedTween& saved : state.tweens) {
        if (saved.target.empty() || !finite(saved.elapsed) || !finite(saved.duration) ||
            saved.duration <= 0.0f || saved.elapsed < 0.0f || saved.elapsed > saved.duration) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7512", "Saved stage animation is invalid", saved.target));
        }
        m_tweens.push_back(Tween{saved.layer, saved.target, saved.spec, saved.fromX,
                                  saved.fromY, saved.fromScale, saved.fromAlpha,
                                  saved.elapsed, saved.duration,
                                  saved.removeWhenDone, saved.fromRotation,
                                  std::max(0, saved.passes)});
    }
    if (state.ruleActive) {
        m_bgPath = state.ruleOldBackground;
        SetBackgroundRule(state.ruleNewBackground, state.ruleMask,
                          std::max(1, static_cast<int>(std::lround(state.ruleDuration * 1000.0f))),
                          state.ruleVague);
        if (!m_ruleState.active) {
            return Status::Fail(StageRestoreError(
                "PXSTAGE7513", "Saved rule transition assets cannot be restored",
                state.ruleMask));
        }
        m_ruleState.progress = state.ruleProgress;
    }
    if (state.backgroundAction && !m_bgPath.empty())
        (void)ResumeActorAction(m_bgAction, *state.backgroundAction,
                                state.backgroundActionElapsed);
    if (state.motion) {
        const auto& saved = *state.motion;
        if (!std::isfinite(saved.position) || saved.position < 0.0 ||
            (saved.awaiting && !saved.playing) ||
            (saved.startMarkersPending && saved.position != 0.0))
            return Status::Fail(StageRestoreError(
                "PXSTAGE7527", "Saved Stage motion state is invalid"));
        if (Status status = PlayMotion(saved.path, saved.speed, saved.awaiting);
            !status) return status;
        if ((!m_motion->clip.loop && saved.position > m_motion->clip.duration) ||
            (m_motion->clip.loop && saved.position >= m_motion->clip.duration) ||
            (!saved.playing &&
             (m_motion->clip.loop ||
              saved.position != m_motion->clip.duration)))
            return Status::Fail(StageRestoreError(
                "PXSTAGE7527", "Saved Stage motion time is out of range"));
        m_motion->position = saved.position;
        m_motion->sampler.Seek(saved.position);
        m_motion->playing = saved.playing;
        m_motion->startMarkersPending = saved.startMarkersPending;
    }
    return Status::Ok();
}

}  // namespace px::vn
