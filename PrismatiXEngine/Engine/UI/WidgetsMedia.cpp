// The image and video widgets: TextureRect, MotionRect, SpriteText,
// NinePatchRect and VideoRect.
#include "Engine/UI/Widgets.h"
#include "Engine/UI/WidgetsInternal.h"
#include "Engine/Animation/MotionRenderer.h"
#include "Engine/Text/Typography.h"

#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Platform/Input.h"
#include "Engine/UI/Theme.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_scancode.h>

namespace px::ui {

void TextureRect::SetOpacity(float value) {
    m_opacity = std::clamp(value, 0.0f, 1.0f);
}
Status TextureRect::SetPath(std::string value) {
    std::optional<sdk::LayeredPortrait> portrait;
    if (value.ends_with(".pxportrait") && m_loader) {
        const auto text = m_loader(value);
        if (!text) {
            diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                .code = "PXUIPORTRAIT1001", .category = "UI.Portrait",
                .message = "Portrait descriptor is missing: " + value};
            diagnostic.source.path = value;
            return Status::Fail(std::move(diagnostic));
        }
        portrait = sdk::ParseLayeredPortrait(*text);
        if (!portrait) {
            diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                .code = "PXUIPORTRAIT1002", .category = "UI.Portrait",
                .message = "Portrait descriptor is invalid: " + value};
            diagnostic.source.path = value;
            return Status::Fail(std::move(diagnostic));
        }
    }
    m_path = std::move(value);
    m_portrait = std::move(portrait);
    if (m_portrait) m_displayPortraitPath.clear();
    if (m_path.empty()) {
        m_displayPath.clear();
        m_displayPortrait.reset();
        m_displayPortraitPath.clear();
    }
    return Status::Ok();
}
Status TextureRect::SetTexture(ResourceRefValue value) {
    if (const auto status = SetPath(value.lastKnownPath); !status) return status;
    m_texture = std::move(value);
    return Status::Ok();
}
Status TextureRect::SetSourceLoader(SourceLoader loader) {
    if (!loader && m_path.ends_with(".pxportrait")) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
            .code = "PXUIPORTRAIT1003", .category = "UI.Portrait",
            .message = "TextureRect requires a portrait source loader"};
        diagnostic.source.path = m_path;
        return Status::Fail(std::move(diagnostic));
    }
    auto previous = std::move(m_loader);
    m_loader = std::move(loader);
    const auto status = SetPath(m_path);
    if (!status) m_loader = std::move(previous);
    return status;
}
void TextureRect::CollectImageDependencies(std::vector<std::string>& paths) const {
    if (m_portrait) {
        for (const auto& layer : m_portrait->layers) paths.push_back(layer.path);
    } else if (!m_path.empty() && !m_path.ends_with(".pxportrait")) {
        paths.push_back(m_path);
    }
}
void TextureRect::DrawSelf(graphics::Renderer2D& renderer, const Theme&) {
    if (m_portrait) {
        bool ready = true;
        for (const auto& layer : m_portrait->layers) {
            renderer.PreloadImage(layer.path);
            ready = renderer.ImageReady(layer.path) && ready;
        }
        if (ready && m_displayPortraitPath != m_path) {
            m_displayPortrait = *m_portrait;
            m_displayPortraitPath = m_path;
            m_displayPath.clear();
        }
    } else if (!m_path.empty() && !m_path.ends_with(".pxportrait")) {
        renderer.PreloadImage(m_path);
        if (renderer.ImageReady(m_path)) {
            m_displayPath = m_path;
            m_displayPortrait.reset();
            m_displayPortraitPath.clear();
        }
    }
    if (m_displayPortrait) {
        const auto& portrait = *m_displayPortrait;
        const Rect bounds = LayoutRect();
        if (bounds.w <= 0 || bounds.h <= 0) return;
        float scaleX = bounds.w / portrait.width;
        float scaleY = bounds.h / portrait.height;
        if (m_scaleMode == TextureScaleMode::Fit) scaleX = scaleY = std::min(scaleX, scaleY);
        else if (m_scaleMode == TextureScaleMode::Fill) scaleX = scaleY = std::max(scaleX, scaleY);
        else if (m_scaleMode == TextureScaleMode::Original) scaleX = scaleY = 1.0f;
        const float width = portrait.width * scaleX;
        const float height = portrait.height * scaleY;
        float x = bounds.x, y = bounds.y;
        if (m_horizontalAlignment == HorizontalTextAlignment::Center) x += (bounds.w - width) * 0.5f;
        else if (m_horizontalAlignment == HorizontalTextAlignment::Right) x += bounds.w - width;
        if (m_verticalAlignment == VerticalTextAlignment::Center) y += (bounds.h - height) * 0.5f;
        else if (m_verticalAlignment == VerticalTextAlignment::Bottom) y += bounds.h - height;
        renderer.PushClip(bounds);
        for (const auto& layer : portrait.layers) {
            renderer.DrawImage(layer.path,
                {x + layer.x * scaleX, y + layer.y * scaleY,
                 layer.width * scaleX, layer.height * scaleY},
                static_cast<std::uint8_t>(m_opacity * layer.opacity));
        }
        renderer.PopClip();
    } else if (!m_displayPath.empty() && renderer.ImageReady(m_displayPath)) {
        if (m_region.w > 0 && m_region.h > 0) {
            // An atlas cell is placed like a whole image of the cell's size.
            const Rect bounds = LayoutRect();
            float scaleX = bounds.w / m_region.w;
            float scaleY = bounds.h / m_region.h;
            if (m_scaleMode == TextureScaleMode::Fit) scaleX = scaleY = std::min(scaleX, scaleY);
            else if (m_scaleMode == TextureScaleMode::Fill) scaleX = scaleY = std::max(scaleX, scaleY);
            else if (m_scaleMode == TextureScaleMode::Original) scaleX = scaleY = 1.0f;
            const float width = m_region.w * scaleX;
            const float height = m_region.h * scaleY;
            float x = bounds.x, y = bounds.y;
            if (m_scaleMode != TextureScaleMode::Stretch) {
                if (m_horizontalAlignment == HorizontalTextAlignment::Center) x += (bounds.w - width) * 0.5f;
                else if (m_horizontalAlignment == HorizontalTextAlignment::Right) x += bounds.w - width;
                if (m_verticalAlignment == VerticalTextAlignment::Center) y += (bounds.h - height) * 0.5f;
                else if (m_verticalAlignment == VerticalTextAlignment::Bottom) y += bounds.h - height;
            }
            renderer.PushClip(bounds);
            renderer.DrawImageRegion(m_displayPath, m_region, {x, y, width, height},
                                     static_cast<std::uint8_t>(m_opacity * 255.0f));
            renderer.PopClip();
            return;
        }
        renderer.DrawImageInRect(m_displayPath, LayoutRect(), widgets::ToScaleMode(m_scaleMode),
                                 widgets::Horizontal(m_horizontalAlignment), widgets::Vertical(m_verticalAlignment),
                                 static_cast<std::uint8_t>(m_opacity * 255.0f));
    }
}

Status MotionRect::SetPath(std::string value) {
    return LoadPath(std::move(value), false);
}

Status MotionRect::LoadPath(std::string value, const bool forceReload) {
    if (!forceReload && value == m_path && m_clip) return Status::Ok();
    if (value.empty()) {
        m_path.clear();
        m_sampler.reset();
        m_clip.reset();
        m_position = 0;
        m_playbackTime = 0;
        m_startMarkersPending = true;
        return Status::Ok();
    }
    if (!m_loader) {
        m_path = std::move(value);
        return Status::Ok();
    }
    const auto text = m_loader(value);
    if (!text) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
            .code = "PXUIMOTION1001", .category = "UI.Motion",
            .message = "Motion descriptor is missing: " + value};
        diagnostic.source.path = value;
        return Status::Fail(std::move(diagnostic));
    }
    auto parsed = sdk::ParseMotion(*text, value);
    if (!parsed.Valid()) {
        std::vector<diag::Diagnostic> diagnostics;
        for (const auto& issue : parsed.diagnostics) {
            diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                .code = issue.code, .category = "UI.Motion", .message = issue.message};
            diagnostic.source.path = issue.path;
            diagnostics.push_back(std::move(diagnostic));
        }
        return Status::Fail(std::move(diagnostics));
    }
    auto clip = std::make_unique<sdk::MotionClip>(std::move(*parsed.clip));
    auto sampler = std::make_unique<sdk::MotionSampler>(*clip);
    sampler->Seek(m_position);
    m_path = std::move(value);
    m_sampler = std::move(sampler);
    m_clip = std::move(clip);
    m_position = m_sampler->Position();
    m_playbackTime = m_position;
    m_startMarkersPending = m_position == 0;
    return Status::Ok();
}

Status MotionRect::SetSourceLoader(SourceLoader loader) {
    if (!loader && !m_path.empty()) {
        diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
            .code = "PXUIMOTION1002", .category = "UI.Motion",
            .message = "MotionRect requires a motion source loader"};
        diagnostic.source.path = m_path;
        return Status::Fail(std::move(diagnostic));
    }
    auto previous = std::move(m_loader);
    m_loader = std::move(loader);
    const auto status = LoadPath(m_path, true);
    if (!status) m_loader = std::move(previous);
    return status;
}

Status MotionRect::SetSpeed(const double value) {
    if (!std::isfinite(value) || value <= 0 || value > 16) {
        return Status::Fail({.severity = diag::Severity::Error,
            .code = "PXUIMOTION1003", .category = "UI.Motion",
            .message = "Motion playback speed must be within (0, 16]"});
    }
    m_speed = value;
    return Status::Ok();
}

void MotionRect::Seek(const double seconds) {
    const double finite = std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0;
    m_playbackTime = m_clip && m_clip->loop
        ? std::fmod(finite, m_clip->duration) : finite;
    m_position = m_playbackTime;
    m_startMarkersPending = m_playbackTime == 0;
    if (m_sampler) {
        m_sampler->Seek(m_position);
        m_position = m_sampler->Position();
    }
}

void MotionRect::EmitMarkers(const double from, const double to,
                             const bool includeStart) {
    if (!m_clip || !m_markerSink || m_clip->markers.empty() || to < from) return;
    const double duration = m_clip->duration;
    const auto lastCycle = m_clip->loop
        ? static_cast<std::uint64_t>(std::floor(to / duration)) : 0;
    const auto startCycle = m_clip->loop
        ? static_cast<std::uint64_t>(std::floor(from / duration)) : 0;
    // A resumed window can skip many loop iterations. Bound audible events
    // instead of unleashing minutes of stale effects in one frame.
    const auto firstCycle = lastCycle > startCycle + 64 ? lastCycle - 64 : startCycle;
    std::size_t emitted = 0;
    for (auto cycle = firstCycle; cycle <= lastCycle; ++cycle) {
        const double base = static_cast<double>(cycle) * duration;
        for (const auto& marker : m_clip->markers) {
            const double at = base + marker.time;
            if ((at > from || (includeStart && at == from)) && at <= to) {
                m_markerSink(marker);
                if (++emitted >= 256) return;
            }
        }
    }
}

void MotionRect::Update(const float deltaSeconds) {
    Control::Update(deltaSeconds);
    if (!m_playing || !m_clip || !std::isfinite(deltaSeconds) || deltaSeconds <= 0) return;
    const double from = m_playbackTime;
    const double next = from + static_cast<double>(deltaSeconds) * m_speed;
    if (!std::isfinite(next)) return;
    if (m_clip->loop && next / m_clip->duration > 1'000'000) {
        Seek(next);
        m_startMarkersPending = false;
        return;
    }
    const bool complete = !m_clip->loop && next >= m_clip->duration;
    const double endpoint = complete ? m_clip->duration : next;
    EmitMarkers(from, endpoint, m_startMarkersPending);
    Seek(endpoint);
    m_startMarkersPending = false;
    if (complete) {
        m_playing = false;
        EmitSignal("playbackFinished");
    }
}

void MotionRect::DrawSelf(graphics::Renderer2D& renderer, const Theme&) {
    if (m_clip && m_sampler)
        animation::DrawMotionPose(renderer, *m_clip, *m_sampler, LayoutRect());
}

void MotionRect::CollectImageDependencies(std::vector<std::string>& paths) const {
    if (!m_clip) return;
    for (const auto& layer : m_clip->layers)
        if (!layer.image.empty()) paths.push_back(layer.image);
}

void SpriteText::CollectImageDependencies(std::vector<std::string>& paths) const {
    for (const auto& glyph : m_glyphs) paths.push_back(glyph.path);
}

void SpriteText::DrawSelf(graphics::Renderer2D& renderer, const Theme&) {
    if (m_text.empty() || m_glyphs.empty()) return;
    const auto boundaries = text::GraphemeBoundaries(m_text);
    const Rect bounds = LayoutRect();
    float cursor = 0;
    for (std::size_t index = 1; index < boundaries.size() && index <= 64; ++index) {
        const std::string_view character(m_text.data() + boundaries[index - 1],
                                         boundaries[index] - boundaries[index - 1]);
        const auto found = std::ranges::find_if(m_glyphs, [&](const SpriteGlyph& glyph) {
            return glyph.character == character;
        });
        if (found == m_glyphs.end()) {
            cursor += m_advance;
            continue;
        }
        renderer.PreloadImage(found->path);
        if (renderer.ImageReady(found->path)) {
            renderer.DrawImageInRect(found->path,
                {bounds.x + cursor + found->x, bounds.y + found->y,
                 found->width, found->height},
                graphics::ContentScaleMode::Stretch);
        }
        cursor += m_advance > 0 ? m_advance : found->width;
    }
}

void NinePatchRect::CollectImageDependencies(std::vector<std::string>& paths) const {
    if (!m_path.empty()) paths.push_back(m_path);
}
void NinePatchRect::DrawSelf(graphics::Renderer2D& renderer, const Theme&) {
    if (!m_path.empty())
        renderer.DrawNinePatch(m_path, LayoutRect(), m_margins, m_drawCenter, 255, m_patchScale);
}

void VideoRect::SetPath(std::string value) {
    if (m_path == value) return;
    const bool resume = m_playing || m_autoplay;
    if (m_playback.close) m_playback.close();
    m_playing = false;
    m_path = std::move(value);
    if (resume) SetPlaying(true);
}
void VideoRect::CollectImageDependencies(std::vector<std::string>& paths) const {
    if (!m_poster.empty()) paths.push_back(m_poster);
}
void VideoRect::SetAutoplay(const bool value) {
    m_autoplay = value;
    if (value && !m_playing) SetPlaying(true);
}
void VideoRect::SetPlayback(Playback playback) {
    if (m_playback.close) m_playback.close();
    m_playback = std::move(playback);
    const bool start = m_playing || m_autoplay;
    m_playing = false;
    if (start) SetPlaying(true);
}
void VideoRect::SetPlaying(const bool value) {
    if (!value) {
        if (!m_playing) return;
        if (m_playback.close) m_playback.close();
        m_playing = false;
        EmitSignal("playbackStopped");
        return;
    }
    if (m_playing && (!m_playback.playing || m_playback.playing())) return;
    const bool opened = !m_path.empty() && m_playback.open && m_playback.open(m_path);
    m_playing = opened;
    if (opened) EmitSignal("playbackStarted");
}
void VideoRect::Update(const float deltaSeconds) {
    Control::Update(deltaSeconds);
    if (!m_playing) return;
    if (m_playback.update) m_playback.update(deltaSeconds);
    if (m_playback.playing && m_playback.playing()) return;
    if (m_loop && m_playback.open && m_playback.open(m_path)) return;
    m_playing = false;
    EmitSignal("playbackStopped");
}
Vec2 VideoRect::MeasureOverride(Vec2) {
    return {320, 180};
}
void VideoRect::DrawSelf(graphics::Renderer2D& renderer, const Theme& theme) {
    if (m_playing && m_playback.texture) {
        const graphics::TextureHandle texture = m_playback.texture();
        const Vec2 size = m_playback.size ? m_playback.size() : Vec2{};
        if (texture && size.x > 0 && size.y > 0) {
            const Rect area = LayoutRect();
            const float scale = std::min(area.w / size.x, area.h / size.y);
            const Rect target{area.x + (area.w - size.x * scale) * .5f,
                              area.y + (area.h - size.y * scale) * .5f, size.x * scale, size.y * scale};
            renderer.DrawTexture(texture, target);
            return;
        }
    }
    if (!m_poster.empty()) {
        renderer.DrawImageInRect(m_poster, LayoutRect(), graphics::ContentScaleMode::Fit);
        return;
    }
    renderer.DrawRect(LayoutRect(), {8, 10, 14, 255});
    renderer.DrawTextInRect(m_path.empty() ? "Video" : "Video · " + m_path, LayoutRect(),
                            theme.Resolve(*this).font, 16, {150, 158, 174, 255},
                            graphics::HorizontalAlignment::Center, graphics::VerticalAlignment::Center, true);
}

}  // namespace px::ui
