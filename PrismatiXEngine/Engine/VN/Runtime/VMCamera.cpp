// VM: [camera] (a move by values, depth of field, roll and sway), the named
// camera moves ([camera push-in hero]) and [depth].
#include "Engine/VN/Runtime/VM.h"

#include "Engine/VN/Runtime/Stage.h"
#include "Engine/Support/Logger.h"

#include <algorithm>
#include <cmath>

namespace px::vn {

namespace {
using K = OperandKey;

// A `wait` flag: empty, false, 0 and no turn it off.
bool WaitOn(const Operand* value, const bool fallback) {
    if (!value) return fallback;
    return !value->Is(operand::kEmpty | operand::kFalse | operand::kZero | operand::kNo);
}
}  // namespace

VM::Step VM::ExecuteCamera(const Command& cmd, const Operands& ops) {
    Stage::TweenSpec spec;
    if (ops.Has(K::x)) { spec.hasX = true; spec.x = ops.Float(K::x, 0.0f); }
    if (ops.Has(K::y)) { spec.hasY = true; spec.y = ops.Float(K::y, 0.0f); }
    if (ops.Has(K::zoom)) {
        spec.hasScale = true;
        spec.scale = ops.Float(K::zoom, 1.0f);
    }
    spec.durationMs = ops.Int(K::duration, 600);
    static const std::string kOutCubic = "outCubic";
    const Operand* ease = ops.Arg(K::ease);
    spec.ease = ease ? ops.Text(ease) : kOutCubic;
    if ((spec.hasX || spec.hasY || spec.hasScale) && !m_stage.Animate("$camera", spec))
        PX_LOG_WARN("VM: [camera] invalid camera target (line {})", cmd.line);
    // Roll, depth of field and sway ease beside the pan and zoom. focus= is a
    // depth, or a target whose depth it takes.
    bool eases = spec.hasX || spec.hasY || spec.hasScale;
    bool focusMoves = false;
    const auto channel = [&](const OperandKey key, const Stage::CameraChannel which, const float value) {
        if (!m_stage.MoveCamera(which, value, spec.durationMs, spec.ease))
            PX_LOG_WARN("VM: [camera] {} {} is out of range (line {})", OperandKeyName(key), value, cmd.line);
        else if (which == Stage::CameraChannel::Focus || which == Stage::CameraChannel::Blur)
            focusMoves = true;
        else
            eases = true;
    };
    if (ops.Has(K::rotate)) channel(K::rotate, Stage::CameraChannel::Rotate, ops.Float(K::rotate, 0.0f));
    if (ops.Has(K::focus)) channel(K::focus, Stage::CameraChannel::Focus, ops.Float(K::focus, 0.0f));
    else if (ops.Has(K::target))
        channel(K::focus, Stage::CameraChannel::Focus, m_stage.DepthOf(ops.Text(K::target)));
    if (ops.Has(K::blur)) channel(K::blur, Stage::CameraChannel::Blur, ops.Float(K::blur, 0.0f));
    if (ops.Has(K::sway)) channel(K::sway, Stage::CameraChannel::Sway, ops.Float(K::sway, 0.0f));
    ++m_pc;
    // Under reduced motion the camera lands at once: only a focus pull is
    // still worth waiting for.
    const bool moving = focusMoves || (eases && !m_stage.ReducedMotion());
    if (WaitOn(ops.Arg(K::wait), true) && spec.durationMs > 0 && moving)
        return StartTimer(static_cast<std::uint64_t>(spec.durationMs));
    return Step::Continue;
}

VM::Step VM::ExecuteCameraMove(const Command& cmd, const Operands& ops) {
    const std::string& move = ops.Text(K::move);
    const int durationMs = ops.Has(K::duration) ? std::max(0, ops.Int(K::duration, 0))
                                                : Stage::CameraMoveDefaultMs(move);
    if (!m_stage.PlayCameraMove(move, ops.Text(K::target), ops.Float(K::amount, 1.0f), durationMs, ops.Text(K::ease)))
        PX_LOG_WARN("VM: [camera {}] is not a camera move or its amount is out of range (line {})", move, cmd.line);
    ++m_pc;
    const bool moving = move == "rack-focus" || !m_stage.ReducedMotion();
    if (WaitOn(ops.Arg(K::wait), true) && durationMs > 0 && moving)
        return StartTimer(static_cast<std::uint64_t>(durationMs));
    return Step::Continue;
}

VM::Step VM::ExecuteDepth(const Command& cmd, const Operands& ops) {
    const std::string& target = ops.Text(K::target);
    const float depth = ops.Float(K::value, 0.0f);
    const int durationMs = std::max(0, ops.Int(K::duration, 0));
    if (!m_stage.SetDepth(target, depth, durationMs, ops.Text(K::ease)))
        PX_LOG_WARN("VM: [depth] {} is out of range for {} (line {})", depth, target, cmd.line);
    ++m_pc;
    if (WaitOn(ops.Arg(K::wait), true) && durationMs > 0 && !m_stage.ReducedMotion())
        return StartTimer(static_cast<std::uint64_t>(durationMs));
    return Step::Continue;
}

}  // namespace px::vn
