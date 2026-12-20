#include "Engine/VN/Runtime/VM.h"

#include "Engine/Audio/AudioEngine.h"
#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/IO/VFS.h"
#include "Engine/VN/Runtime/Backlog.h"
#include "Engine/VN/Runtime/Dialogue.h"
#include "Engine/VN/Runtime/Stage.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Engine/Support/Logger.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>

// Lines of text: [say]/dialogue and narration, [extend], and a script's
// own say, as the VM shows them and records them in the backlog.

namespace px::vn {

namespace {
using K = OperandKey;
}  // namespace

void VM::HandleSay(const Command& cmd, const Operands& ops, const bool recordPlayback) {
    if (m_seenHook) {
        const std::string source = cmd.sourceId.empty()
                                       ? std::to_string(cmd.line)
                                       : cmd.sourceId;
        const std::string operation = cmd.operationId.empty()
                                          ? source
                                          : cmd.operationId;
        m_currentLineSeen = m_seenHook(
            m_program->documentId + ":" + source + ":" + operation);
    }
    const std::string character = ops.Text({K::character_, K::character});
    std::string speaker = ops.Has(K::speaker) ? ops.Text(K::speaker) : m_speaker;
    if (!ops.Has(K::speaker) && !character.empty()) {
        speaker = m_catalog.CharacterDisplayName(character, m_characterLocale);
    }
    if (ops.Has(K::speaker) || !character.empty()) m_speaker = speaker;
    if (ops.Has(K::color)) m_textColor = ops.ColorOr(K::color, m_textColor);

    // The translation first, then the line's inline [if]s, then {…}: a
    // translated line is filled in like the source one.
    std::string text = ShowText(FilterText(ops.Text({K::value, K::text}), ops.Text(K::textId)), cmd);
    // Then the extensions' line filters: what they return is shown and kept.
    if (m_lineFilter) text = m_lineFilter({text, character, ops.Text(K::textId), m_characterLocale, "line"});
    std::string voice = ops.Text(K::voice);
    if (voice.empty()) {
        voice = m_pendingVoice;  // from the preceding [text voice=...] header
    }
    m_pendingVoice.clear();
    if (voice.empty() && !m_voiceDirs.empty()) {
        // Auto-voice convention: <voiceDir><scriptStem>_<line>.{ogg,wav,mp3}
        auto it = m_voiceDirs.find(character.empty() ? speaker : character);
        if (it == m_voiceDirs.end()) it = m_voiceDirs.find(speaker);
        if (it != m_voiceDirs.end() && !it->second.empty()) {
            std::string stem = m_scriptPath;
            if (const std::size_t slash = stem.find_last_of("/\\"); slash != std::string::npos) {
                stem = stem.substr(slash + 1);
            }
            if (const std::size_t dot = stem.rfind('.'); dot != std::string::npos) {
                stem = stem.substr(0, dot);
            }
            std::string dir = it->second;
            if (!dir.empty() && dir.back() != '/') dir += '/';
            const std::string base = dir + stem + "_" + std::to_string(cmd.line);
            for (const char* ext : { ".ogg", ".wav", ".mp3" }) {
                if (m_vfs.Exists(base + ext)) {
                    voice = base + ext;
                    break;
                }
            }
        }
    }
    // Recorded by line ID: Content/Audio/Voice/<line ID>.ogg, or the
    // language's own set beside it (prismatix voice script names the files).
    if (voice.empty()) voice = LineVoice(ops.Text(K::textId));
    const int speed = ops.Has(K::speed) ? ops.Int(K::speed, m_textSpeed) : m_textSpeed;

    const Operand* effect = ops.Arg(K::effect);
    // Story [extend]: the line goes on in the message on screen, which keeps
    // its speaker, colours and face. Without a message it is an ordinary line.
    const bool extend = ops.Has(K::extend) && !ops.TextIs(K::extend, operand::kFalse) &&
                        (m_dialogue.Active() || (m_seeking && m_pendingLine));
    // Automatic direction: the speaker comes into focus (narration takes it
    // away); an [extend] keeps its speaker, and `@name[direction=off]`
    // leaves the focus where it is.
    if (!extend) m_stage.SetSpeaker(character, ops.Text(K::direction) == "off");
    PendingLine line{speaker, text, speed, m_textColor, m_outlineColor, voice,
                     effect ? ops.Text(effect) : m_textEffect, character, ops.Text(K::face), extend};
    const std::size_t shownBefore = extend ? m_dialogue.State().fullText.size() : 0;
    // Lines a seek passes are never shown: only the last one before the
    // target is. Laying out every passed line (one string per glyph) was most
    // of the time a seek through a long scene took.
    if (m_seeking && m_seekTargetPc) {
        // An [extend] after a passed line goes on in that pending line, as
        // a part of its own: the passed part's [w] holds and [nw] are done.
        if (extend && m_pendingLine) m_pendingLine->extensions.push_back({text, speed, voice});
        else m_pendingLine = std::move(line);
    } else {
        m_pendingLine.reset();
        PresentLine(line);
    }
    if (recordPlayback && !m_skipBacklogOnce) {
        // Use the dialogue's cleaned text: inline tags like {w=300} are
        // stripped. An [extend] line records the text it adds, marked as
        // going on in the entry before it; the backlog shows them as one.
        const std::string& shown = m_dialogue.State().fullText;
        m_backlog.Push(extend ? m_dialogue.State().speaker : speaker,
                       extend ? shown.substr(std::min(shownBefore, shown.size())) : shown, voice, false,
                       cmd.sourceId, cmd.operationId, 0, extend);
    }
    m_skipBacklogOnce = false;
    if (recordPlayback && !voice.empty()) {
        if (m_fastForward) m_audio.StopVoice();
        else m_audio.PlayVoice(Resolve(m_config.voiceDir, voice));
    }
}

std::string VM::LineVoice(const std::string& textId) const {
    // Line IDs are file-name safe ([A-Za-z0-9._-]); anything else is not looked up.
    if (textId.empty() || textId.size() > 128 ||
        !std::ranges::all_of(textId, [](const unsigned char c) {
            return std::isalnum(c) || c == '.' || c == '_' || c == '-';
        }) || textId.front() == '.')
        return {};
    std::string dir = m_config.voiceDir;
    if (!dir.empty() && dir.back() != '/') dir += '/';
    const auto find = [&](const std::string& base) -> std::string {
        for (const char* ext : {".ogg", ".opus", ".wav", ".mp3"})
            if (m_vfs.Exists(base + ext)) return base + ext;
        return {};
    };
    if (!m_characterLocale.empty() && m_characterLocale.find('/') == std::string::npos &&
        m_characterLocale.find('.') == std::string::npos)
        if (auto own = find(dir + m_characterLocale + "/" + textId); !own.empty()) return own;
    return find(dir + textId);
}

void VM::PresentLine(const PendingLine& line) {
    if (line.extend && m_dialogue.Active()) {
        m_dialogue.Extend(line.text, line.speed, line.voice);
    } else {
        m_dialogue.SetText(line.speaker, line.text, line.speed, line.textColor, line.outlineColor,
                           line.voice, line.effect);
        m_dialogue.SetFace(line.character, line.face);
    }
    // The [extend] lines a seek passed after it: each goes on in the
    // message as it would have, the ones before shown in full.
    for (const auto& part : line.extensions) m_dialogue.Extend(part.text, part.speed, part.voice);
}

void VM::PresentPendingLine() {
    if (!m_pendingLine) return;
    const PendingLine line = std::move(*m_pendingLine);
    m_pendingLine.reset();
    PresentLine(line);
}

Status VM::PresentScriptSay(const Command& command) {
    // Each condition says what is missing, so a failing ctx.session.say names it.
    std::string problem;
    if (command.type != "say") problem = "the command is not a say line";
    else if (command.sourceId.empty() || command.operationId.empty())
        problem = "the Story command that says it has no stable source and operation ids "
                  "(it must run from a compiled Story, not from an event listener or a test without ids)";
    else if (m_program->documentId.empty())
        problem = "no compiled Story is loaded (its documentId is empty)";
    else if (!command.Has("text") && !command.Has("value"))
        problem = "the line has no text";
    else if (m_seeking)
        problem = "the Story is seeking (a jump in the Preview or a load is placing it); say again after it";
    // Inside its command's handler before its first await the state is still
    // the one the Story came from (the choice just picked, a timer, a click).
    else if (!m_inExtensionCommand && m_state != VMState::Running &&
             m_state != VMState::WaitingExternal && m_state != VMState::WaitingClick)
        problem = "the Story is not running or waiting on the command (it is at a choice, a timed wait, "
                  "a video, paused or finished)";
    if (!problem.empty()) {
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXVM7602",
            .category = "VN.Runtime",
            .message = "Script say cannot show its line: " + problem};
        ApplyDiagnosticSource(diagnostic, command);
        diag::Emit(diagnostic);
        return Status::Fail(std::move(diagnostic));
    }
    // A script line is not part of the program: link it on its own.
    const LinkedCommand linked(command);
    HandleSay(command, linked.View(command));
    return Status::Ok();
}

}  // namespace px::vn
