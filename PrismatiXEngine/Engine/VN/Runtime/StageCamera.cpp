// The Stage's 2.5D camera: depth per target, parallax, roll, handheld sway
// and depth of field, with the named moves the Story's [camera] plays.
//
// The model: the characters' plane (depth 0) is one camera distance away at
// rest; a target at depth d is 1 + d away. Every picture is authored as it
// looks at rest, so at rest depth changes nothing. Zoom z brings the camera
// to 1/z: a target at depth d then draws z(1 + d)/(1 + zd) times its size and
// follows a pan 1/(1 + zd) as far as the characters do. Depth 0 is the
// camera the Stage always had (exactly: the same transform, bit for bit).
#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Graphics/AssetCache.h"
#include "Engine/Graphics/Renderer2D.h"
#include "Engine/Support/Easing.h"

#include <algorithm>
#include <cmath>

namespace px::vn {

using namespace stage_detail;

namespace {

constexpr float kPi = 3.14159265f;
// The closest a target may come before it is gone (in camera distances); it
// fades out over the last stretch, as if the camera passed it.
constexpr float kNearFadeStart = 0.2f;
constexpr float kNearHidden = 0.05f;
// Depth of field: the blur radius at full aperture, in pixels of a 720-line
// stage, of a target one camera distance off the focus plane.
constexpr float kBlurPixels = 16.0f;
constexpr float kMaxBlurPixels = 48.0f;

bool MovesPicture(const std::string_view property) {
    return property != "focus" && property != "blur";
}

}  // namespace

Stage::DepthProjection Stage::ProjectDepth(const float depth, const float zoom) {
    DepthProjection projection;
    if (depth == 0.0f) {
        projection.scale = zoom;
        return projection;
    }
    const float distance = 1.0f + zoom * depth;
    if (distance <= kNearHidden) {
        projection.scale = zoom * (1.0f + depth) / kNearHidden;
        projection.pan = 1.0f / kNearHidden;
        projection.opacity = 0.0f;
        return projection;
    }
    projection.scale = zoom * (1.0f + depth) / distance;
    projection.pan = 1.0f / distance;
    if (distance < kNearFadeStart)
        projection.opacity = (distance - kNearHidden) / (kNearFadeStart - kNearHidden);
    return projection;
}

Stage::CameraView Stage::Camera() const {
    CameraView view;
    view.x = m_cameraX;
    view.y = m_cameraY;
    view.zoom = m_cameraZoom;
    view.rotation = m_cameraRotation;
    view.focus = m_cameraFocus;
    view.blur = m_cameraBlur;
    view.sway = m_cameraSway;
    // A repeating camera tween (an extension's) never ends: not "moving".
    view.moving = !m_cameraMoves.empty() || std::ranges::any_of(m_tweens, [](const Tween& tween) {
        return tween.name == "$camera" && tween.spec.loop >= 0;
    });
    return view;
}

float Stage::DepthOf(const std::string_view target) const {
    if (target == "$particles") return DepthOf("$particles.front");
    const auto found = m_depths.find(std::string(target));
    return found == m_depths.end() ? 0.0f : found->second;
}

std::vector<std::pair<std::string, float>> Stage::Depths() const {
    std::vector<std::pair<std::string, float>> depths(m_depths.begin(), m_depths.end());
    std::ranges::sort(depths);
    return depths;
}

float* Stage::CameraValue(const std::string_view property) {
    if (property == "rotate") return &m_cameraRotation;
    if (property == "focus") return &m_cameraFocus;
    if (property == "blur") return &m_cameraBlur;
    if (property == "sway") return &m_cameraSway;
    return nullptr;
}

void Stage::StartCameraMove(std::string target, std::string property, const float from, const float to,
                            const int durationMs, const std::string& ease) {
    std::erase_if(m_cameraMoves, [&](const CameraMove& move) {
        return move.target == target && move.property == property;
    });
    const bool instant = durationMs <= 0 || m_fastForward || (m_reducedMotion && MovesPicture(property));
    if (instant) {
        if (target.empty()) {
            if (float* value = CameraValue(property)) *value = to;
        } else if (to == 0.0f) {
            m_depths.erase(target);
        } else {
            m_depths[target] = to;
        }
        return;
    }
    m_cameraMoves.push_back({std::move(target), std::move(property), from, to, 0.0f,
                             static_cast<float>(durationMs) / 1000.0f, ease.empty() ? "inOutCubic" : ease});
}

bool Stage::MoveCamera(const CameraChannel channel, const float value, const int durationMs,
                       const std::string& ease) {
    if (!std::isfinite(value)) return false;
    if (channel == CameraChannel::X || channel == CameraChannel::Y || channel == CameraChannel::Zoom) {
        TweenSpec spec;
        spec.durationMs = std::max(0, durationMs);
        spec.ease = ease.empty() ? "inOutCubic" : ease;
        if (channel == CameraChannel::X) { spec.hasX = true; spec.x = value; }
        if (channel == CameraChannel::Y) { spec.hasY = true; spec.y = value; }
        if (channel == CameraChannel::Zoom) { spec.hasScale = true; spec.scale = value; }
        return Animate("$camera", spec);
    }
    const char* property = channel == CameraChannel::Rotate ? "rotate"
                           : channel == CameraChannel::Focus ? "focus"
                           : channel == CameraChannel::Blur  ? "blur"
                                                             : "sway";
    if (channel == CameraChannel::Rotate && std::abs(value) > 360.0f) return false;
    if (channel == CameraChannel::Focus && (value < kMinDepth || value > kMaxDepth)) return false;
    if ((channel == CameraChannel::Blur || channel == CameraChannel::Sway) && (value < 0.0f || value > 1.0f))
        return false;
    StartCameraMove({}, property, *CameraValue(property), value, durationMs, ease);
    return true;
}

bool Stage::SetDepth(const std::string& target, const float depth, const int durationMs,
                     const std::string& ease) {
    if (target.empty() || !std::isfinite(depth) || depth < kMinDepth || depth > kMaxDepth) return false;
    // "$particles": both weather layers.
    if (target == "$particles")
        return SetDepth("$particles.front", depth, durationMs, ease) && SetDepth("$particles.back", depth, durationMs, ease);
    StartCameraMove(target, "depth", DepthOf(target), depth, durationMs, ease);
    return true;
}

void Stage::UpdateCameraMoves(const float dt) {
    if (m_cameraSway > 0.0f) m_cameraSwayTime = std::fmod(m_cameraSwayTime + dt, 3600.0f);
    for (auto it = m_cameraMoves.begin(); it != m_cameraMoves.end();) {
        it->elapsed += dt;
        const float raw = it->duration > 0.0f ? std::clamp(it->elapsed / it->duration, 0.0f, 1.0f) : 1.0f;
        const float value = support::Lerp(it->from, it->to, support::Ease(it->ease, raw));
        if (it->target.empty()) {
            if (float* channel = CameraValue(it->property)) *channel = value;
        } else {
            m_depths[it->target] = value;
        }
        if (raw >= 1.0f) {
            if (!it->target.empty() && it->to == 0.0f) m_depths.erase(it->target);
            it = m_cameraMoves.erase(it);
        } else {
            ++it;
        }
    }
}

std::optional<Vec2> Stage::TargetCentre(const std::string& target) const {
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    const Vec2 centre{static_cast<float>(width) * 0.5f, static_cast<float>(height) * 0.5f};
    if (target == "$bg" || target == "$particles.front" || target == "$particles.back") return centre;
    if (const auto actor = m_actors.find(target); actor != m_actors.end())
        // A standing figure's face is about a third of the way down the stage.
        return Vec2{actor->second.targetX + actor->second.offsetX, static_cast<float>(height) * 0.36f};
    if (const auto layer = m_layers.find(target); layer != m_layers.end()) {
        int textureWidth = 0, textureHeight = 0;
        graphics::AssetCache::TextureSize(m_assets.Texture(layer->second.imagePath), textureWidth, textureHeight);
        return Vec2{layer->second.x + static_cast<float>(textureWidth) * layer->second.scale * 0.5f,
                    layer->second.y + static_cast<float>(textureHeight) * layer->second.scaleY * 0.5f};
    }
    return std::nullopt;
}

int Stage::CameraMoveDefaultMs(const std::string_view move) {
    if (move == "push-in") return 1200;
    if (move == "pull-back") return 1000;
    if (move.starts_with("pan-")) return 1500;
    if (move == "rack-focus") return 800;
    return 600;
}

bool Stage::PlayCameraMove(const std::string_view move, const std::string& target, const float amount,
                           int durationMs, const std::string& ease) {
    if (!std::isfinite(amount) || amount < 0.0f || amount > 4.0f) return false;
    if (durationMs < 0) durationMs = CameraMoveDefaultMs(move);
    const std::string curve = ease.empty() ? "inOutCubic" : ease;
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    const float w = static_cast<float>(std::max(1, width)), h = static_cast<float>(std::max(1, height));
    // A pan never shows past the pictures' edges: the camera comes in just
    // enough (any depth from 0 back is covered when depth 0 is).
    const auto frame = [&](const float zoom, float x, float y) {
        const float slackX = std::max(0.0f, (zoom - 1.0f) * w * 0.5f);
        const float slackY = std::max(0.0f, (zoom - 1.0f) * h * 0.5f);
        x = std::clamp(x, -slackX, slackX);
        y = std::clamp(y, -slackY, slackY);
        TweenSpec spec;
        spec.durationMs = durationMs;
        spec.ease = curve;
        spec.hasX = spec.hasY = spec.hasScale = true;
        spec.x = x;
        spec.y = y;
        spec.scale = zoom;
        return Animate("$camera", spec);
    };
    if (move == "push-in") {
        const float zoom = 1.0f + 0.25f * amount;
        // Towards a target not on the Stage: straight in.
        const auto centre = target.empty() ? std::nullopt : TargetCentre(target);
        if (!centre) return frame(zoom, 0.0f, 0.0f);
        // Bring the target most of the way towards the middle of the frame.
        const DepthProjection projection = ProjectDepth(DepthOf(target), zoom);
        return frame(zoom, -0.7f * projection.scale * (centre->x - w * 0.5f) / projection.pan,
                     -0.7f * projection.scale * (centre->y - h * 0.5f) / projection.pan);
    }
    if (move == "pull-back") return frame(1.0f, 0.0f, 0.0f);
    if (move == "pan-left" || move == "pan-right" || move == "pan-up" || move == "pan-down") {
        const bool horizontal = move == "pan-left" || move == "pan-right";
        const float sign = move == "pan-left" || move == "pan-up" ? 1.0f : -1.0f;
        const float x = horizontal ? m_cameraX + sign * w * 0.08f * amount : m_cameraX;
        const float y = horizontal ? m_cameraY : m_cameraY + sign * h * 0.08f * amount;
        const float zoom = std::max({m_cameraZoom, 1.0f + 2.04f * std::abs(x) / w, 1.0f + 2.04f * std::abs(y) / h});
        return frame(zoom, x, y);
    }
    if (move == "rack-focus") {
        // A target's depth stays while it is off the Stage.
        if (target.empty()) return false;
        StartCameraMove({}, "focus", m_cameraFocus, DepthOf(target), durationMs, curve);
        if (m_cameraBlur <= 0.0f)
            StartCameraMove({}, "blur", m_cameraBlur, std::clamp(0.6f * std::max(amount, 0.01f), 0.0f, 1.0f),
                            durationMs, curve);
        return true;
    }
    if (move == "sway") {
        StartCameraMove({}, "sway", m_cameraSway, std::clamp(0.5f * amount, 0.0f, 1.0f), durationMs, curve);
        return true;
    }
    if (move == "still") {
        StartCameraMove({}, "sway", m_cameraSway, 0.0f, durationMs, curve);
        return true;
    }
    if (move == "reset") {
        (void)frame(1.0f, 0.0f, 0.0f);
        for (const char* property : {"rotate", "focus", "blur", "sway"})
            StartCameraMove({}, property, *CameraValue(property), 0.0f, durationMs, curve);
        return true;
    }
    return false;
}

float Stage::DepthBlurRadius(const float depth) const {
    if (m_cameraBlur <= 0.0f) return 0.0f;
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    const float zoom = std::max(0.01f, m_cameraZoom * AutoCamera().zoom);
    const float distance = std::max(0.05f, 1.0f / zoom + depth);
    const float focus = std::max(0.05f, 1.0f / zoom + m_cameraFocus);
    const float defocus = std::min(1.5f, std::abs(distance - focus) / distance);
    return std::min(kMaxBlurPixels, m_cameraBlur * kBlurPixels * static_cast<float>(height) / 720.0f * defocus);
}

graphics::AffineTransform2D Stage::CameraTransform(const float depth, const float width, const float height,
                                                   float* opacity, const bool cover) const {
    const auto autoCamera = AutoCamera();
    const float centreX = width * 0.5f, centreY = height * 0.5f;
    const float zoom = m_cameraZoom * autoCamera.zoom;
    const bool swaying = m_cameraSway > 0.0f && !m_reducedMotion;
    if (opacity) *opacity = 1.0f;
    if (depth == 0.0f && m_cameraRotation == 0.0f && !swaying)
        return {zoom, 0.0f, 0.0f, zoom, centreX - zoom * centreX + autoCamera.panX, centreY - zoom * centreY};
    const DepthProjection projection = ProjectDepth(depth, zoom);
    if (opacity) *opacity = projection.opacity;
    float swayX = 0.0f, swayY = 0.0f, swayRoll = 0.0f;
    if (swaying) {
        // Three slow, unrelated sines: a held camera's drift, never a loop
        // the eye can follow.
        const float t = m_cameraSwayTime;
        const float reach = m_cameraSway * height * 0.006f;
        swayX = (std::sin(t * 2.0f * kPi * 0.21f) + 0.5f * std::sin(t * 2.0f * kPi * 0.47f + 1.7f)) * reach;
        swayY = (std::sin(t * 2.0f * kPi * 0.17f + 0.9f) + 0.4f * std::sin(t * 2.0f * kPi * 0.39f)) * reach * 0.7f;
        swayRoll = std::sin(t * 2.0f * kPi * 0.13f + 0.4f) * m_cameraSway * 0.35f;
    }
    const float radians = (m_cameraRotation + swayRoll) * kPi / 180.0f;
    // The pan is the renderer's integer offset (camera x and the shake) for
    // depth 0; a target at another depth moves its own share of it.
    const float offsetX = autoCamera.panX * projection.pan + (projection.pan - 1.0f) * m_cameraX + swayX * projection.pan;
    const float offsetY = (projection.pan - 1.0f) * m_cameraY + swayY * projection.pan;
    float scale = projection.scale;
    if (cover && zoom >= 1.0f) {
        // A far background scales and moves less than the frame, and a roll
        // turns its corners in: each screen corner, taken back into the
        // picture, must land inside it.
        const float shiftX = offsetX + m_cameraX, shiftY = offsetY + m_cameraY;
        const float c = std::cos(radians), s = std::sin(radians);
        for (const float cornerX : {-centreX, centreX})
            for (const float cornerY : {-centreY, centreY}) {
                const float x = cornerX - shiftX, y = cornerY - shiftY;
                scale = std::max({scale, std::abs(c * x + s * y) / centreX, std::abs(-s * x + c * y) / centreY});
            }
    }
    const float cosine = std::cos(radians) * scale, sine = std::sin(radians) * scale;
    return {cosine, sine, -sine, cosine,
            centreX - (cosine * centreX - sine * centreY) + offsetX,
            centreY - (sine * centreX + cosine * centreY) + offsetY};
}

void Stage::CaptureCamera(RuntimeState& state) const {
    state.cameraRotation = m_cameraRotation;
    state.cameraFocus = m_cameraFocus;
    state.cameraBlur = m_cameraBlur;
    state.cameraSway = m_cameraSway;
    state.cameraSwayTime = m_cameraSwayTime;
    state.depths = Depths();
    state.cameraMoves.clear();
    for (const CameraMove& move : m_cameraMoves)
        state.cameraMoves.push_back({move.target, move.property, move.from, move.to, move.elapsed,
                                     move.duration, move.ease});
}

Status Stage::RestoreCamera(const RuntimeState& state) {
    const auto finite = [](const float value) { return std::isfinite(value); };
    const auto depthOk = [&](const float value) { return finite(value) && value >= kMinDepth && value <= kMaxDepth; };
    const auto invalid = [] {
        return Status::Fail(StageRestoreError("PXSTAGE7510", "Saved camera contains invalid numbers"));
    };
    if (!finite(state.cameraRotation) || std::abs(state.cameraRotation) > 360.0f || !depthOk(state.cameraFocus) ||
        !finite(state.cameraBlur) || state.cameraBlur < 0.0f || state.cameraBlur > 1.0f ||
        !finite(state.cameraSway) || state.cameraSway < 0.0f || state.cameraSway > 1.0f ||
        !finite(state.cameraSwayTime) || state.cameraSwayTime < 0.0f)
        return invalid();
    for (const auto& [target, depth] : state.depths)
        if (target.empty() || !depthOk(depth)) return invalid();
    for (const SavedCameraMove& move : state.cameraMoves) {
        const bool camera = move.target.empty();
        const bool known = camera ? (move.property == "rotate" || move.property == "focus" ||
                                     move.property == "blur" || move.property == "sway")
                                  : move.property == "depth";
        if (!known || !finite(move.from) || !finite(move.to) || !finite(move.elapsed) || !finite(move.duration) ||
            move.duration <= 0.0f || move.elapsed < 0.0f)
            return invalid();
    }
    m_cameraRotation = state.cameraRotation;
    m_cameraFocus = state.cameraFocus;
    m_cameraBlur = state.cameraBlur;
    m_cameraSway = state.cameraSway;
    m_cameraSwayTime = std::fmod(state.cameraSwayTime, 3600.0f);
    m_depths.clear();
    for (const auto& [target, depth] : state.depths) m_depths[target] = depth;
    m_cameraMoves.clear();
    for (const SavedCameraMove& move : state.cameraMoves)
        m_cameraMoves.push_back({move.target, move.property, move.from, move.to, move.elapsed, move.duration,
                                 move.ease.empty() ? "inOutCubic" : move.ease});
    return Status::Ok();
}

}  // namespace px::vn
