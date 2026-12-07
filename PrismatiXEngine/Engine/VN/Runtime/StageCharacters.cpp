#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Support/Logger.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

namespace px::vn {

using namespace stage_detail;

const Stage::LayeredPortrait* Stage::ResolveLayeredPortrait(
    const std::string& path) {
    if(!path.ends_with(".pxportrait"))return nullptr;
    const auto assetSession=m_assets.AssetSession();
    if(m_portraitAssetSession!=assetSession){
        m_layeredPortraits.clear();
        m_invalidLayeredPortraits.clear();
        m_portraitReads.clear();
        m_portraitAssetSession=assetSession;
    }
    if(const auto found=m_layeredPortraits.find(path);
       found!=m_layeredPortraits.end())return &found->second;
    if(m_invalidLayeredPortraits.contains(path))return nullptr;
    std::optional<std::string> text;
    if(const auto read=m_portraitReads.find(path);read!=m_portraitReads.end()){
        try{
            text=read->second.get();
        }catch(const std::exception&){
            text=m_assets.ReadTextAsset(path);
        }
        m_portraitReads.erase(read);
    }else text=m_assets.ReadTextAsset(path);
    auto portrait=text ? sdk::ParseLayeredPortrait(*text) : std::nullopt;
    if(!portrait){
        m_invalidLayeredPortraits[path]=true;
        PX_LOG_WARN("Stage: invalid layered portrait descriptor '{}'",path);
        return nullptr;
    }
    for(const auto& layer:portrait->layers){
        m_assets.PreloadTexture(layer.path,
            graphics::AssetPreloadPriority::High);
        for(const auto* frames:{&layer.blink,&layer.mouth})
            for(const auto& frame:*frames)
                m_assets.PreloadTexture(frame.path,
                    graphics::AssetPreloadPriority::High);
    }
    return &m_layeredPortraits.emplace(path,std::move(*portrait)).first->second;
}

void Stage::PreloadCharacter(const std::string& imagePath) {
    if(imagePath.empty())return;
    if(!imagePath.ends_with(".pxportrait")){
        m_assets.PreloadTexture(imagePath,graphics::AssetPreloadPriority::High);
        return;
    }
    // Lookahead must not wait for the disk: an unseen descriptor is read on
    // a worker, and Update preloads its layers once it has arrived.
    if(!m_layeredPortraits.contains(imagePath)&&
       !m_invalidLayeredPortraits.contains(imagePath)){
        const auto read=m_portraitReads.find(imagePath);
        if(read==m_portraitReads.end()){
            m_portraitReads.emplace(imagePath,jobs::JobSystem::Shared().Submit(
                [assets=&m_assets,imagePath]{return assets->ReadTextAsset(imagePath);}));
            return;
        }
        if(read->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    }
    if(const auto* portrait=ResolveLayeredPortrait(imagePath)){
        for(const auto& layer:portrait->layers){
            m_assets.PreloadTexture(layer.path,graphics::AssetPreloadPriority::High);
            for(const auto* frames:{&layer.blink,&layer.mouth})
                for(const auto& frame:*frames)
                    m_assets.PreloadTexture(frame.path,
                        graphics::AssetPreloadPriority::High);
        }
    }
}

void Stage::SetCharacter(const std::string& name, const std::string& imagePath, int slot,
                         bool transition, float offsetX, float offsetY, float scale) {
    if (name.empty()) return;
    if (!ValidSlot(slot)) slot = 2;
    Actor& actor = m_actors[name];
    const bool isNew = actor.imagePath.empty();
    Node& node = EnsureNode(name, NodeKind::Character);
    node.z = actor.z;
    const bool imageChanged = !isNew && actor.imagePath != imagePath;
    if (imageChanged && transition) {
        // Expression change: crossfade the old sprite out under the new one.
        actor.prevImagePath = actor.imagePath;
        actor.prevAlpha = actor.alpha;
        actor.alpha = 0.0f;
    }
    actor.imagePath = imagePath;
    const bool moved = !isNew && actor.slot != slot;
    actor.slot = slot;
    actor.offsetX = offsetX;
    actor.offsetY = offsetY;
    actor.scale = scale > 0.0f ? scale : 1.0f;
    actor.exiting = false;
    actor.targetAlpha = 255.0f;
    if (slot != kSlotArranged) {
        const float target = SlotX(slot, actor);
        if (isNew) {
            // A newcomer comes in from the side it stands on while it fades
            // in (automatic direction), or just fades in.
            actor.targetX = target;
            actor.x = target;
            actor.moveDuration = 0.0f;
            if (transition && !m_restoringActors) StartEntrance(actor);
        } else if (moved || actor.targetX != target) {
            StartMove(actor, target, transition ? 0.4f : 0.0f, "outCubic");
        }
    }
    if (isNew) actor.alpha = transition ? 0.0f : 255.0f;
    if (!transition) {
        actor.alpha = actor.targetAlpha;
        actor.prevImagePath.clear();
        actor.prevAlpha = 0.0f;
    }
    if (!m_restoringActors) Arrange(isNew ? name : std::string{});
    if (isNew && slot == kSlotArranged && transition && !m_restoringActors) StartEntrance(actor);
    if (isNew && !m_restoringActors) {
        // A newcomer is drawn with its focus from the start (no flash of
        // brightness while it fades in), and the camera leans towards a
        // character's first entrance in the scene.
        actor.focus = FocusTarget(name);
        if (std::ranges::find(m_appearedInScene, name) == m_appearedInScene.end()) {
            m_appearedInScene.push_back(name);
            if (transition && slot != kSlotOffstageLeft && slot != kSlotOffstageRight)
                LeanCameraTowards(actor.targetX);
        }
    }
}

std::optional<Stage::CharacterPlacement> Stage::FindCharacterPlacement(
    const std::string& name) const {
    const auto found = m_actors.find(name);
    if (found == m_actors.end() || found->second.exiting ||
        found->second.imagePath.empty())
        return std::nullopt;
    const Actor& actor = found->second;
    return CharacterPlacement{actor.slot, actor.offsetX, actor.offsetY, actor.scale,
                              actor.rotation};
}

bool Stage::SetCharacterRotation(const std::string& name, const float degrees) {
    const auto found = m_actors.find(name);
    if (found == m_actors.end() || !std::isfinite(degrees)) return false;
    found->second.rotation = degrees;
    std::erase_if(m_tweens, [&](const Tween& tween) {
        return !tween.isLayer && tween.name == name && tween.spec.hasRotation;
    });
    return true;
}

std::optional<std::string> Stage::CharacterImage(const std::string& name) const {
    const auto found = m_actors.find(name);
    if (found == m_actors.end() || found->second.exiting || found->second.imagePath.empty())
        return std::nullopt;
    return found->second.imagePath;
}

void Stage::SetLipSync(std::string character, const float level) {
    m_lipSyncCharacter = std::move(character);
    m_lipSyncLevel = std::isfinite(level) ? std::clamp(level, 0.0f, 1.0f) : 0.0f;
}

std::optional<Stage::FaceFrames> Stage::CharacterFaceFrames(
    const std::string& name) const {
    const auto found = m_actors.find(name);
    if (found == m_actors.end() || found->second.exiting) return std::nullopt;
    const Actor& actor = found->second;
    FaceFrames frames;
    frames.mouth = actor.mouthFrame;
    if (const auto portrait = m_layeredPortraits.find(actor.imagePath);
        portrait != m_layeredPortraits.end())
        for (const auto& layer : portrait->second.layers)
            frames.blink = std::max(frames.blink,
                                    BlinkFrame(actor.blinkTime, layer.blink.size()));
    return frames;
}

float Stage::NextBlinkWait() {
    m_blinkRandom = m_blinkRandom * 1664525u + 1013904223u;
    const float unit = static_cast<float>(m_blinkRandom >> 8) / 16777216.0f;
    return kBlinkMinWait + (kBlinkMaxWait - kBlinkMinWait) * unit;
}

void Stage::UpdateFace(const std::string& name, Actor& actor, const float dt) {
    std::size_t blinkFrames = 0;
    std::size_t mouthFrames = 0;
    // Only descriptors already parsed: the frame loop never reads a file.
    if (const auto portrait = m_layeredPortraits.find(actor.imagePath);
        portrait != m_layeredPortraits.end()) {
        for (const auto& layer : portrait->second.layers) {
            blinkFrames = std::max(blinkFrames, layer.blink.size());
            mouthFrames = std::max(mouthFrames, layer.mouth.size());
        }
    }
    if (blinkFrames == 0 || m_fastForward || actor.exiting) {
        actor.blinkTime = -1.0f;
    } else {
        if (actor.blinkWait < 0.0f) actor.blinkWait = NextBlinkWait();
        if (actor.blinkTime >= 0.0f) {
            actor.blinkTime += dt;
            const float length = kBlinkFrameSeconds *
                                 static_cast<float>(2 * blinkFrames - 1);
            if (actor.blinkTime >= length) {
                actor.blinkTime = -1.0f;
                actor.blinkWait = NextBlinkWait();
            }
        } else if ((actor.blinkWait -= dt) <= 0.0f) {
            actor.blinkTime = 0.0f;
        }
    }
    int mouth = -1;
    const float level = name == m_lipSyncCharacter ? m_lipSyncLevel : 0.0f;
    if (mouthFrames > 0 && level > kMouthQuiet && !m_fastForward) {
        const float open = std::min(1.0f, (level - kMouthQuiet) / (kMouthLoud - kMouthQuiet));
        mouth = std::min(static_cast<int>(mouthFrames) - 1,
                         static_cast<int>(open * static_cast<float>(mouthFrames)));
    }
    actor.mouthHold = std::max(0.0f, actor.mouthHold - dt);
    if (mouthFrames == 0) {
        actor.mouthFrame = -1;
    } else if (mouth != actor.mouthFrame && actor.mouthHold <= 0.0f) {
        actor.mouthFrame = mouth;
        actor.mouthHold = kMouthFrameSeconds;
    }
}

std::optional<std::string> Stage::CharacterPortraitBase(const std::string& name) {
    const auto image = CharacterImage(name);
    const auto* portrait = image ? ResolveLayeredPortrait(*image) : nullptr;
    if (portrait == nullptr) return std::nullopt;
    std::string base;
    for (const auto& layer : portrait->layers) {
        if (layer.role != PortraitLayer::Role::Base) continue;
        if (!base.empty()) base += '\n';
        base += layer.path;
    }
    if (base.empty()) return std::nullopt;
    return base;
}

void Stage::SetCharacterAuto(const std::string& name, const std::string& imagePath,
                             const int slot, const float offsetX, const float offsetY,
                             const float scale) {
    if(name.empty())return;
    const auto found=m_actors.find(name);
    bool transition=found==m_actors.end()||found->second.imagePath.empty();
    if(!transition && found->second.imagePath!=imagePath){
        const auto* previous=ResolveLayeredPortrait(found->second.imagePath);
        const auto* current=ResolveLayeredPortrait(imagePath);
        if(previous && current && previous->width==current->width &&
           previous->height==current->height &&
           previous->layers.size()==current->layers.size()){
            bool hasBase=false;
            bool changedExpression=false;
            bool compatible=true;
            for(std::size_t index=0;index<previous->layers.size();++index){
                const auto& left=previous->layers[index];
                const auto& right=current->layers[index];
                if(left.role!=right.role){compatible=false;break;}
                const bool unchanged=left.path==right.path && left.x==right.x &&
                    left.y==right.y && left.width==right.width &&
                    left.height==right.height && left.opacity==right.opacity;
                if(left.role==PortraitLayer::Role::Base){
                    hasBase=true;
                    if(!unchanged){compatible=false;break;}
                }else if(!unchanged)changedExpression=true;
            }
            transition=compatible && hasBase && changedExpression;
        }
    }
    SetCharacter(name,imagePath,slot,transition,offsetX,offsetY,scale);
}

bool Stage::PlayActorAction(const std::string& name, const ActorActionRequest& request) {
    const auto found = m_actors.find(name);
    if (found == m_actors.end() || found->second.exiting) return false;
    return StartActorAction(found->second.action, request);
}

bool Stage::PlayImageAction(const std::string& name, const ActorActionRequest& request) {
    if (name == "$bg") return !m_bgPath.empty() && StartActorAction(m_bgAction, request);
    const auto found = m_layers.find(name);
    return found != m_layers.end() && StartActorAction(found->second.action, request);
}

void Stage::ClearCharacter(const std::string& name, bool transition) {
    auto it = m_actors.find(name);
    if (it == m_actors.end()) {
        return;
    }
    if (!transition) {
        RemoveNode(name);
    } else {
        it->second.exiting = true;
        it->second.targetAlpha = 0.0f;
        StartExit(it->second);
    }
    // The others close up while it fades where it stood.
    Arrange();
}

void Stage::ClearCharacters(const bool transition) {
    if (transition) {
        for (auto& entry : m_actors) {
            auto& actor = entry.second;
            if (!actor.exiting) StartExit(actor);
            actor.exiting = true;
            actor.targetAlpha = 0.0f;
        }
        return;
    }
    std::vector<std::string> names;
    names.reserve(m_actors.size());
    for (const auto& entry : m_actors) names.push_back(entry.first);
    for (const auto& name : names) RemoveNode(name);
}

void Stage::MoveCharacter(const std::string& name, int slot, const int durationMs,
                          const std::string& ease) {
    auto it = m_actors.find(name);
    if (it == m_actors.end() || !ValidSlot(slot)) {
        return;
    }
    Actor& actor = it->second;
    const bool wasArranged = actor.slot == kSlotArranged;
    actor.slot = slot;
    // A move to the arranged slot joins the others; any other slot leaves them.
    if (slot != kSlotArranged)
        StartMove(actor, SlotX(slot, actor), static_cast<float>(std::max(0, durationMs)) / 1000.0f, ease);
    if (wasArranged || slot == kSlotArranged) Arrange();
}

void Stage::HarvestPortraitReads() {
    if(m_portraitReads.empty())return;
    std::vector<std::string> ready;
    for(const auto& [path,read]:m_portraitReads)
        if(read.wait_for(std::chrono::seconds(0))==std::future_status::ready)
            ready.push_back(path);
    for(const auto& path:ready)(void)ResolveLayeredPortrait(path);
}

}  // namespace px::vn
