#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace px::vn {

using namespace stage_detail;

bool Stage::BackgroundSettled(const std::string& path) {
    // A stand-in has nothing to decode.
    if (path.empty() || path.starts_with("PrismatiX-missing/") || m_assets.TextureSettled(path)) return true;
    m_assets.PreloadTexture(path, graphics::AssetPreloadPriority::Critical);
    return m_assets.TextureSettled(path);
}

void Stage::SetBackground(const std::string& path, bool transition,
                          const int fadeMs) {
    if (path == m_bgPath) {
        return;
    }
    m_prevBgPath = m_bgPath;
    m_bgPath = path;
    m_prevBgPlacement = m_bgPlacement;
    m_bgPlacement.reset();
    m_bgAction = {};
    std::erase_if(m_tweens, [](const Tween& tween) { return tween.name == "$bg"; });
    m_bgFadeSpeed = fadeMs > 0 ? 1000.0f / static_cast<float>(fadeMs) : kBgFadeSpeed;
    m_bgWait = 0.0f;
    // An instant change still waits for the decode behind the old image
    // rather than flashing an empty frame; Update completes it at once. The
    // first background on an empty Stage fades in from it like any other
    // change; transition=false still shows it at once.
    m_bgInstant = !transition;
    m_bgFade = 0.0f;
    // A new scene: its background settles in (automatic direction), and
    // whoever comes on next makes a first entrance again.
    m_appearedInScene.clear();
    for (const auto& [name, actor] : m_actors)
        if (!actor.exiting) m_appearedInScene.push_back(name);
    if (transition) SettleBackgroundIn();
    else m_bgSettling = false;
    if (m_prevBgPath.empty() && !m_bgInstant) (void)BackgroundSettled(path);
    if (!m_prevBgPath.empty() && !BackgroundSettled(path) && m_bgInstant) return;
    if (m_bgInstant) {
        m_bgFade = 1.0f;
        m_prevBgPath.clear();
        m_prevBgPlacement.reset();
        m_bgInstant = false;
    }
}

void Stage::PlaceBackground(std::optional<Placement> placement,
                            std::optional<Placement> from, const int durationMs,
                            std::string ease) {
    std::erase_if(m_tweens, [](const Tween& tween) { return tween.name == "$bg"; });
    if (!placement) {
        m_bgPlacement.reset();
        return;
    }
    const std::optional<Placement> start = from ? from : m_bgPlacement;
    m_bgPlacement = placement;
    if (durationMs <= 0 || m_fastForward || !start) return;
    // The eased values are position and zoom; anchor and rotation are taken
    // from the target at once.
    m_bgPlacement->x = start->x;
    m_bgPlacement->y = start->y;
    m_bgPlacement->zoom = start->zoom;
    Tween tween;
    tween.name = "$bg";
    tween.spec.hasX = tween.spec.hasY = tween.spec.hasScale = true;
    tween.spec.x = placement->x;
    tween.spec.y = placement->y;
    tween.spec.scale = placement->zoom;
    tween.spec.durationMs = durationMs;
    tween.spec.ease = std::move(ease);
    tween.fromX = start->x;
    tween.fromY = start->y;
    tween.fromScale = start->zoom;
    tween.duration = static_cast<float>(durationMs) / 1000.0f;
    m_tweens.push_back(std::move(tween));
}

namespace {
constexpr std::string_view kMissingPicturePrefix = "PrismatiX-missing/";
}  // namespace

bool Stage::MissingPicture(const std::string& path) const {
    if (path.starts_with(kMissingPicturePrefix)) return true;
    return m_missingPlaceholders && !path.empty() && !path.ends_with(".pxportrait") &&
           !m_assets.ResourceExists(path);
}

// Neutral grey with a thin frame, a diagonal, and the picture's name: plainly
// a stand-in, never mistaken for art.
void Stage::DrawMissingPicture(const Rect& area, const std::string& path, const std::uint8_t alpha) {
    const auto scaled = [alpha](const Color color) {
        return Color{color.r, color.g, color.b, static_cast<std::uint8_t>(color.a * alpha / 255)};
    };
    m_renderer.DrawRect(area, scaled({58, 61, 68, 235}));
    const float edge = std::max(2.0f, std::min(area.w, area.h) * 0.006f);
    const Color line = scaled({150, 156, 168, 255});
    m_renderer.DrawRect({area.x, area.y, area.w, edge}, line);
    m_renderer.DrawRect({area.x, area.y + area.h - edge, area.w, edge}, line);
    m_renderer.DrawRect({area.x, area.y, edge, area.h}, line);
    m_renderer.DrawRect({area.x + area.w - edge, area.y, edge, area.h}, line);
    const float steps = std::max(area.w, area.h) / 6.0f;
    for (float step = 0; step < steps; step += 1.0f) {
        const float t = step / steps;
        m_renderer.DrawRect({area.x + area.w * t - 1.0f, area.y + area.h * t - 1.0f, 3.0f, 3.0f},
                            scaled({120, 125, 136, 150}));
    }
    if (m_placeholderFont.empty()) return;
    std::string name = path.starts_with(kMissingPicturePrefix) ? path.substr(kMissingPicturePrefix.size()) : path;
    const int size = std::clamp(static_cast<int>(std::min(area.w, area.h) * 0.07f), 14, 40);
    const Rect band{area.x + edge * 4, area.y + area.h * 0.42f, area.w - edge * 8, area.h * 0.16f};
    m_renderer.DrawRect(band, scaled({30, 32, 36, 220}));
    m_renderer.DrawTextInRect(name, band, m_placeholderFont, size, scaled({240, 240, 244, 255}),
                              graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center, true);
}

void Stage::DrawBackgroundImage(const std::string& path,
                                const std::optional<Placement>& placement,
                                const std::uint8_t alpha, const ActorPose* action) {
    if (MissingPicture(path)) {
        // A stand-in covers the stage where the background would.
        int width = 0, height = 0;
        m_renderer.GetLogicalSize(width, height);
        DrawMissingPicture({0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)}, path, alpha);
        return;
    }
    if (!placement) {
        // A fitted background covers the stage, so its action turns about
        // the stage centre.
        if (action) {
            int width = 0;
            int height = 0;
            m_renderer.GetLogicalSize(width, height);
            m_renderer.PushAffineTransform(
                ActionTransform(*action, width * 0.5f, height * 0.5f));
        }
        m_renderer.DrawImageAuto(path, graphics::DisplayMode::Fill, alpha);
        if (action) m_renderer.PopTransform();
        return;
    }
    const graphics::TextureHandle texture = ReadyTexture(path);
    int width = 0;
    int height = 0;
    graphics::AssetCache::TextureSize(texture, width, height);
    if (!texture || width <= 0 || height <= 0) return;
    const float pivotX = placement->anchored ? placement->anchorX : width * 0.5f;
    const float pivotY = placement->anchored ? placement->anchorY : height * 0.5f;
    const float radians = placement->rotation * 0.017453292519943295f;
    const float a = std::cos(radians) * placement->zoom;
    const float b = std::sin(radians) * placement->zoom;
    const float c = -b;
    const float d = a;
    m_renderer.PushAffineTransform(
        {a, b, c, d, placement->x + pivotX - (a * pivotX + c * pivotY),
         placement->y + pivotY - (b * pivotX + d * pivotY)});
    if (action) m_renderer.PushAffineTransform(ActionTransform(*action, pivotX, pivotY));
    m_renderer.DrawImage(path, Rect{0.0f, 0.0f, static_cast<float>(width),
                                    static_cast<float>(height)}, alpha);
    if (action) m_renderer.PopTransform();
    m_renderer.PopTransform();
}

bool Stage::IncomingImagesSettled() {
    const auto settled = [this](const std::string& path) {
        if (path.empty() || path.starts_with("PrismatiX-missing/") || m_assets.TextureSettled(path)) return true;
        m_assets.PreloadTexture(path, graphics::AssetPreloadPriority::Critical);
        return m_assets.TextureSettled(path);
    };
    bool ready = BackgroundSettled(m_bgPath);
    for (auto& [name, actor] : m_actors) {
        if (actor.exiting || actor.imagePath.empty()) continue;
        if (!actor.imagePath.ends_with(".pxportrait")) {
            ready = settled(actor.imagePath) && ready;
            continue;
        }
        if (const auto* portrait = ResolveLayeredPortrait(actor.imagePath))
            for (const auto& layer : portrait->layers) ready = settled(layer.path) && ready;
    }
    for (auto& [name, layer] : m_layers) ready = settled(layer.imagePath) && ready;
    return ready;
}

bool Stage::Animating() const {
    if (m_bgFade < 1.0f && !m_bgInstant) return true;
    return std::ranges::any_of(m_actors, [](const auto& entry) {
        const Actor& actor = entry.second;
        return actor.moveDuration > 0.0f || actor.alpha != actor.targetAlpha || actor.prevAlpha > 0.0f;
    });
}

graphics::TextureHandle Stage::ReadyTexture(const std::string& path) {
    if (path.starts_with("PrismatiX-missing/")) return {};
    if (!m_fastForward || m_assets.TextureSettled(path)) return m_assets.Texture(path);
    m_assets.PreloadTexture(path, graphics::AssetPreloadPriority::High);
    return {};
}

}  // namespace px::vn
