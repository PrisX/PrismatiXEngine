#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace px::vn {

using namespace stage_detail;

namespace {
std::uint32_t EffectSeed(const std::string_view node,
                         const std::string_view effect) {
    std::uint32_t hash = 2166136261u;
    for (const auto text : {node, effect}) {
        for (const unsigned char character : text) {
            hash ^= character;
            hash *= 16777619u;
        }
        hash ^= 0xffu;
        hash *= 16777619u;
    }
    return hash;
}
}  // namespace

void Stage::SetLayer(const std::string& name, const std::string& imagePath, float x, float y,
                     float scale, std::uint8_t alpha, int z) {
    SetLayerTransform(name, imagePath, x, y, scale, scale, 0.0f, alpha, z);
}

void Stage::SetLayerTransform(const std::string& name, const std::string& imagePath,
                              const float x, const float y, const float scaleX,
                              const float scaleY, const float rotation,
                              const std::uint8_t alpha, const int z) {
    if (name.empty()) {
        return;
    }
    Layer& layer = m_layers[name];
    if (layer.imagePath != imagePath) layer.action = {};
    layer.imagePath = imagePath;
    layer.x = x;
    layer.y = y;
    layer.scale = scaleX > 0.0f ? scaleX : 1.0f;
    layer.scaleY = scaleY > 0.0f ? scaleY : 1.0f;
    layer.rotation = std::isfinite(rotation) ? rotation : 0.0f;
    layer.alpha = alpha;
    layer.z = z;
    Node& node = EnsureNode(name, NodeKind::Image);
    node.transform = NodeTransform{layer.x, layer.y, layer.scale, layer.scaleY,
                                   layer.rotation,
                                   static_cast<float>(layer.alpha) / 255.0f};
    node.z = layer.z;
}

void Stage::SetLayerAnchor(const std::string& name, const bool anchored,
                           const float x, const float y) {
    const auto found = m_layers.find(name);
    if (found == m_layers.end()) return;
    found->second.anchored = anchored && std::isfinite(x) && std::isfinite(y);
    found->second.anchorX = found->second.anchored ? x : 0.0f;
    found->second.anchorY = found->second.anchored ? y : 0.0f;
}

void Stage::FadeOutLayer(const std::string& name, const int durationMs) {
    const auto found = m_layers.find(name);
    if (found == m_layers.end()) return;
    if (durationMs <= 0 || m_fastForward) {
        ClearLayer(name);
        return;
    }
    std::erase_if(m_tweens, [&name](const Tween& tween) { return tween.name == name; });
    Tween tween;
    tween.isLayer = true;
    tween.name = name;
    tween.spec.hasAlpha = true;
    tween.spec.alpha = 0.0f;
    tween.spec.durationMs = durationMs;
    tween.spec.ease = "linear";
    tween.fromX = found->second.x;
    tween.fromY = found->second.y;
    tween.fromScale = found->second.scale;
    tween.fromAlpha = static_cast<float>(found->second.alpha);
    tween.duration = static_cast<float>(durationMs) / 1000.0f;
    tween.removeWhenDone = true;
    m_tweens.push_back(std::move(tween));
}

std::vector<std::string> Stage::LayerNames() const {
    std::vector<std::string> names;
    names.reserve(m_layers.size());
    for (const auto& [name, layer] : m_layers) names.push_back(name);
    return names;
}

void Stage::ClearLayer(const std::string& name) {
    if (const auto found = m_nodes.find(name);
        found != m_nodes.end() && found->second.kind == NodeKind::Image) {
        RemoveNode(name);
    } else {
        m_layers.erase(name);
    }
}

Stage::Node& Stage::EnsureNode(const std::string& name, const NodeKind kind) {
    const auto [found, inserted] = m_nodes.try_emplace(name);
    if (inserted) found->second.order = m_nextNodeOrder++;
    found->second.kind = kind;
    return found->second;
}

bool Stage::WouldCreateNodeCycle(const std::string& name,
                                 const std::string& parent) const {
    std::string cursor = parent;
    for (std::size_t depth = 0; !cursor.empty() && depth <= m_nodes.size(); ++depth) {
        if (cursor == name) return true;
        const auto found = m_nodes.find(cursor);
        if (found == m_nodes.end()) return false;
        cursor = found->second.parent;
    }
    return !cursor.empty();
}

bool Stage::SetGroupNode(const std::string& name, const std::string& parent) {
    if (name.empty() || name.size() > 128) return false;
    const bool existed = m_nodes.contains(name);
    if (const auto found = m_nodes.find(name);
        found != m_nodes.end() && found->second.kind != NodeKind::Group)
        return false;
    EnsureNode(name, NodeKind::Group);
    if (!SetNodeParent(name, parent)) {
        if (!existed) m_nodes.erase(name);
        return false;
    }
    return true;
}

bool Stage::SetNodeParent(const std::string& name, const std::string& parent) {
    auto found = m_nodes.find(name);
    if (found == m_nodes.end() || name == parent) return false;
    if (!parent.empty()) {
        const auto target = m_nodes.find(parent);
        if (target == m_nodes.end() || target->second.kind != NodeKind::Group ||
            WouldCreateNodeCycle(name, parent))
            return false;
    }
    if (!found->second.parent.empty()) {
        if (auto old = m_nodes.find(found->second.parent); old != m_nodes.end()) {
            std::erase(old->second.children, name);
        }
    }
    found->second.parent = parent;
    if (!parent.empty()) {
        auto& children = m_nodes.at(parent).children;
        if (std::ranges::find(children, name) == children.end())
            children.push_back(name);
    }
    return true;
}

bool Stage::SetNodeTransform(const std::string& name,
                             const NodeTransform& transform) {
    auto found = m_nodes.find(name);
    if (found == m_nodes.end() || !std::isfinite(transform.x) ||
        !std::isfinite(transform.y) || !std::isfinite(transform.scaleX) ||
        !std::isfinite(transform.scaleY) || !std::isfinite(transform.rotation) ||
        !std::isfinite(transform.opacity) || transform.scaleX <= 0.0f ||
        transform.scaleY <= 0.0f || transform.opacity < 0.0f ||
        transform.opacity > 1.0f)
        return false;
    found->second.transform = transform;
    if (found->second.kind == NodeKind::Image) {
        if (auto layer = m_layers.find(name); layer != m_layers.end()) {
            layer->second.x = transform.x;
            layer->second.y = transform.y;
            layer->second.scale = transform.scaleX;
            layer->second.scaleY = transform.scaleY;
            layer->second.rotation = transform.rotation;
            layer->second.alpha = static_cast<std::uint8_t>(
                std::lround(transform.opacity * 255.0f));
        }
    }
    return true;
}

bool Stage::SetNodeOrder(const std::string& name, const int z,
                         const int order) {
    auto found = m_nodes.find(name);
    if (found == m_nodes.end() || z < -kNodeOrderLimit ||
        z > kNodeOrderLimit || order < -kNodeOrderLimit ||
        order > kNodeOrderLimit)
        return false;
    found->second.z = z;
    found->second.order = order;
    m_nextNodeOrder = std::max(m_nextNodeOrder, order + 1);
    if (found->second.kind == NodeKind::Image) {
        if (auto layer = m_layers.find(name); layer != m_layers.end())
            layer->second.z = z;
    }
    return true;
}

bool Stage::SetNodeVisibility(const std::string& name, const bool visible) {
    auto found = m_nodes.find(name);
    if (found == m_nodes.end()) return false;
    found->second.visible = visible;
    return true;
}

bool Stage::SetNodeEffect(
    const std::string& name, const std::string_view effect,
    const float progress,
    const graphics::CustomEffectNamedParameters& parameters) {
    auto found = m_nodes.find(name);
    if (found == m_nodes.end() || !std::isfinite(progress) ||
        !m_renderer.HasCustomEffect(effect, "node"))
        return false;
    const auto resolved = parameters.empty()
                              ? m_renderer.CustomEffectDefaults(effect)
                              : m_renderer.ResolveCustomEffectParameters(
                                    effect, parameters);
    if (!resolved) return false;
    found->second.effect = std::string(effect);
    found->second.effectProgress = std::clamp(progress, 0.0f, 1.0f);
    found->second.effectSeed = EffectSeed(name, effect);
    found->second.effectParameters = *resolved;
    return true;
}

void Stage::ClearNodeEffect(const std::string_view name) {
    const auto found = m_nodes.find(std::string(name));
    if (found == m_nodes.end()) return;
    found->second.effect.clear();
    found->second.effectProgress = 0.0f;
    found->second.effectSeed = 0;
    found->second.effectParameters = {};
}

void Stage::RemoveNode(const std::string& name) {
    auto found = m_nodes.find(name);
    if (found == m_nodes.end()) return;
    const std::vector<std::string> children = found->second.children;
    for (const auto& child : children) RemoveNode(child);
    if (!found->second.parent.empty()) {
        if (auto parent = m_nodes.find(found->second.parent);
            parent != m_nodes.end())
            std::erase(parent->second.children, name);
    }
    if (found->second.kind == NodeKind::Image) m_layers.erase(name);
    if (found->second.kind == NodeKind::Character) m_actors.erase(name);
    std::erase_if(m_tweens,
                  [&name](const Tween& tween) { return tween.name == name; });
    m_nodes.erase(found);
}

bool Stage::SetParticleEmitter(const std::string& name,
                               const ParticleEmitterSpec& spec) {
    return m_particles.Set(name, spec);
}

void Stage::ClearParticleEmitter(const std::string_view name) {
    m_particles.Clear(name);
}

std::vector<ParticleSample> Stage::SampleParticles(
    const std::string_view name, const int width, const int height) const {
    return m_particles.Samples(name, width, height);
}

Stage::WorldNodeTransform Stage::ResolveNodeTransform(
    const std::string& name, const Vec2 leafPivot) const {
    WorldNodeTransform world;
    std::vector<std::pair<std::string, const Node*>> chain;
    std::string cursor = name;
    while (!cursor.empty() && chain.size() <= m_nodes.size()) {
        const auto found = m_nodes.find(cursor);
        if (found == m_nodes.end()) break;
        chain.emplace_back(cursor, &found->second);
        cursor = found->second.parent;
    }
    std::ranges::reverse(chain);
    for (std::size_t index = 0; index < chain.size(); ++index) {
        const Node& node = *chain[index].second;
        const float radians = node.transform.rotation * 0.017453292519943295f;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        const float localA = cosine * node.transform.scaleX;
        const float localB = sine * node.transform.scaleX;
        const float localC = -sine * node.transform.scaleY;
        const float localD = cosine * node.transform.scaleY;
        float localTx = node.transform.x;
        float localTy = node.transform.y;
        if (index + 1 == chain.size() &&
            (leafPivot.x != 0.0f || leafPivot.y != 0.0f)) {
            // Legacy image/actor rotation is centre-based. Express that as a
            // true affine local matrix before composing it with its parents.
            localTx += node.transform.scaleX * leafPivot.x -
                       (localA * leafPivot.x + localC * leafPivot.y);
            localTy += node.transform.scaleY * leafPivot.y -
                       (localB * leafPivot.x + localD * leafPivot.y);
        }
        const WorldNodeTransform parent = world;
        world.a = parent.a * localA + parent.c * localB;
        world.b = parent.b * localA + parent.d * localB;
        world.c = parent.a * localC + parent.c * localD;
        world.d = parent.b * localC + parent.d * localD;
        world.tx = parent.a * localTx + parent.c * localTy + parent.tx;
        world.ty = parent.b * localTx + parent.d * localTy + parent.ty;
        world.opacity *= node.transform.opacity;
        world.visible = world.visible && node.visible;
    }
    return world;
}

std::vector<std::string> Stage::ResolveNodeEffectPath(
    const std::string& name) const {
    std::vector<std::string> path;
    std::string cursor = name;
    for (std::size_t depth = 0; !cursor.empty() && depth <= m_nodes.size();
         ++depth) {
        const auto found = m_nodes.find(cursor);
        if (found == m_nodes.end()) break;
        if (!found->second.effect.empty()) path.push_back(cursor);
        cursor = found->second.parent;
    }
    std::ranges::reverse(path);
    return path;
}

Stage::NodeSortKey Stage::ResolveNodeSortKey(const std::string& name) const {
    NodeSortKey key;
    std::vector<std::pair<std::string, const Node*>> chain;
    std::string cursor = name;
    while (!cursor.empty() && chain.size() <= m_nodes.size()) {
        const auto found = m_nodes.find(cursor);
        if (found == m_nodes.end()) break;
        chain.emplace_back(cursor, &found->second);
        cursor = found->second.parent;
    }
    std::ranges::reverse(chain);
    bool stackingContext = false;
    std::int64_t cumulativeZ = 0;
    for (const auto& [nodeName, node] : chain) {
        cumulativeZ += node->z;
        key.path.emplace_back(node->z, node->order, nodeName);
        // An effected group is a stacking context: all descendants remain
        // contiguous so the group can be captured and shaded exactly once.
        if (!stackingContext && !node->effect.empty()) {
            key.z = cumulativeZ;
            stackingContext = true;
        }
    }
    if (!stackingContext) key.z = cumulativeZ;
    return key;
}

}  // namespace px::vn
