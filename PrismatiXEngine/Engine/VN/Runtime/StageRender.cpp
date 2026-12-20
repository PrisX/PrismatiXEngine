#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Animation/MotionRenderer.h"
#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>

namespace px::vn {

using namespace stage_detail;

void Stage::Render() {
    const bool compositing = m_renderer.BeginStageLayer();
    int logicalW = 0, logicalH = 0;
    m_renderer.GetLogicalSize(logicalW, logicalH);
    // The authored camera, and on top of it the automatic lean (a little
    // closer and towards a character), about the stage centre. A target at a
    // depth other than 0 draws under its own share of it (StageCamera.cpp).
    const auto autoCamera = AutoCamera();
    const float centreX = static_cast<float>(logicalW) * 0.5f;
    const float centreY = static_cast<float>(logicalH) * 0.5f;
    const float stageW = static_cast<float>(logicalW), stageH = static_cast<float>(logicalH);
    const graphics::AffineTransform2D stageCamera = CameraTransform(0.0f, stageW, stageH);
    const bool plainCamera = m_depths.empty() && m_cameraRotation == 0.0f &&
                             (m_cameraSway <= 0.0f || m_reducedMotion) && m_cameraBlur <= 0.0f;
    m_renderer.PushAffineTransform(stageCamera);
    // Draws `draw` as a target at `depth`: under its camera, faded as the
    // camera comes up to it, blurred off the focus plane.
    // A blur is not drawn under a node effect's shader (it would shade the
    // composite again); the target draws sharp there.
    bool blurAllowed = true;
    // The background keeps its edges off screen under a roll or at a depth.
    const auto atDepth = [&](const std::string_view name, const auto& draw) {
        const float depth = plainCamera ? 0.0f : DepthOf(name);
        const float radius = plainCamera || !blurAllowed ? 0.0f : DepthBlurRadius(depth);
        const bool blur = radius >= 0.75f;
        const bool cover = !plainCamera && name == "$bg";
        if (depth == 0.0f && !blur && !cover) {
            draw();
            return;
        }
        float opacity = 1.0f;
        const auto camera = depth == 0.0f && !cover ? stageCamera
                                                    : CameraTransform(depth, stageW, stageH, &opacity, cover);
        if (opacity <= 0.0f) return;
        m_renderer.PopTransform();
        m_renderer.PushAffineTransform(camera, {255, 255, 255, static_cast<std::uint8_t>(opacity * 255.0f)});
        const bool blurred = blur && m_renderer.BeginLayerBlur();
        draw();
        if (blurred) m_renderer.EndLayerBlur(radius);
        m_renderer.PopTransform();
        m_renderer.PushAffineTransform(stageCamera);
    };
    if (!m_prevBgPath.empty() && m_bgFade < 1.0f) {
        atDepth("$bg", [&] { DrawBackgroundImage(m_prevBgPath, m_prevBgPlacement, 255); });
    }
    if (!m_bgPath.empty()) atDepth("$bg", [&] {
        const auto alpha = static_cast<std::uint8_t>(std::clamp(m_bgFade, 0.0f, 1.0f) * 255.0f);
        // A new background settling in from slightly closer.
        const bool settling = autoCamera.backgroundZoom != 1.0f;
        if (settling)
            m_renderer.PushTransform({centreX, centreY},
                                     {autoCamera.backgroundZoom, autoCamera.backgroundZoom});
        DrawBackgroundImage(m_bgPath, m_bgPlacement, alpha,
                            m_bgAction.Active() ? &m_bgAction.pose : nullptr);
        if (settling) m_renderer.PopTransform();
    });
    if (m_scriptDraw) m_scriptDraw(false);

    enum class DrawableKind : std::uint8_t { Layer, Actor, Particle };
    struct Drawable {
        DrawableKind kind = DrawableKind::Layer;
        std::string name;
        const Layer* layer = nullptr;
        const Actor* actor = nullptr;
        const ParticleEmitterState* emitter = nullptr;
        NodeSortKey key;
        std::vector<std::string> effects;
        WorldNodeTransform world;
        Rect localBounds;
        Rect worldBounds;
    };

    const auto transformBounds = [](const WorldNodeTransform& transform,
                                    const Rect& rect) {
        const auto point = [&transform](const float x, const float y) {
            return Vec2{transform.a * x + transform.c * y + transform.tx,
                        transform.b * x + transform.d * y + transform.ty};
        };
        const std::array<Vec2, 4> points{
            point(rect.x, rect.y), point(rect.x + rect.w, rect.y),
            point(rect.x + rect.w, rect.y + rect.h),
            point(rect.x, rect.y + rect.h)};
        float left = points.front().x;
        float right = left;
        float top = points.front().y;
        float bottom = top;
        for (const auto& value : points) {
            left = std::min(left, value.x);
            right = std::max(right, value.x);
            top = std::min(top, value.y);
            bottom = std::max(bottom, value.y);
        }
        return Rect{left, top, right - left, bottom - top};
    };
    const auto mergeBounds = [](const Rect& left, const Rect& right) {
        if (left.w <= 0.0f || left.h <= 0.0f) return right;
        if (right.w <= 0.0f || right.h <= 0.0f) return left;
        const float x = std::min(left.x, right.x);
        const float y = std::min(left.y, right.y);
        const float farX = std::max(left.x + left.w, right.x + right.w);
        const float farY = std::max(left.y + left.h, right.y + right.h);
        return Rect{x, y, farX - x, farY - y};
    };

    const auto emitters = m_particles.Capture();
    std::vector<Drawable> drawables;
    drawables.reserve(m_layers.size() + m_actors.size() + emitters.size());
    for (const auto& [name, layer] : m_layers) {
        const graphics::TextureHandle texture = ReadyTexture(layer.imagePath);
        int textureWidth = 0;
        int textureHeight = 0;
        graphics::AssetCache::TextureSize(texture, textureWidth, textureHeight);
        if (!texture || textureWidth <= 0 || textureHeight <= 0) continue;
        Drawable drawable;
        drawable.kind = DrawableKind::Layer;
        drawable.name = name;
        drawable.layer = &layer;
        drawable.key = m_nodes.contains(name)
                           ? ResolveNodeSortKey(name)
                           : NodeSortKey{
                                 layer.z, {{layer.z, 0, name}}};
        drawable.effects = ResolveNodeEffectPath(name);
        drawable.localBounds =
            {0.0f, 0.0f, static_cast<float>(textureWidth),
             static_cast<float>(textureHeight)};
        const float pivotX = layer.anchored ? layer.anchorX : textureWidth * 0.5f;
        const float pivotY = layer.anchored ? layer.anchorY : textureHeight * 0.5f;
        drawable.world = ResolveNodeTransform(name, {pivotX, pivotY});
        if (layer.anchored) {
            // Zoom about the anchor: the node pivot only centres rotation,
            // so shift by the part of the anchor the scale moved.
            drawable.world.tx += (1.0f - layer.scale) * layer.anchorX;
            drawable.world.ty += (1.0f - layer.scaleY) * layer.anchorY;
        }
        if (layer.action.Active()) {
            // The action applies in image space, inside the layer's framing.
            const auto action = ActionTransform(layer.action.pose, pivotX, pivotY);
            const WorldNodeTransform world = drawable.world;
            drawable.world.a = world.a * action.a + world.c * action.b;
            drawable.world.b = world.b * action.a + world.d * action.b;
            drawable.world.c = world.a * action.c + world.c * action.d;
            drawable.world.d = world.b * action.c + world.d * action.d;
            drawable.world.tx = world.a * action.tx + world.c * action.ty + world.tx;
            drawable.world.ty = world.b * action.tx + world.d * action.ty + world.ty;
        }
        if (!drawable.world.visible || drawable.world.opacity <= 0.0f)
            continue;
        drawable.worldBounds =
            transformBounds(drawable.world, drawable.localBounds);
        drawables.push_back(std::move(drawable));
    }

    const auto actorImageBounds = [&](const std::string& name,
                                      const Actor& actor,
                                      const std::string& path) {
        Rect empty;
        float sourceWidth=0.0f,sourceHeight=0.0f;
        if(MissingPicture(path)){
            // A standing figure's frame: nine tenths of the stage high.
            sourceHeight=static_cast<float>(logicalH)*0.9f/std::max(0.01f,actor.scale);
            sourceWidth=sourceHeight*0.42f;
        }else if(const auto* portrait=ResolveLayeredPortrait(path)){
            sourceWidth=portrait->width;
            sourceHeight=portrait->height;
        }else{
            if(path.ends_with(".pxportrait"))return empty;
            const graphics::TextureHandle texture=m_assets.Texture(path);
            int textureWidth=0,textureHeight=0;
            graphics::AssetCache::TextureSize(texture,textureWidth,textureHeight);
            if(!texture||textureWidth<=0||textureHeight<=0)return empty;
            sourceWidth=static_cast<float>(textureWidth);
            sourceHeight=static_cast<float>(textureHeight);
        }
        const float effectScale = std::max(0.01f, actor.effectScale * actor.action.pose.scale);
        const float width = sourceWidth * actor.scale * effectScale;
        const float height = sourceHeight * actor.scale * effectScale;
        const Rect local{
            actor.x - width * actor.anchorX + actor.offsetX + actor.effectOffsetX + actor.action.pose.x,
            static_cast<float>(logicalH) - height + actor.offsetY +
                actor.effectOffsetY + actor.action.pose.y,
            width, height};
        const auto world = ResolveNodeTransform(
            name, {local.x + local.w * 0.5f,
                   local.y + local.h * 0.5f});
        if (!world.visible || world.opacity <= 0.0f) return empty;
        return transformBounds(world, local);
    };
    for (const auto& [name, actor] : m_actors) {
        Drawable drawable;
        drawable.kind = DrawableKind::Actor;
        drawable.name = name;
        drawable.actor = &actor;
        drawable.key = m_nodes.contains(name)
                           ? ResolveNodeSortKey(name)
                           : NodeSortKey{
                                 actor.slot, {{actor.slot, 0, name}}};
        drawable.effects = ResolveNodeEffectPath(name);
        drawable.worldBounds = actorImageBounds(name, actor, actor.imagePath);
        if (!actor.prevImagePath.empty()) {
            drawable.worldBounds = mergeBounds(
                drawable.worldBounds,
                actorImageBounds(name, actor, actor.prevImagePath));
        }
        if (drawable.worldBounds.w <= 0.0f ||
            drawable.worldBounds.h <= 0.0f)
            continue;
        drawables.push_back(std::move(drawable));
    }

    for (const auto& emitter : emitters) {
        Drawable drawable;
        drawable.kind = DrawableKind::Particle;
        drawable.name = emitter.name;
        drawable.emitter = &emitter;
        drawable.key = {emitter.spec.z,
                        {{emitter.spec.z, kNodeOrderLimit, emitter.name}}};
        drawables.push_back(std::move(drawable));
    }

    std::ranges::sort(drawables, [](const Drawable& left,
                                    const Drawable& right) {
        if (left.key.z != right.key.z) return left.key.z < right.key.z;
        if (left.key.path != right.key.path)
            return left.key.path < right.key.path;
        if (left.kind != right.kind) return left.kind < right.kind;
        return left.name < right.name;
    });

    std::unordered_map<std::string, Rect> effectBounds;
    for (const auto& drawable : drawables) {
        if (drawable.kind == DrawableKind::Particle) continue;
        for (const auto& effect : drawable.effects) {
            effectBounds[effect] = mergeBounds(effectBounds[effect],
                                               drawable.worldBounds);
        }
    }

    struct ActiveEffect {
        std::string name;
        const Node* node = nullptr;
        Rect viewport;
        bool composed = false;
        bool direct = false;
    };
    std::vector<ActiveEffect> activeEffects;
    const auto closeEffect = [&] {
        ActiveEffect effect = std::move(activeEffects.back());
        activeEffects.pop_back();
        if (effect.composed) {
            m_renderer.EndComposition(
                effect.node->effect, effect.node->effectProgress,
                static_cast<float>(effect.node->effectSeed),
                effect.node->effectParameters, effect.viewport);
        } else if (effect.direct) {
            m_renderer.EndNodeEffect();
        }
    };
    const auto alignEffects = [&](const std::vector<std::string>& path) {
        std::size_t common = 0;
        while (common < activeEffects.size() && common < path.size() &&
               activeEffects[common].name == path[common])
            ++common;
        while (activeEffects.size() > common) closeEffect();
        for (std::size_t index = common; index < path.size(); ++index) {
            const auto found = m_nodes.find(path[index]);
            if (found == m_nodes.end() || found->second.effect.empty()) continue;
            Rect viewport{0.0f, 0.0f, static_cast<float>(logicalW),
                          static_cast<float>(logicalH)};
            if (const auto bounds = effectBounds.find(path[index]);
                bounds != effectBounds.end() && bounds->second.w > 0.0f &&
                bounds->second.h > 0.0f)
                viewport = bounds->second;
            // Leaf effects retain the established shader contract: the
            // source texture and UVs are the leaf itself. Only groups capture
            // their descendants into one source texture before shading.
            const bool composed = found->second.kind == NodeKind::Group &&
                                  m_renderer.BeginComposition();
            const bool direct =
                !composed && m_renderer.BeginNodeEffect(
                                 found->second.effect,
                                 found->second.effectProgress,
                                 static_cast<float>(found->second.effectSeed),
                                 found->second.effectParameters, viewport);
            activeEffects.push_back(
                {path[index], &found->second, viewport, composed, direct});
        }
    };

    const auto drawActorImage = [&](const std::string& name,
                                     const std::string& path,
                                     const Actor& actor, const float alpha,
                                     const std::size_t firstLayer = 0,
                                     const std::size_t layerLimit =
                                         (std::numeric_limits<std::size_t>::max)()) {
        const bool missing=MissingPicture(path);
        const LayeredPortrait* portrait=missing?nullptr:ResolveLayeredPortrait(path);
        float sourceWidth=0.0f,sourceHeight=0.0f;
        if(missing){
            sourceHeight=static_cast<float>(logicalH)*0.9f/std::max(0.01f,actor.scale);
            sourceWidth=sourceHeight*0.42f;
        }else if(portrait){
            sourceWidth=portrait->width;
            sourceHeight=portrait->height;
        }else{
            if(path.ends_with(".pxportrait"))return;
            const graphics::TextureHandle texture=m_assets.Texture(path);
            int textureWidth=0,textureHeight=0;
            graphics::AssetCache::TextureSize(texture,textureWidth,textureHeight);
            if(!texture||textureWidth<=0||textureHeight<=0)return;
            sourceWidth=static_cast<float>(textureWidth);
            sourceHeight=static_cast<float>(textureHeight);
        }
        const float effectScale = std::max(0.01f, actor.effectScale * actor.action.pose.scale);
        const float spriteScale=actor.scale*effectScale;
        const float width=sourceWidth*spriteScale;
        const float height=sourceHeight*spriteScale;
        const Rect local{
            actor.x - width * actor.anchorX + actor.offsetX + actor.effectOffsetX + actor.action.pose.x,
            static_cast<float>(logicalH) - height + actor.offsetY +
                actor.effectOffsetY + actor.action.pose.y + actor.rise,
            width, height};
        const auto world = ResolveNodeTransform(
            name, {local.x + local.w * 0.5f,
                   local.y + local.h * 0.5f});
        if (!world.visible || world.opacity <= 0.0f) return;
        m_renderer.PushAffineTransform(
            {world.a, world.b, world.c, world.d, world.tx, world.ty});
        // Out of focus: a little dimmer and smaller, about the feet.
        const float focusScale = FocusScale(actor.focus);
        m_renderer.PushTransform({local.x + local.w * 0.5f, local.y + local.h},
                                 {focusScale, focusScale}, 0.0f, FocusModulate(actor.focus));
        // Action rotation pivots at the sprite's feet, like a swaying body.
        if (actor.rotation != 0.0f)
            m_renderer.PushTransform({local.x + local.w * 0.5f, local.y + local.h * 0.5f},
                                     {1.0f, 1.0f}, actor.rotation);
        m_renderer.PushTransform({local.x + local.w * 0.5f, local.y + local.h},
                                 {actor.flip ? -1.0f : 1.0f, actor.action.pose.scaleY},
                                 actor.action.pose.rotation);
        const float combinedAlpha=std::clamp(
            alpha*actor.effectAlpha*world.opacity,0.0f,255.0f);
        if(portrait){
            for(std::size_t index=firstLayer;
                index<portrait->layers.size() && index<layerLimit; ++index){
                const auto& layer=portrait->layers[index];
                const auto layerAlpha=static_cast<std::uint8_t>(std::clamp(
                    combinedAlpha*static_cast<float>(layer.opacity)/255.0f,
                    0.0f,255.0f));
                m_renderer.DrawImage(
                    layer.path,
                    {local.x+layer.x*spriteScale,
                     local.y+layer.y*spriteScale,
                     layer.width*spriteScale,
                     layer.height*spriteScale},
                    layerAlpha);
                // Blink and mouth frames cover the expression they belong
                // to; an outgoing expression keeps its own still face.
                if(path!=actor.imagePath)continue;
                const auto drawFrame=[&](const std::vector<sdk::PortraitFrame>& frames,
                                         const int frame){
                    if(frame<0||frames.empty())return;
                    const auto& image=frames[std::min<std::size_t>(
                        static_cast<std::size_t>(frame),frames.size()-1)];
                    m_renderer.DrawImage(image.path,
                        {local.x+image.x*spriteScale,local.y+image.y*spriteScale,
                         image.width*spriteScale,image.height*spriteScale},
                        layerAlpha);
                };
                drawFrame(layer.blink,BlinkFrame(actor.blinkTime,layer.blink.size()));
                drawFrame(layer.mouth,actor.mouthFrame);
            }
        }else if(missing){
            DrawMissingPicture(local,path,static_cast<std::uint8_t>(combinedAlpha));
        }else{
            m_renderer.DrawImage(path,local,
                static_cast<std::uint8_t>(combinedAlpha));
        }
        m_renderer.PopTransform();
        if (actor.rotation != 0.0f) m_renderer.PopTransform();
        m_renderer.PopTransform();
        m_renderer.PopTransform();
    };
    // The outgoing expression stays opaque under the incoming one until that
    // one is mostly in, so the character never turns see-through halfway
    // through a cross-fade; only what the new picture does not cover fades.
    const auto underAlpha = [](const Actor& actor) {
        return std::min(actor.targetAlpha, actor.prevAlpha * 3.0f);
    };

    for (const Drawable& drawable : drawables) {
        alignEffects(drawable.effects);
        blurAllowed = std::ranges::none_of(activeEffects, [](const ActiveEffect& effect) { return effect.direct; });
        atDepth(drawable.name, [&] {
            if (drawable.kind == DrawableKind::Layer) {
                m_renderer.PushAffineTransform(
                    {drawable.world.a, drawable.world.b, drawable.world.c,
                     drawable.world.d, drawable.world.tx, drawable.world.ty});
                m_renderer.DrawImage(
                    drawable.layer->imagePath, drawable.localBounds,
                    static_cast<std::uint8_t>(
                        std::clamp(drawable.world.opacity, 0.0f, 1.0f) *
                        255.0f));
                m_renderer.PopTransform();
            } else if (drawable.kind == DrawableKind::Actor) {
                if (!drawable.actor->prevImagePath.empty()) {
                    const auto* previous = ResolveLayeredPortrait(
                        drawable.actor->prevImagePath);
                    const auto* current = ResolveLayeredPortrait(
                        drawable.actor->imagePath);
                    if (previous && current &&
                        previous->width == current->width &&
                        previous->height == current->height &&
                        previous->layers.size() == current->layers.size()) {
                        // Preserve every unchanged layer, including overlays
                        // after a changed face layer. Only differing layers fade.
                        for (std::size_t index = 0; index < current->layers.size(); ++index) {
                            const auto& left = previous->layers[index];
                            const auto& right = current->layers[index];
                            const bool unchanged = left.path == right.path &&
                                left.x == right.x && left.y == right.y &&
                                left.width == right.width &&
                                left.height == right.height &&
                                left.opacity == right.opacity;
                            if (unchanged) {
                                drawActorImage(drawable.name, drawable.actor->imagePath,
                                               *drawable.actor, drawable.actor->targetAlpha,
                                               index, index + 1);
                            } else {
                                drawActorImage(drawable.name,
                                               drawable.actor->prevImagePath,
                                               *drawable.actor, underAlpha(*drawable.actor),
                                               index, index + 1);
                                drawActorImage(drawable.name, drawable.actor->imagePath,
                                               *drawable.actor, drawable.actor->alpha,
                                               index, index + 1);
                            }
                        }
                    } else if (previous && current &&
                               previous->width == current->width &&
                               previous->height == current->height) {
                        std::size_t sharedLayers = 0;
                        const auto limit = std::min(previous->layers.size(),
                                                    current->layers.size());
                        while (sharedLayers < limit) {
                            const auto& left = previous->layers[sharedLayers];
                            const auto& right = current->layers[sharedLayers];
                            if (left.path != right.path || left.x != right.x ||
                                left.y != right.y || left.width != right.width ||
                                left.height != right.height ||
                                left.opacity != right.opacity) break;
                            ++sharedLayers;
                        }
                        if (sharedLayers > 0) {
                            drawActorImage(drawable.name, drawable.actor->imagePath,
                                           *drawable.actor, drawable.actor->targetAlpha,
                                           0, sharedLayers);
                        }
                        drawActorImage(drawable.name,
                                       drawable.actor->prevImagePath,
                                       *drawable.actor, underAlpha(*drawable.actor),
                                       sharedLayers);
                        drawActorImage(drawable.name, drawable.actor->imagePath,
                                       *drawable.actor, drawable.actor->alpha,
                                       sharedLayers);
                    } else {
                        drawActorImage(drawable.name,
                                       drawable.actor->prevImagePath,
                                       *drawable.actor,
                                       underAlpha(*drawable.actor));
                        drawActorImage(drawable.name, drawable.actor->imagePath,
                                       *drawable.actor, drawable.actor->alpha);
                    }
                } else {
                    drawActorImage(drawable.name, drawable.actor->imagePath,
                                   *drawable.actor, drawable.actor->alpha);
                }
            } else {
                const auto particles = m_particles.Samples(
                    drawable.name, logicalW, logicalH);
                std::vector<graphics::SpriteBatchItem> batch;
                batch.reserve(particles.size());
                for (const auto& particle : particles) {
                    graphics::SpriteBatchItem item;
                    item.source = particle.source;
                    item.destination = {particle.position.x, particle.position.y,
                                        particle.extent.x, particle.extent.y};
                    item.color = particle.color;
                    item.rotation = particle.rotation;
                    item.sourceNormalized = !particle.texture.empty();
                    batch.push_back(item);
                }
                // A built-in preset draws the Player's own sprites; glows add light.
                if (!particles.empty() && particles.front().builtinFrame >= 0)
                    m_renderer.DrawSpriteBatch(m_renderer.BuiltinParticleAtlas(), batch,
                                               particles.front().additive ? graphics::RawBlendMode::Additive
                                                                          : graphics::RawBlendMode::Normal);
                else
                    m_renderer.DrawSpriteBatch(drawable.emitter->spec.texture, batch);
            }
        });
    }
    while (!activeEffects.empty()) closeEffect();
    if (m_motion && m_motion->ready) {
        animation::DrawMotionPose(
            m_renderer, m_motion->clip, m_motion->sampler,
            {0.0f, 0.0f, static_cast<float>(logicalW),
             static_cast<float>(logicalH)});
    }
    if (m_scriptDraw) m_scriptDraw(true);
    m_renderer.PopTransform();
    // Camera and shake belong to the Stage layer. Dialogue/UI is rendered by
    // the host after this call and must remain stable.
    m_renderer.ResetCamera();
    RenderScreenEffects();
    RenderCredits();
    if (compositing) {
        const auto effect = [this](const char* name) {
            const auto found = m_screenEffects.find(name);
            return found == m_screenEffects.end() ? 0.0f : found->second;
        };
        graphics::StagePostEffects effects;
        effects.blur = effect("blur");
        effects.vignette = effect("vignette");
        // [tone] gray, sepia and memory desaturate here, beside its tint.
        const ToneLook tone = CurrentToneLook();
        effects.colorGrade = std::max(effect("color-grade"), tone.sepia);
        effects.grayscale = std::max(effect("grayscale"), tone.gray);
        effects.randomSeed = static_cast<float>(m_customEffectSeed);
        effects.customEffect = m_customEffect;
        effects.customProgress = m_customEffectProgress;
        effects.customParameters = m_customEffectParameters;
        m_renderer.EndStageLayer(effects);
    }
}

void Stage::StartCredits(CreditsRoll roll) {
    for (const auto& item : roll.items)
        if (!item.image.empty())
            m_assets.PreloadTexture(item.image, graphics::AssetPreloadPriority::High);
    roll.durationMs = std::max(1, roll.durationMs);
    roll.size = std::clamp(roll.size, 1, 400);
    m_credits = CreditsState{std::move(roll), 0.0f};
}

void Stage::RenderCredits() {
    if (!m_credits) return;
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    const CreditsRoll& roll = m_credits->roll;
    std::string font = roll.font;
    if (font.empty() && !m_assets.FontFallbackChain().empty())
        font = m_assets.FontFallbackChain().front();
    struct Placed {
        const CreditsItem* item = nullptr;
        int size = 0;
        float width = 0.0f;
        float height = 0.0f;
        graphics::TextureHandle texture{};
    };
    // Lay the roll out every frame: an image may finish loading mid-roll.
    std::vector<Placed> placed;
    placed.reserve(roll.items.size());
    float total = 0.0f;
    for (const auto& item : roll.items) {
        Placed entry{.item = &item, .size = item.heading ? roll.size * 3 / 2 : roll.size};
        if (!item.image.empty()) {
            entry.texture = ReadyTexture(item.image);
            int imageWidth = 0, imageHeight = 0;
            if (entry.texture) graphics::AssetCache::TextureSize(entry.texture, imageWidth, imageHeight);
            const float fit = imageWidth > 0
                ? std::min(1.0f, static_cast<float>(width) * 0.9f / static_cast<float>(imageWidth)) : 1.0f;
            entry.width = static_cast<float>(imageWidth) * fit;
            entry.height = static_cast<float>(imageHeight) * fit + static_cast<float>(roll.size) * 0.5f;
        } else if (item.text.empty() || font.empty()) {
            entry.height = static_cast<float>(entry.size);
        } else {
            const Vec2 measured = m_renderer.MeasureText(item.text, font, entry.size);
            entry.width = measured.x;
            entry.height = std::max(measured.y, static_cast<float>(entry.size)) * 1.35f;
        }
        total += entry.height;
        placed.push_back(entry);
    }
    const float progress = std::clamp(m_credits->elapsedMs / static_cast<float>(roll.durationMs), 0.0f, 1.0f);
    float y = static_cast<float>(height) - progress * (static_cast<float>(height) + total);
    for (const auto& entry : placed) {
        if (y + entry.height >= 0.0f && y <= static_cast<float>(height)) {
            const float x = (static_cast<float>(width) - entry.width) * 0.5f;
            if (entry.texture)
                m_renderer.DrawTexture(entry.texture, Rect{x, y, entry.width,
                    entry.height - static_cast<float>(roll.size) * 0.5f});
            else if (!entry.item->text.empty() && !font.empty())
                m_renderer.DrawText(entry.item->text, x, y, font, entry.size, roll.color, roll.color.a);
        }
        y += entry.height;
    }
}

void Stage::RenderScreenEffects() {
    // Tone, mask, letterbox, curtain and captions, under a flash.
    RenderDressing();
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    if (m_flash.total > 0.0f) {
        // Triangle wave: 0 -> peak over one half, peak -> 0 over the next.
        const float phase = std::fmod(m_flash.elapsed, m_flash.halfSeconds * 2.0f) / m_flash.halfSeconds;
        const float level = phase < 1.0f ? phase : 2.0f - phase;
        Color wash = m_flash.color;
        wash.a = static_cast<std::uint8_t>(std::clamp(level * m_flash.peak, 0.0f, 1.0f) * 255.0f);
        if (wash.a > 0)
            m_renderer.DrawRect({0, 0, static_cast<float>(width), static_cast<float>(height)}, wash);
    }
    const auto effect = [this](const char* name) {
        const auto found = m_screenEffects.find(name);
        return found == m_screenEffects.end() ? 0.0f : found->second;
    };
    const float fade = effect("fade"), flash = effect("flash");
    if (fade > 0)
        m_renderer.DrawRect({0, 0, static_cast<float>(width), static_cast<float>(height)},
                            {0, 0, 0, static_cast<std::uint8_t>(fade * 255)});
    if (flash > 0)
        m_renderer.DrawRect({0, 0, static_cast<float>(width), static_cast<float>(height)},
                            {255, 255, 255, static_cast<std::uint8_t>(flash * 230)});
}

}  // namespace px::vn
