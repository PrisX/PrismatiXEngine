#include "Engine/VN/Runtime/StageInternal.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Graphics/AssetCache.h"

#include <cmath>

namespace px::vn {

using namespace stage_detail;

Status Stage::PlayMotion(std::string path, const double speed,
                         const bool awaiting) {
    if (!path.ends_with(".pxmotion") || !std::isfinite(speed) ||
        speed <= 0.0 || speed > 16.0) {
        return Status::Fail(StageRestoreError(
            "PXSTAGE7520", "Stage motion path or speed is invalid", path));
    }
    const auto text = m_assets.ReadTextAsset(path);
    if (!text) return Status::Fail(StageRestoreError(
        "PXSTAGE7521", "Stage motion descriptor is unavailable", path));
    auto parsed = sdk::ParseMotion(*text, path);
    if (!parsed.Valid()) return Status::Fail(StageRestoreError(
        "PXSTAGE7522", "Stage motion descriptor is invalid", path));
    if (awaiting && parsed.clip->loop) return Status::Fail(StageRestoreError(
        "PXSTAGE7523", "Looping Stage motion cannot be awaited", path));
    const auto images = sdk::MotionDependencies(*parsed.clip);
    const auto audio = sdk::MotionAudioDependencies(*parsed.clip);
    for (const auto& dependency : images)
        if (!m_assets.ResourceExists(dependency))
            return Status::Fail(StageRestoreError(
                "PXSTAGE7524", "Stage motion image is missing", dependency));
    for (const auto& dependency : audio)
        if (!m_assets.ResourceExists(dependency))
            return Status::Fail(StageRestoreError(
                "PXSTAGE7525", "Stage motion audio is missing", dependency));
    auto next = std::make_unique<MotionPlayback>(
        std::move(path), std::move(*parsed.clip));
    next->speed = speed;
    next->awaiting = awaiting;
    StopMotion();
    if (!images.empty()) {
        std::vector<graphics::AssetPreloadRequest> requests;
        requests.reserve(images.size());
        for (const auto& image : images)
            requests.push_back({image, graphics::AssetPreloadPriority::Critical});
        next->preloadBatch = m_assets.BeginTexturePreload(std::move(requests));
    } else {
        next->ready = true;
    }
    m_motion = std::move(next);
    return Status::Ok();
}

void Stage::StopMotion() {
    if (!m_motion) return;
    const bool awaiting = m_motion->awaiting;
    if (m_motion->preloadBatch)
        (void)m_assets.CancelTexturePreload(m_motion->preloadBatch);
    m_motion.reset();
    if (awaiting && m_motionFinished) m_motionFinished();
}

void Stage::SetMotionCallbacks(
    std::function<void(const sdk::MotionAudioMarker&)> marker,
    std::function<void()> finished) {
    m_motionMarker = std::move(marker);
    m_motionFinished = std::move(finished);
}

bool Stage::MotionPlaying() const {
    return m_motion && m_motion->playing;
}

void Stage::EmitMotionMarkers(const double from, const double to,
                              const bool includeStart) {
    if (!m_motion || !m_motionMarker || m_motion->clip.markers.empty() ||
        to < from) return;
    const auto& clip = m_motion->clip;
    const auto lastCycle = clip.loop
        ? static_cast<std::uint64_t>(std::floor(to / clip.duration)) : 0;
    const auto startCycle = clip.loop
        ? static_cast<std::uint64_t>(std::floor(from / clip.duration)) : 0;
    const auto firstCycle = lastCycle > startCycle + 64
        ? lastCycle - 64 : startCycle;
    std::size_t emitted = 0;
    for (auto cycle = firstCycle; cycle <= lastCycle; ++cycle) {
        const auto base = static_cast<double>(cycle) * clip.duration;
        for (const auto& marker : clip.markers) {
            const auto at = base + marker.time;
            if ((at > from || (includeStart && at == from)) && at <= to) {
                m_motionMarker(marker);
                if (++emitted >= 256) return;
            }
        }
    }
}

void Stage::UpdateMotion(const float dt) {
    if (!m_motion || !m_motion->playing || !std::isfinite(dt) || dt <= 0.0f)
        return;
    auto& motion = *m_motion;
    if (!motion.ready) {
        const auto progress =
            m_assets.TexturePreloadProgress(motion.preloadBatch);
        if (!progress.valid || progress.failed != 0 ||
            progress.cancelled != 0) {
            diag::Emit(StageRestoreError(
                "PXSTAGE7526", "Stage motion image preload failed",
                motion.path));
            StopMotion();
            return;
        }
        if (!progress.Finished()) return;
        motion.ready = true;
    }
    const double from = motion.position;
    const double next = from + static_cast<double>(dt) * motion.speed;
    if (!std::isfinite(next)) return;
    if (motion.clip.loop && next / motion.clip.duration > 1'000'000.0) {
        motion.position = std::fmod(next, motion.clip.duration);
        motion.sampler.Seek(motion.position);
        motion.startMarkersPending = false;
        return;
    }
    const bool complete = !motion.clip.loop && next >= motion.clip.duration;
    const double endpoint = complete ? motion.clip.duration : next;
    EmitMotionMarkers(from, endpoint, motion.startMarkersPending);
    motion.position = motion.clip.loop
        ? std::fmod(endpoint, motion.clip.duration) : endpoint;
    motion.sampler.Seek(motion.position);
    motion.startMarkersPending = false;
    if (complete) {
        motion.playing = false;
        const bool awaiting = motion.awaiting;
        motion.awaiting = false;
        if (awaiting && m_motionFinished) m_motionFinished();
    }
}

}  // namespace px::vn
