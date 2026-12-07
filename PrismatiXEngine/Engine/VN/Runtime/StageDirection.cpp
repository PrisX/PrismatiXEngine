// Stage: automatic direction. With no staging written, the speaking character
// is drawn in focus and the others a little dimmer and smaller; characters
// slide in and out by the side they stand on; a new background settles in
// from slightly closer, and the camera leans gently towards a character's
// first entrance in a scene. All of it is restrained (a few per cent, under a
// second or two, eased at both ends), finishes at once while skipping, is
// shown settled after loading or rollback, and steps aside wherever the
// author stages explicitly.
#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Support/Easing.h"

#include <algorithm>
#include <cmath>

namespace px::vn {

using namespace stage_detail;

namespace {
// A focus change takes this long; it is drawn through a smoothstep.
constexpr float kFocusSeconds = 0.32f;
// An entrance slides in from 2% of the stage width (a rise of 1.2% of its
// height at the centre); an exit drifts 1.5% towards the nearer edge.
constexpr float kEnterSlide = 0.02f;
constexpr float kEnterRise = 0.012f;
constexpr float kEnterSeconds = 0.5f;
constexpr float kExitSlide = 0.015f;
constexpr float kExitSeconds = 0.5f;
// The centre third: an entrance there rises instead of sliding.
constexpr float kCentreBand = 0.08f;
// The lean towards a first entrance: 1.5% closer and 3% of the way to the
// character, in over 1.2 s, held 1.4 s, out over 1.8 s.
constexpr float kLeanZoom = 0.015f;
constexpr float kLeanPan = 0.03f;
constexpr float kLeanIn = 1.2f;
constexpr float kLeanHold = 1.4f;
constexpr float kLeanOut = 1.8f;
// A new background settles from 3.5% closer over 2.6 s.
constexpr float kSettleZoom = 0.035f;
constexpr float kSettleSeconds = 2.6f;
}  // namespace

void Stage::SetDirectionDefaults(const DirectionSettings& defaults) {
    // A game that has not changed its direction follows the new defaults.
    if (m_direction == m_directionDefaults) m_direction = defaults;
    m_directionDefaults = defaults;
}

void Stage::SetDirection(const DirectionSettings& settings) {
    m_direction = settings;
    if (!m_direction.camera) {
        m_lean = {};
        m_leanZoom = 1.0f;
        m_leanPan = 0.0f;
        m_bgSettling = false;
    }
    if (!m_direction.motion)
        for (auto& [_, actor] : m_actors) actor.rise = 0.0f;
}

void Stage::SetSpeaker(const std::string& character, const bool hold) {
    if (hold) return;
    m_focus = character;
}

float Stage::FocusTarget(const std::string& name) const {
    if (!m_direction.focus || m_focus.empty() || name == m_focus) return 1.0f;
    // Focus needs someone to contrast with, and the speaker on stage.
    int visible = 0;
    bool speakerVisible = false;
    for (const auto& [other, actor] : m_actors) {
        if (actor.exiting) continue;
        ++visible;
        speakerVisible = speakerVisible || other == m_focus;
    }
    return visible >= 2 && speakerVisible ? 0.0f : 1.0f;
}

std::optional<float> Stage::CharacterFocus(const std::string& name) const {
    const auto found = m_actors.find(name);
    if (found == m_actors.end() || found->second.exiting) return std::nullopt;
    return found->second.focus;
}

Stage::AutoCameraView Stage::AutoCamera() const {
    AutoCameraView view;
    view.zoom = m_leanZoom;
    view.panX = m_leanPan;
    if (m_bgSettling && !m_bgPlacement)
        view.backgroundZoom = 1.0f + kSettleZoom *
            (1.0f - support::EaseOutCubic(std::clamp(m_bgSettle / kSettleSeconds, 0.0f, 1.0f)));
    return view;
}

bool Stage::DirectionMoving() const {
    if (m_bgSettling || m_lean.active) return true;
    return std::ranges::any_of(m_actors, [this](const auto& entry) {
        return !entry.second.exiting && (entry.second.rise > 0.0f || entry.second.focus != FocusTarget(entry.first));
    });
}

bool Stage::AuthoredCameraActive() const {
    if (m_cameraX != 0.0f || m_cameraY != 0.0f || m_cameraZoom != 1.0f) return true;
    return std::ranges::any_of(m_tweens, [](const Tween& tween) { return tween.name == "$camera"; });
}

void Stage::StartEntrance(Actor& actor) {
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    const float target = actor.targetX;
    if (!DirectionMotion() || m_fastForward || actor.slot == kSlotOffstageLeft ||
        actor.slot == kSlotOffstageRight || width <= 0) {
        actor.x = target;
        actor.moveDuration = 0.0f;
        return;
    }
    const float fraction = target / static_cast<float>(width);
    if (std::abs(fraction - 0.5f) < kCentreBand) {
        // At the centre a character rises a little into place.
        actor.x = target;
        actor.moveDuration = 0.0f;
        actor.rise = kEnterRise * static_cast<float>(height);
        actor.riseElapsed = 0.0f;
        return;
    }
    // From the side it stands on: in from the left on the left half.
    const float slide = kEnterSlide * static_cast<float>(width);
    actor.x = fraction < 0.5f ? target - slide : target + slide;
    StartMove(actor, target, kEnterSeconds, "outCubic");
}

void Stage::StartExit(Actor& actor) {
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    if (!DirectionMotion() || m_fastForward || width <= 0) return;
    const float slide = kExitSlide * static_cast<float>(width);
    const float to = actor.x < static_cast<float>(width) * 0.5f ? actor.x - slide : actor.x + slide;
    StartMove(actor, to, kExitSeconds, "inSine");
}

void Stage::LeanCameraTowards(const float x) {
    // A scene's opening belongs to its background settling in; the lean is
    // for someone joining a scene already under way.
    if (!DirectionCamera() || m_fastForward || AuthoredCameraActive() || m_bgSettling) return;
    int width = 0, height = 0;
    m_renderer.GetLogicalSize(width, height);
    if (width <= 0) return;
    // From wherever the camera leans now, so two entrances never jump.
    m_lean.fromZoom = m_leanZoom;
    m_lean.fromPan = m_leanPan;
    m_lean.peakZoom = 1.0f + kLeanZoom;
    m_lean.peakPan = (static_cast<float>(width) * 0.5f - x) * kLeanPan;
    m_lean.elapsed = 0.0f;
    m_lean.active = true;
}

void Stage::SettleBackgroundIn() {
    if (!DirectionCamera() || m_fastForward) {
        m_bgSettling = false;
        return;
    }
    m_bgSettle = 0.0f;
    m_bgSettling = true;
}

void Stage::UpdateDirection(const float dt) {
    // Focus: towards the speaker, the others dimmed while two or more stand.
    const float step = m_fastForward ? 1.0f : dt / kFocusSeconds;
    for (auto& [name, actor] : m_actors) {
        if (actor.exiting) continue;
        const float target = FocusTarget(name);
        actor.focus = actor.focus < target ? std::min(target, actor.focus + step)
                                           : std::max(target, actor.focus - step);
        if (actor.rise > 0.0f) {
            actor.riseElapsed += dt;
            if (m_fastForward || actor.riseElapsed >= kEnterSeconds) actor.rise = 0.0f;
        }
    }
    // The author's camera wins: an automatic lean eases back out of its way.
    if (m_lean.active && (AuthoredCameraActive() || m_fastForward || !DirectionCamera())) {
        m_lean = {};
        m_leanZoom = 1.0f;
        m_leanPan = 0.0f;
    }
    if (m_lean.active) {
        m_lean.elapsed += dt;
        const float t = m_lean.elapsed;
        float zoom = m_lean.peakZoom;
        float pan = m_lean.peakPan;
        if (t < kLeanIn) {
            const float k = support::EaseInOutSine(t / kLeanIn);
            zoom = m_lean.fromZoom + (m_lean.peakZoom - m_lean.fromZoom) * k;
            pan = m_lean.fromPan + (m_lean.peakPan - m_lean.fromPan) * k;
        } else if (t >= kLeanIn + kLeanHold) {
            const float k = support::EaseInOutSine(std::min(1.0f, (t - kLeanIn - kLeanHold) / kLeanOut));
            zoom = m_lean.peakZoom + (1.0f - m_lean.peakZoom) * k;
            pan = m_lean.peakPan * (1.0f - k);
        }
        m_leanZoom = zoom;
        m_leanPan = pan;
        if (t >= kLeanIn + kLeanHold + kLeanOut) {
            m_lean = {};
            m_leanZoom = 1.0f;
            m_leanPan = 0.0f;
        }
    }
    if (m_bgSettling) {
        m_bgSettle += dt;
        if (m_fastForward || m_bgSettle >= kSettleSeconds || !DirectionCamera()) m_bgSettling = false;
    }
}

void Stage::SettleDirection() {
    for (auto& [name, actor] : m_actors) {
        if (!actor.exiting) actor.focus = FocusTarget(name);
        actor.rise = 0.0f;
    }
    m_lean = {};
    m_leanZoom = 1.0f;
    m_leanPan = 0.0f;
    m_bgSettling = false;
}

}  // namespace px::vn
