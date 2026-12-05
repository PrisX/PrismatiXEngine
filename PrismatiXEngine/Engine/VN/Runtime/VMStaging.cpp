// VM: music lists and the music queue, and how a [show] places a character
// (z, facing, the picture's anchor, its own fade time).
#include "Engine/VN/Runtime/VM.h"

#include "Engine/Audio/AudioEngine.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/Support/Logger.h"

#include <algorithm>
#include <cstdlib>

namespace px::vn {

namespace {
using K = OperandKey;
using MusicCue = audio::AudioEngine::MusicCue;

// A cue's own level in 0..1, from the story's `volume` percentage.
float Gain(const Operands& ops) {
    return std::clamp(ops.Float(K::volume, 100.0f), 0.0f, 100.0f) / 100.0f;
}

// The tracks of `queue` (a list of resource references or paths).
std::vector<std::string> QueuePaths(const Operands& ops) {
    std::vector<std::string> paths;
    const Variant* queue = ops.ValueOf(K::queue);
    if (!queue || !queue->AsArray()) return paths;
    for (const Variant& item : *queue->AsArray()) {
        if (const auto* reference = item.TryGet<ResourceRefValue>()) paths.push_back(reference->lastKnownPath);
        else if (const auto* text = item.TryGet<std::string>()) paths.push_back(*text);
    }
    return paths;
}

}  // namespace

void VM::ExecuteBgm(const Operands& ops) {
    const std::string first = Resolve(m_config.bgmDir, ops.Text({K::file, K::value}));
    std::vector<MusicCue> cues{{first, true, {}, {}}};
    for (const auto& path : QueuePaths(ops)) cues.push_back({Resolve(m_config.bgmDir, path), true, {}, {}});
    // Each plays once, the last loops (unless loop=false) between its loop points.
    for (std::size_t index = 0; index + 1 < cues.size(); ++index) cues[index].loop = false;
    MusicCue& last = cues.back();
    last.loop = ops.Text(K::loop) != "false";
    last.loopStart = ops.Text(K::loopStart);
    last.loopEnd = ops.Text(K::loopEnd);
    // The same music already playing plays on: skipping past (or reading
    // again) a line that names it never starts it over.
    const auto now = m_audio.Music();
    if (now.playing && !now.paused && now.cue == cues.front() && cues.size() == 1 && now.queue.empty()) {
        m_currentBgm = first;
        return;
    }
    m_currentBgm = first;
    (void)m_audio.PlayMusic(std::move(cues), ops.Int(K::fade, 0), Gain(ops));
}

void VM::ExecuteBgmControl(const Operands& ops) {
    const std::string& op = ops.Text(K::op);
    if (op == "queue") {
        std::vector<MusicCue> cues;
        for (const auto& path : QueuePaths(ops)) cues.push_back({Resolve(m_config.bgmDir, path), false, {}, {}});
        if (cues.empty()) return;
        MusicCue& last = cues.back();
        last.loop = ops.Text(K::loop) != "false";
        last.loopStart = ops.Text(K::loopStart);
        last.loopEnd = ops.Text(K::loopEnd);
        if (m_currentBgm.empty()) m_currentBgm = cues.front().path;
        m_audio.QueueMusic(std::move(cues));
    } else if (op == "clear") {
        m_audio.ClearMusicQueue();
    } else if (op == "next") {
        if (!m_audio.NextMusic(m_fastForward ? 0 : ops.Int(K::fade, 0)))
            PX_LOG_INFO("VM: [bgm.next] has no queued track to go on to");
    } else if (op == "pause") {
        (void)m_audio.SetMusicPaused(true);
    } else if (op == "resume") {
        (void)m_audio.SetMusicPaused(false);
    }
}

void VM::ApplyCharacterLook(const std::string& name, const Operands& ops, const bool beforePlacing) {
    Stage::CharacterLook look;
    if (const std::string& anchor = ops.Text(K::anchor); !anchor.empty()) {
        char* end = nullptr;
        const float value = std::strtof(anchor.c_str(), &end);
        if (end != anchor.c_str()) look.anchor = value;
    }
    if (!beforePlacing) {
        if (ops.Has(K::z)) look.z = ops.Int(K::z, 0);
        if (const std::string& flip = ops.Text(K::flip); !flip.empty()) look.flip = flip == "true";
        m_stage.SetCharacterFade(name, ops.Int(K::fade, 0));
    }
    m_stage.SetCharacterLook(name, look);
}

}  // namespace px::vn
