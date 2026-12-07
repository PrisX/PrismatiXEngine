#pragma once

// Constants and small helpers shared by the translation units that implement
// Stage (Stage.cpp, StageBackground.cpp, StageNodes.cpp, ...). Nothing here
// is part of the Stage's public surface.

#include "Engine/VN/Runtime/Stage.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Graphics/Renderer2D.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace px::vn::stage_detail {

inline constexpr float kBgFadeSpeed = 2.5f;
inline constexpr int kNodeOrderLimit = 1'000'000;
// Portrait face animation. A blink shows each frame this long, closing and
// then opening again; the eyes stay open 2.5-6 s between blinks.
inline constexpr float kBlinkFrameSeconds = 0.05f;
inline constexpr float kBlinkMinWait = 2.5f;
inline constexpr float kBlinkMaxWait = 6.0f;
// Voice RMS below kMouthQuiet keeps the mouth shut; kMouthLoud opens it
// fully. A frame holds kMouthFrameSeconds so syllables do not flicker.
inline constexpr float kMouthQuiet = 0.02f;
inline constexpr float kMouthLoud = 0.16f;
inline constexpr float kMouthFrameSeconds = 0.07f;

// The blink frame of a layer with `count` frames, `seconds` into a blink.
inline int BlinkFrame(const float seconds, const std::size_t count) {
    if (seconds < 0.0f || count == 0) return -1;
    const int step = static_cast<int>(seconds / kBlinkFrameSeconds);
    const int frames = static_cast<int>(count);
    const int frame = step < frames ? step : 2 * frames - 2 - step;
    return frame >= 0 ? frame : -1;
}

// Automatic direction: a character out of focus is drawn a little dimmer
// (a touch cooler than grey, as if just out of the light) and 1.5% smaller,
// both through a smoothstep of its focus (0 out of focus .. 1).
inline float FocusSmooth(const float focus) {
    const float x = std::clamp(focus, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
inline Color FocusModulate(const float focus) {
    const float s = FocusSmooth(focus);
    const auto channel = [s](const float dimmed) {
        return static_cast<std::uint8_t>(std::lround(255.0f * (dimmed + (1.0f - dimmed) * s)));
    };
    return {channel(0.78f), channel(0.78f), channel(0.82f), 255};
}
inline float FocusScale(const float focus) { return 0.985f + 0.015f * FocusSmooth(focus); }

inline float Approach(float value, float target, float rate, float dt) {
    const float t = std::min(1.0f, rate * dt);
    return value + (target - value) * t;
}

inline diag::Diagnostic StageRestoreError(std::string code, std::string message,
                                          std::string details = {}) {
    diag::Diagnostic diagnostic;
    diagnostic.severity = diag::Severity::Error;
    diagnostic.code = std::move(code);
    diagnostic.category = "Runtime.Stage";
    diagnostic.message = std::move(message);
    diagnostic.details = std::move(details);
    return diagnostic;
}

// A relative action pose as an affine transform in the target's own space:
// it moves by the pose offset and scales and turns about `pivot`.
inline graphics::AffineTransform2D ActionTransform(const ActorPose& pose, const float pivotX,
                                                   const float pivotY) {
    const float radians = pose.rotation * 0.017453292519943295f;
    const float scaleY = pose.scale * pose.scaleY;
    const float a = std::cos(radians) * pose.scale;
    const float b = std::sin(radians) * pose.scale;
    const float c = -std::sin(radians) * scaleY;
    const float d = std::cos(radians) * scaleY;
    return {a, b, c, d, pivotX + pose.x - (a * pivotX + c * pivotY),
            pivotY + pose.y - (b * pivotX + d * pivotY)};
}

}  // namespace px::vn::stage_detail
