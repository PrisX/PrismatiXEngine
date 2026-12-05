#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Support/Logger.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>

namespace px::vn {

using namespace stage_detail;

namespace {
// Resamples like DisplayMode::Fill: cover the stage and crop the overflow
// equally, so the dissolving image matches the background it replaces.
SDL_Surface* CoverStage(SDL_Surface* source, const int width, const int height) {
    if (source->w == width && source->h == height) return source;
    const float scale = std::max(static_cast<float>(width) / static_cast<float>(source->w),
                                 static_cast<float>(height) / static_cast<float>(source->h));
    const int cropW = std::clamp(static_cast<int>(std::lround(width / scale)), 1, source->w);
    const int cropH = std::clamp(static_cast<int>(std::lround(height / scale)), 1, source->h);
    const SDL_Rect crop{(source->w - cropW) / 2, (source->h - cropH) / 2, cropW, cropH};
    SDL_Surface* result = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!result) return nullptr;
    (void)SDL_SetSurfaceBlendMode(source, SDL_BLENDMODE_NONE);
    if (!SDL_BlitSurfaceScaled(source, &crop, result, nullptr, SDL_SCALEMODE_LINEAR)) {
        SDL_DestroySurface(result);
        return nullptr;
    }
    return result;
}
}  // namespace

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
    EndRuleTransition();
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

Stage::RulePreparation Stage::PrepareRuleTransition(
    const std::function<SDL_Surface*(const std::string&)>& decode,
    const std::string& oldPath, const std::string& rulePath, const int width,
    const int height, std::shared_ptr<const RuleMask> mask) {
    RulePreparation result;
    const auto fail = [&result](std::string message, const std::string& path) {
        result.error = std::move(message);
        result.errorPath = path;
        return std::move(result);
    };
    if (!mask) {
        SDL_Surface* rule = decode(rulePath);
        if (!rule) return fail("Rule transition mask could not be decoded", rulePath);
        SDL_Surface* scaled = rule->w == width && rule->h == height
            ? rule : SDL_ScaleSurface(rule, width, height, SDL_SCALEMODE_LINEAR);
        if (scaled != rule) SDL_DestroySurface(rule);
        if (!scaled) return fail("Rule transition mask could not be resampled", rulePath);
        auto built = std::make_shared<RuleMask>();
        built->w = width;
        built->h = height;
        built->values.resize(static_cast<std::size_t>(width) * height);
        built->rowMin.assign(static_cast<std::size_t>(height), 255);
        built->rowMax.assign(static_cast<std::size_t>(height), 0);
        const auto* pixels = static_cast<const std::uint8_t*>(scaled->pixels);
        for (int row = 0; row < height; ++row) {
            const std::uint8_t* line = pixels + static_cast<std::size_t>(row) * scaled->pitch;
            std::uint8_t* out = built->values.data() + static_cast<std::size_t>(row) * width;
            std::uint8_t low = 255, high = 0;
            for (int col = 0; col < width; ++col) {
                const std::uint8_t value = line[col * 4];  // R channel
                out[col] = value;
                low = std::min(low, value);
                high = std::max(high, value);
            }
            built->rowMin[static_cast<std::size_t>(row)] = low;
            built->rowMax[static_cast<std::size_t>(row)] = high;
        }
        SDL_DestroySurface(scaled);
        mask = std::move(built);
    }
    result.mask = std::move(mask);

    SDL_Surface* old = decode(oldPath);
    if (!old) return fail("Outgoing background could not be decoded", oldPath);
    SDL_Surface* covered = CoverStage(old, width, height);
    if (covered != old) SDL_DestroySurface(old);
    if (!covered) return fail("Outgoing background could not be resampled", oldPath);
    result.oldPixels.resize(static_cast<std::size_t>(width) * height * 4u);
    const auto* oldPx = static_cast<const std::uint8_t*>(covered->pixels);
    for (int row = 0; row < height; ++row) {
        std::memcpy(result.oldPixels.data() + static_cast<std::size_t>(row) * width * 4,
                    oldPx + static_cast<std::size_t>(row) * covered->pitch,
                    static_cast<std::size_t>(width) * 4);
    }
    SDL_DestroySurface(covered);
    return result;
}

void Stage::SetBackgroundRule(const std::string& newBgPath, const std::string& rulePath,
                              int durationMs, int vague) {
    EndRuleTransition();
    if (newBgPath == m_bgPath) {
        return;
    }
    m_bgAction = {};
    if (m_fastForward) {
        SetBackground(newBgPath, false);
        return;
    }
    const std::string oldBackgroundPath = m_bgPath;
    int w = 0, h = 0;
    m_renderer.GetLogicalSize(w, h);
    if (oldBackgroundPath.empty() || w <= 0 || h <= 0 ||
        !m_assets.ResourceExists(oldBackgroundPath) || !m_assets.ResourceExists(rulePath)) {
        SetBackground(newBgPath, true, durationMs);
        return;
    }

    if (m_renderer.SupportsRuleMask()) {
        RuleState& gpu = m_ruleState;
        gpu.active = true;
        gpu.gpu = true;
        gpu.ready = false;
        gpu.w = w;
        gpu.h = h;
        gpu.oldBackgroundPath = oldBackgroundPath;
        gpu.newBackgroundPath = newBgPath;
        gpu.rulePath = rulePath;
        gpu.progress = 0.0f;
        gpu.duration = std::max(0.05f, static_cast<float>(durationMs) / 1000.0f);
        gpu.vague = std::max(1, vague);
        m_prevBgPath = oldBackgroundPath;
        m_bgPath = newBgPath;
        m_bgFade = 0.0f;
        m_bgInstant = false;
        m_bgWait = 0.0f;
        (void)BackgroundSettled(newBgPath);
        // Rule images are small and normally prefetched by lookahead; load a
        // missing one now so the dissolve can start with the next frame.
        (void)TextureResidentOrLoad(rulePath);
        return;
    }
    // Decoding two full-screen images used to stall the frame that started
    // the transition. Prepare them on a worker and keep drawing the old
    // background until the dissolve can begin.
    const std::string maskKey = rulePath + "@" + std::to_string(w) + "x" + std::to_string(h);
    std::shared_ptr<const RuleMask> cachedMask;
    for (auto it = m_ruleMasks.begin(); it != m_ruleMasks.end(); ++it) {
        if (it->first != maskKey) continue;
        cachedMask = it->second;
        std::rotate(m_ruleMasks.begin(), it, it + 1);
        break;
    }
    RuleState& rs = m_ruleState;
    try {
        rs.preparing = jobs::JobSystem::Shared().Submit(
            [decode = m_assets.SurfaceDecoder(), oldBackgroundPath, rulePath, w, h,
             cachedMask]() {
                return PrepareRuleTransition(decode, oldBackgroundPath, rulePath, w, h,
                                             cachedMask);
            });
    } catch (const std::exception&) {
        rs = RuleState{};
        SetBackground(newBgPath, true);
        return;
    }
    rs.active = true;
    rs.ready = false;
    rs.w = w;
    rs.h = h;
    rs.oldBackgroundPath = oldBackgroundPath;
    rs.newBackgroundPath = newBgPath;
    rs.rulePath = rulePath;
    rs.progress = 0.0f;
    rs.duration = std::max(0.05f, static_cast<float>(durationMs) / 1000.0f);
    rs.vague = std::max(1, vague);

    // Until preparation finishes, the old background stays fully drawn above
    // the (not yet visible) new one.
    m_prevBgPath = oldBackgroundPath;
    m_bgPath = newBgPath;
    m_bgFade = 0.0f;
    m_bgInstant = false;
    m_bgWait = 0.0f;
    (void)BackgroundSettled(newBgPath);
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
    if ((m_bgFade < 1.0f && !m_bgInstant) || m_ruleState.active) return true;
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

bool Stage::TextureResidentOrLoad(const std::string& path) {
    if (m_assets.HasResidentTexture(path)) return true;
    if (m_assets.TexturePending(path)) return false;
    return static_cast<bool>(m_assets.Texture(path)) || m_assets.TextureSettled(path);
}

void Stage::FinishRulePreparation(const bool wait) {
    RuleState& rs = m_ruleState;
    if (rs.active && rs.gpu && !rs.ready) {
        if (!TextureResidentOrLoad(rs.oldBackgroundPath) || !TextureResidentOrLoad(rs.rulePath))
            return;
        if (!m_assets.HasResidentTexture(rs.oldBackgroundPath) ||
            !m_assets.HasResidentTexture(rs.rulePath)) {
            PX_LOG_WARN("Stage: rule transition image unavailable '{}'; using a crossfade",
                        rs.rulePath);
            const float progress = rs.progress;
            rs = RuleState{};
            m_bgFade = std::clamp(progress, 0.0f, 1.0f);
            return;
        }
        rs.ready = true;
        m_prevBgPath.clear();
        m_bgFade = 1.0f;
        return;
    }
    if (!rs.active || rs.ready || !rs.preparing.valid() ||
        (!wait && rs.preparing.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
        return;
    RulePreparation prepared;
    try {
        prepared = rs.preparing.get();
    } catch (const std::exception& error) {
        prepared.error = error.what();
    }
    if (prepared.mask) {
        const std::string key = rs.rulePath + "@" + std::to_string(rs.w) + "x" +
                                std::to_string(rs.h);
        std::erase_if(m_ruleMasks, [&key](const auto& entry) { return entry.first == key; });
        m_ruleMasks.insert(m_ruleMasks.begin(), {key, prepared.mask});
        constexpr std::size_t kRuleMaskCacheEntries = 6;
        if (m_ruleMasks.size() > kRuleMaskCacheEntries) m_ruleMasks.resize(kRuleMaskCacheEntries);
    }
    if (prepared.error.empty()) {
        rs.texture = graphics::TextureResource::CreateStreaming(
            graphics::TextureBackend::SdlRenderer, m_renderer.Handle(),
            graphics::StreamingTextureFormat::Rgba32, rs.w, rs.h);
        if (!rs.texture) prepared.error = "Rule transition texture could not be created";
    }
    if (!prepared.error.empty()) {
        PX_LOG_WARN("Stage: {} '{}'; using a crossfade", prepared.error,
                    prepared.errorPath.empty() ? rs.rulePath : prepared.errorPath);
        const float progress = rs.progress;
        rs = RuleState{};
        // m_prevBgPath/m_bgPath already describe a crossfade from the old
        // background; continue from the equivalent point.
        m_bgFade = std::clamp(progress, 0.0f, 1.0f);
        return;
    }
    (void)rs.texture.SetAlphaBlend();
    (void)rs.texture.SetLinearSampling();
    rs.oldPixels = std::move(prepared.oldPixels);
    rs.mask = std::move(prepared.mask);
    rs.uploaded = false;
    rs.ready = true;
    // The new background draws underneath; the old one dissolves out on top.
    m_prevBgPath.clear();
    m_bgFade = 1.0f;
}

void Stage::EndRuleTransition() {
    if (m_ruleState.gpu) m_renderer.ReleaseRuleMask();
    // A preparation that has not started is cancelled. One already
    // decoding is retired instead of blocking this frame until it ends.
    if (m_ruleState.preparing.valid() && !m_ruleState.preparing.Cancel() &&
        !m_ruleState.preparing.Ready())
        m_retiredRulePreparations.push_back(std::move(m_ruleState.preparing));
    m_ruleState = RuleState{};
}

void Stage::RenderRuleOverlay(const bool compositing) {
    RuleState& rs = m_ruleState;
    if (rs.active && rs.ready && rs.gpu) {
        const float vague = static_cast<float>(rs.vague) / 255.0f;
        if (compositing &&
            m_renderer.BeginRuleMask(rs.rulePath, rs.progress * (1.0f + vague), vague)) {
            m_renderer.DrawImageAuto(rs.oldBackgroundPath, graphics::DisplayMode::Fill, 255);
            m_renderer.EndRuleMask();
        } else {
            m_renderer.DrawImageAuto(rs.oldBackgroundPath, graphics::DisplayMode::Fill,
                static_cast<std::uint8_t>(std::clamp(1.0f - rs.progress, 0.0f, 1.0f) * 255.0f));
        }
        return;
    }
    if (!rs.active || !rs.ready || !rs.texture || !rs.mask) {
        return;
    }
    // Per-pixel alpha for the outgoing background: pixels whose rule value is
    // below the sweeping threshold fade out over a band `vague` wide. Alpha
    // depends only on the 8-bit rule value, so build it once per frame and
    // rewrite and upload only rows holding a value whose alpha changed.
    const float p = rs.progress * (255.0f + static_cast<float>(rs.vague));
    const float invVague = 255.0f / static_cast<float>(rs.vague);
    std::array<std::uint8_t, 256> alpha{};
    int changedLow = 256;
    int changedHigh = -1;
    for (int value = 0; value < 256; ++value) {
        const float a = (static_cast<float>(value) + static_cast<float>(rs.vague) - p) *
                        invVague;
        alpha[static_cast<std::size_t>(value)] =
            static_cast<std::uint8_t>(std::clamp(a, 0.0f, 255.0f));
        if (!rs.uploaded ||
            alpha[static_cast<std::size_t>(value)] != rs.alphaByRule[static_cast<std::size_t>(value)]) {
            changedLow = std::min(changedLow, value);
            changedHigh = std::max(changedHigh, value);
        }
    }
    if (changedHigh >= 0) {
        const RuleMask& mask = *rs.mask;
        const std::size_t width = static_cast<std::size_t>(rs.w);
        int firstRow = -1;
        int lastRow = -1;
        for (int row = 0; row < rs.h; ++row) {
            const auto index = static_cast<std::size_t>(row);
            if (rs.uploaded && (mask.rowMax[index] < changedLow || mask.rowMin[index] > changedHigh))
                continue;
            const std::uint8_t* values = mask.values.data() + index * width;
            std::uint8_t* pixels = rs.oldPixels.data() + index * width * 4u;
            for (std::size_t col = 0; col < width; ++col)
                pixels[col * 4u + 3u] = alpha[values[col]];
            if (firstRow < 0) firstRow = row;
            lastRow = row;
        }
        if (firstRow >= 0) {
            (void)rs.texture.UpdateRows(
                rs.oldPixels.data() + static_cast<std::size_t>(firstRow) * width * 4u,
                width * 4u, firstRow, lastRow - firstRow + 1);
        }
        rs.alphaByRule = alpha;
        rs.uploaded = true;
    }
    m_renderer.DrawTexture(rs.texture.Handle(),
                           Rect{0.0f, 0.0f, static_cast<float>(rs.w),
                                static_cast<float>(rs.h)});
}

}  // namespace px::vn
