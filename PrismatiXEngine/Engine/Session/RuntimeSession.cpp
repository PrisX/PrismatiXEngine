#include "Engine/Session/RuntimeSession.h"
#include "Engine/Session/RuntimeAssetResolver.h"
#include "Engine/Session/RuntimeIrAdapter.h"
#include "Engine/SDK/RuntimeIr.h"
#include "Engine/SDK/RuntimeIrView.h"

#include "Engine/Diagnostics/Diagnostic.h"
#include "Engine/Diagnostics/FrameProfiler.h"
#include "Engine/Core/JobSystem.h"
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <type_traits>

#include <nlohmann/json.hpp>

namespace px {
namespace {

// Story [effect id amount=0.8] / [transition effect=id softness=0.2]: the
// build writes the uniforms as JSON {"name": [components]}.
std::optional<graphics::CustomEffectNamedParameters> EffectParameters(
    const vn::Command& command) {
    graphics::CustomEffectNamedParameters parameters;
    const std::string text = command.Get("params");
    if (text.empty()) return parameters;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) return std::nullopt;
    for (const auto& [name, value] : json.items()) {
        if (!value.is_array() || value.empty() || value.size() > 4) return std::nullopt;
        std::vector<float> components;
        for (const auto& component : value) {
            if (!component.is_number()) return std::nullopt;
            components.push_back(component.get<float>());
        }
        parameters.emplace(name, std::move(components));
    }
    return parameters;
}

Status RestoreFailure(std::string message, std::string details = {}) {
    diag::Diagnostic diagnostic{.severity = diag::Severity::Error,
                                .code = "PXRUNTIME7301",
                                .category = "Runtime.Session",
                                .message = std::move(message),
                                .details = std::move(details)};
    diag::Emit(diagnostic);
    return Status::Fail(std::move(diagnostic));
}

bool CommandBool(const vn::Command& command, std::string_view name, bool fallback = false) {
    if (const Variant* value = command.FindTyped(name)) {
        if (const auto* boolean = value->TryGet<bool>()) return *boolean;
    }
    const std::string text = command.Get(name);
    if (text.empty()) return fallback;
    return text == "true" || text == "1" || text == "yes";
}

double CommandNumber(const vn::Command& command, std::string_view name, double fallback) {
    if (const Variant* value = command.FindTyped(name)) {
        if (const auto* number = value->TryGet<double>()) return *number;
        if (const auto* integer = value->TryGet<std::int64_t>()) return static_cast<double>(*integer);
    }
    try { return std::stod(command.Get(name)); } catch (...) { return fallback; }
}

std::string ResourcePath(const vn::Command& command, std::string_view name) {
    if (const Variant* value = command.FindTyped(name)) {
        if (const auto* reference = value->TryGet<ResourceRefValue>()) return reference->lastKnownPath;
    }
    return command.Get(name);
}

}  // namespace

RuntimeSession::RuntimeSession(Services services)
    : m_services(services),
      m_commands(services.commands ? services.commands
                                   : std::make_shared<vn::CommandRegistry>()),
      m_stage(services.renderer, services.assets),
      m_vm(services.vfs, services.audio, m_stage, m_dialogue, m_variables, m_backlog) {
    m_vm.SetCommandRegistry(m_commands.get());
    m_vm.SetCommandExecutionContext({.runtimeSession = this});
    m_routes.SetTransitionDriver({
        .play = [&renderer = services.renderer](const ui::RouteTransition& transition) {
            return renderer.PlayScreenEffect(transition.preset,
                                             transition.durationSeconds,
                                             nullptr, true);
        },
        .playing = [&renderer = services.renderer](const ui::RouteTransitionHandle handle) {
            return renderer.ScreenEffectPlaying(handle);
        },
        .stop = [&renderer = services.renderer](const ui::RouteTransitionHandle handle) {
            return renderer.StopScreenEffect(handle);
        },
        .cancel = [&renderer = services.renderer](const ui::RouteTransitionHandle handle) {
            return renderer.CancelScreenEffect(handle);
        }});
    for (auto& preset : animation::OfficialPresets()) (void)m_timeline.Register(std::move(preset));
    for (const auto& id : services.renderer.CustomEffectIds()) {
        if (services.renderer.CustomEffectTarget(id) != "stage") continue;
        animation::AnimationClip clip;
        clip.id = Uuid::FromName("PrismatiX.CustomEffect." + id);
        clip.name = "Screen/" + id;
        clip.duration = 0.5f;
        clip.tracks.push_back(
            {{animation::TargetKind::Shader, "$selection", id},
             {{0.0f, Variant(0.0), animation::Curve::Linear},
              {clip.duration, Variant(1.0), animation::Curve::EaseOut}}});
        (void)m_timeline.Register(std::move(clip));
    }
    m_timeline.SetApply([this](const animation::TrackBinding& binding,
                              const Variant& value) -> Status {
        if (binding.kind == animation::TargetKind::Stage ||
            binding.kind == animation::TargetKind::Camera) {
            const std::string target = binding.kind == animation::TargetKind::Camera
                                           ? "$camera"
                                           : binding.target;
            if (m_stage.ApplyAnimationProperty(target, binding.property, value)) {
                return Status::Ok();
            }
            diag::Diagnostic diagnostic{.severity=diag::Severity::Error,
                                        .code="PXRUNTIME7302",
                                        .category="Runtime.Animation",
                                        .message="Animation track cannot bind to stage property",
                                        .details=target+"."+binding.property};
            return Status::Fail(std::move(diagnostic));
        }
        if (binding.kind == animation::TargetKind::Audio) {
            const auto number = [&]() -> std::optional<double> {
                if (const auto* valueNumber = value.TryGet<double>()) return *valueNumber;
                if (const auto* integer = value.TryGet<std::int64_t>()) return static_cast<double>(*integer);
                return std::nullopt;
            }();
            if (!number) return RestoreFailure("Audio animation value must be numeric", binding.property);
            const int volume = static_cast<int>(std::clamp(*number <= 1.0 ? *number * 128.0 : *number, 0.0, 128.0));
            if (binding.target == "main")
                m_services.audio.SetMainVolume(volume);
            else if (binding.target == "music")
                m_services.audio.SetBGMVolume(volume);
            else if (binding.target == "voice")
                m_services.audio.SetVoiceVolume(volume);
            else if (binding.target == "sfx")
                m_services.audio.SetSEVolume(volume);
            else if (binding.target == "ambience")
                m_services.audio.SetAmbienceVolume(volume);
            else
                return RestoreFailure("Unknown audio animation bus", binding.target);
            return Status::Ok();
        }
        if(binding.kind==animation::TargetKind::Shader&&m_stage.ApplyAnimationProperty("$camera",binding.property,value))return Status::Ok();
        if(const auto found=m_animationHandlers.find(binding.kind);found!=m_animationHandlers.end())return found->second(binding,value);
        return RestoreFailure("Animation target has no runtime binding",binding.target+"."+binding.property);
    });
    m_timeline.SetCompletion([this](const animation::PlaybackHandle handle, bool) {
        if (m_awaitingTimeline && *m_awaitingTimeline == handle) {
            m_awaitingTimeline.reset();
            m_externalResumePending = true;
        }
    });
    m_stage.SetMotionCallbacks(
        [this](const sdk::MotionAudioMarker& marker) {
            if (marker.bus == sdk::MotionAudioBus::Voice)
                m_services.audio.PlayVoice(marker.audio);
            else
                m_services.audio.PlaySE(marker.audio);
        },
        [this] {
            if (m_awaitingStageMotion) {
                m_awaitingStageMotion = false;
                m_externalResumePending = true;
            }
        });
    m_vm.SetCommandHook([this](const vn::Command& command) { return ExecuteCommand(command); });
    m_vm.SetDiagnosticSourceResolver(
        [this](diag::Diagnostic& diagnostic, const vn::Command& command) {
            if (!EnsureSourceMapLoaded() || !m_sourceMap ||
                m_sourceMap->documentId != m_vm.CurrentDocumentId() ||
                command.operationId.empty()) {
                return;
            }
            const auto* mapping = m_sourceMap->Find(command.operationId);
            if (!mapping || mapping->sourceId != command.sourceId) return;
            diagnostic.source.path = mapping->sourceUri;
            diagnostic.source.resourceId = mapping->sourceId;
            diagnostic.source.nodeId = mapping->sourceId;
            diagnostic.source.line = static_cast<int>(mapping->startLine);
            diagnostic.source.column = static_cast<int>(mapping->startColumn);
            diagnostic.source.endLine = static_cast<int>(mapping->endLine);
            diagnostic.source.endColumn = static_cast<int>(mapping->endColumn);
            diagnostic.operationId = mapping->operationId;
            diagnostic.documentId = m_sourceMap->documentId;
            diagnostic.sourceId = mapping->sourceId;
        });
}

const sdk::SourceMapMapping* RuntimeSession::SourceMapping(
    const std::string_view operationId) {
    if (operationId.empty() || !EnsureSourceMapLoaded() || !m_sourceMap ||
        m_sourceMap->documentId != m_vm.CurrentDocumentId())
        return nullptr;
    return m_sourceMap->Find(operationId);
}

bool RuntimeSession::EnsureSourceMapLoaded() {
    if (m_sourceMap) return true;
    if (m_sourceMapPath.empty()) return false;
    const std::string expectedDocumentId = m_deferredSourceMapDocumentId;
    const std::string sourcePath = m_sourceMapPath;
    if (!LoadSourceMap(sourcePath) || !m_sourceMap) return false;
    if (!expectedDocumentId.empty() &&
        m_sourceMap->documentId != expectedDocumentId) {
        m_sourceMap.reset();
        m_deferredSourceMapDocumentId = expectedDocumentId;
        return false;
    }
    return true;
}

Status RuntimeSession::LoadSourceMap(const std::string& sourcePath) {
    // Read as bytes and parsed in place: a text copy would double the peak.
    const auto text = m_services.vfs.Read(sourcePath);
    if (!text) {
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXRUNTIME7322",
            .category = "Runtime.SourceMap",
            .message = "Published source map could not be read",
            .details = sourcePath};
        diagnostic.source.path = sourcePath;
        diag::Emit(diagnostic);
        return Status::Fail(std::move(diagnostic));
    }
    return SetSourceMapText(
        std::string_view(reinterpret_cast<const char*>(text->data()), text->size()), sourcePath);
}

Status RuntimeSession::SetSourceMapText(const std::string_view text,
                                        const std::string& sourcePath) {
    auto parsed = sdk::ParseSourceMap(text);
    if (!parsed.Valid()) {
        std::vector<diag::Diagnostic> diagnostics;
        diagnostics.reserve(parsed.diagnostics.size());
        for (const auto& issue : parsed.diagnostics) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Error,
                .code = issue.code,
                .category = "Runtime.SourceMap",
                .message = issue.message,
                .details = "mapping " + std::to_string(issue.mappingIndex)};
            diagnostic.source.path = sourcePath;
            diagnostics.push_back(std::move(diagnostic));
        }
        for (const auto& diagnostic : diagnostics) diag::Emit(diagnostic);
        return Status::Fail(std::move(diagnostics));
    }
    m_sourceMap = std::move(parsed.document);
    m_sourceMapPath = sourcePath;
    m_deferredSourceMapDocumentId.clear();
    return Status::Ok();
}

Result<animation::PlaybackHandle> RuntimeSession::PlayAnimationAsset(
    const std::string& path,const bool await,const float speed){
    std::vector<std::string> stack;
    auto loaded=LoadAnimationAssetRecursive(path,std::nullopt,stack);
    if(!loaded)return Result<animation::PlaybackHandle>::Failure(loaded.Diagnostics());
    const auto handle = m_timeline.Play(loaded.Value(), await, speed);
    if (!handle)
        return Result<animation::PlaybackHandle>::Failure(
            RestoreFailure("Animation clip could not be played", path).Diagnostics());
    return Result<animation::PlaybackHandle>::Success(handle);
}

Result<animation::PlaybackHandle> RuntimeSession::PlayTimelineAsset(
    const std::string& path,const bool await,const float speed){
    if (!path.ends_with(".pxtimeline"))
        return Result<animation::PlaybackHandle>::Failure(
            RestoreFailure("Timeline asset must use the .pxtimeline extension", path).Diagnostics());
    return PlayAnimationAsset(path,await,speed);
}

Result<animation::PlaybackHandle> RuntimeSession::PlayTimelineText(
    const std::string_view text,const std::string& sourcePath,
    const bool await,const float speed){
    auto parsed=animation::ParseTimeline(text,sourcePath);
    if(!parsed)return Result<animation::PlaybackHandle>::Failure(parsed.Diagnostics());
    animation::TimelineDocument document=parsed.TakeValue();
    std::vector<std::string> stack{sourcePath};
    for(const auto& nested:document.nestedClips){
        resource::ResourceId nestedId=nested.clip.id;
        if(!nested.clip.lastKnownPath.empty()){
            auto loaded=LoadAnimationAssetRecursive(nested.clip.lastKnownPath,
                nested.clip.id.Empty()?std::nullopt:std::optional<resource::ResourceId>{nested.clip.id},stack);
            if(!loaded)return Result<animation::PlaybackHandle>::Failure(loaded.Diagnostics());
            nestedId=loaded.Value();
        }else if(nestedId.Empty()||!m_timeline.Find(nestedId)){
            return Result<animation::PlaybackHandle>::Failure(
                RestoreFailure("Nested animation resource has no resolvable path or registered id",sourcePath).Diagnostics());
        }
        document.clip.nested.push_back({nested.start,nestedId,nested.speed});
    }
    const auto id=document.clip.id;
    const Status registered=m_timeline.RegisterOrReplace(std::move(document.clip));
    if(!registered)return Result<animation::PlaybackHandle>::Failure(registered.Diagnostics());
    const auto handle=m_timeline.Play(id,await,speed);
    if(!handle)return Result<animation::PlaybackHandle>::Failure(
        RestoreFailure("Timeline could not be played",sourcePath).Diagnostics());
    return Result<animation::PlaybackHandle>::Success(handle);
}

Result<resource::ResourceId> RuntimeSession::LoadAnimationAsset(
    const std::string& path) {
    std::vector<std::string> stack;
    return LoadAnimationAssetRecursive(path, std::nullopt, stack);
}

Result<resource::ResourceId> RuntimeSession::LoadAnimationAssetRecursive(
    const std::string& path,
    const std::optional<resource::ResourceId> expectedId,
    std::vector<std::string>& stack){
    if(expectedId&&m_timeline.Find(*expectedId))
        return Result<resource::ResourceId>::Success(*expectedId);
    if(std::ranges::find(stack,path)!=stack.end())
        return Result<resource::ResourceId>::Failure(
            RestoreFailure("Nested animation resource cycle detected",path).Diagnostics());
    const auto source=m_services.vfs.ReadText(path);
    if(!source)return Result<resource::ResourceId>::Failure(
        RestoreFailure("Animation asset could not be read",path).Diagnostics());
    stack.push_back(path);
    const auto pop=[&]{stack.pop_back();};
    if(path.ends_with(".pxtimeline")){
        auto parsed=animation::ParseTimeline(*source,path);
        if(!parsed){pop();return Result<resource::ResourceId>::Failure(parsed.Diagnostics());}
        animation::TimelineDocument document=parsed.TakeValue();
        if(expectedId)document.clip.id=*expectedId;
        if(m_timeline.Find(document.clip.id)){const auto id=document.clip.id;pop();return Result<resource::ResourceId>::Success(id);}
        for(const auto& nested:document.nestedClips){
            resource::ResourceId nestedId=nested.clip.id;
            if(!nested.clip.lastKnownPath.empty()){
                auto loaded=LoadAnimationAssetRecursive(nested.clip.lastKnownPath,
                    nested.clip.id.Empty()?std::nullopt:std::optional<resource::ResourceId>{nested.clip.id},stack);
                if(!loaded){pop();return Result<resource::ResourceId>::Failure(loaded.Diagnostics());}
                nestedId=loaded.Value();
            }else if(nestedId.Empty()||!m_timeline.Find(nestedId)){
                pop();return Result<resource::ResourceId>::Failure(
                    RestoreFailure("Nested animation resource has no resolvable path or registered id",path).Diagnostics());
            }
            document.clip.nested.push_back({nested.start,nestedId,nested.speed});
        }
        const auto id=document.clip.id;
        const Status registered=m_timeline.Register(std::move(document.clip));
        pop();
        return registered?Result<resource::ResourceId>::Success(id)
                         :Result<resource::ResourceId>::Failure(registered.Diagnostics());
    }
    auto parsed=animation::ParseAnimationClip(*source,path);
    if(!parsed){pop();return Result<resource::ResourceId>::Failure(parsed.Diagnostics());}
    animation::AnimationClip clip=parsed.TakeValue();
    if(expectedId)clip.id=*expectedId;
    const auto id=clip.id;
    if(!m_timeline.Find(id)){
        const Status registered=m_timeline.Register(std::move(clip));
        if(!registered){pop();return Result<resource::ResourceId>::Failure(registered.Diagnostics());}
    }
    pop();return Result<resource::ResourceId>::Success(id);
}

bool RuntimeSession::ExecuteCommand(const vn::Command& command) {
    // Commands from a linked program carry their opcode; a host may still
    // hand over one it built itself.
    const vn::CommandOpcode opcode = command.opcode != vn::CommandOpcode::None
                                         ? command.opcode
                                         : vn::CommandRegistry::BuiltinOpcode(command.type);
    using enum vn::CommandOpcode;
    if (opcode == StageMotion) {
        const bool await = CommandBool(command, "await");
        const Status played = m_stage.PlayMotion(
            ResourcePath(command, "path"), CommandNumber(command, "speed", 1.0),
            await);
        if (!played) {
            for (const auto& diagnostic : played.Diagnostics()) diag::Emit(diagnostic);
        } else if (await) {
            m_awaitingStageMotion = true;
            m_vm.WaitExternal();
        }
        return true;
    }
    if (opcode == StageMotionStop) {
        m_stage.StopMotion();
        return true;
    }
    if (opcode == Ambience) {
        const std::string path = ResourcePath(command, "file");
        if (!path.empty()) {
            m_services.audio.PlayAmbience(path, CommandBool(command, "loop", true),
                static_cast<int>(CommandNumber(command, "fade", 0.0)),
                static_cast<float>(std::clamp(CommandNumber(command, "volume", 100.0), 0.0, 100.0) / 100.0),
                command.Get("loopStart"), command.Get("loopEnd"));
        }
        return true;
    }
    if (opcode == StopAmbience) {
        m_services.audio.StopAmbience(static_cast<int>(CommandNumber(command, "fade", 0.0)));
        return true;
    }
    if (opcode == Route) {
        const std::string route = command.Get("route");
        const std::string operation = command.Get("operation", "replace");
        Status status;
        if (operation == "push") status = m_routes.Push(route);
        else if (operation == "modal") status = m_routes.ShowModal(route);
        else if (operation == "back") status = m_routes.Back();
        else status = m_routes.Replace(route);
        if (!status) for (const auto& diagnostic : status.Diagnostics()) diag::Emit(diagnostic);
        return true;
    }
    if (opcode == Animation) {
        const std::string path = ResourcePath(command, "clip");
        const bool await = CommandBool(command, "await");
        auto played=PlayAnimationAsset(path,await,static_cast<float>(CommandNumber(command,"speed",1.0)));
        if(!played){for(const auto& diagnostic:played.Diagnostics())diag::Emit(diagnostic);}
        else if (await) {
            m_awaitingTimeline = played.Value();
            m_vm.WaitExternal();
        }
        return true;
    }
    if (opcode == ScreenTransition) {
        // A whole-screen transition from the last presented frame. Commands
        // before it in the same step change the Stage without being shown,
        // which is the Artemis/KiriKiri "trans" model.
        const double milliseconds = CommandNumber(command, "time", 500.0);
        // Skipping, seeking and `none` land on the end state at once.
        if (milliseconds <= 0.0 || m_vm.FastForward() || m_vm.Seeking() || m_landOnEndState ||
            command.Get("style") == "none") return true;
        const float seconds = static_cast<float>(milliseconds / 1000.0);
        const std::string effect = command.Get("effect");
        const auto parameters = EffectParameters(command);
        if (!effect.empty() && !parameters)
            (void)RestoreFailure("Transition effect parameters are invalid", effect);
        graphics::ScreenTransitionSpec spec;
        spec.style = command.Get("style", "dissolve");
        spec.seconds = seconds;
        if (const std::string hex = command.Get("color"); hex.size() == 6) {
            const auto channel = [&hex](const std::size_t at) {
                return static_cast<std::uint8_t>(std::strtoul(hex.substr(at, 2).c_str(), nullptr, 16));
            };
            spec.color = {channel(0), channel(2), channel(4), 255};
        }
        spec.holdSeconds = static_cast<float>(CommandNumber(command, "hold", 0.0) / 1000.0);
        spec.rulePath = ResourcePath(command, "rule");
        spec.pattern = command.Get("pattern");
        spec.softness = static_cast<float>(CommandNumber(command, "softness", 0.25));
        spec.reverse = CommandBool(command, "reverse");
        // effect=: a project transition shader between the two frames.
        graphics::ScreenEffectHandle handle = 0;
        if (effect.empty()) {
            handle = m_services.renderer.PlayScreenTransition(spec);
        } else {
            handle = m_services.renderer.PlayScreenEffect(
                effect, seconds, parameters && !parameters->empty() ? &*parameters : nullptr);
            if (handle == 0) (void)RestoreFailure("Transition effect could not play", effect);
        }
        HoldTransitionForImages(handle);
        // The duration is Story timing even when the renderer cannot play it;
        // a transition slowed by a long frame also holds the Story until done.
        if (CommandBool(command, "wait", true))
            m_vm.WaitFor(static_cast<std::uint64_t>(milliseconds),
                         [&renderer = m_services.renderer, handle] {
                             return handle != 0 && renderer.ScreenEffectPlaying(handle);
                         });
        return true;
    }
    if (opcode == ScreenEffect && command.Get("preset") == "tone") {
        // Whole-screen tone (Artemis colortone): evening, night, sepia,
        // memory, gray, a colour, or none, fading over `duration` (800 ms).
        const std::string mode = command.Get("mode", command.Has("color") ? "tint" : "none");
        Color color{255, 255, 255, 255};
        if (const std::string hex = command.Get("color"); hex.size() == 6) {
            const auto channel = [&hex](const std::size_t at) {
                return static_cast<std::uint8_t>(std::strtoul(hex.substr(at, 2).c_str(), nullptr, 16));
            };
            color = {channel(0), channel(2), channel(4), 255};
        }
        m_stage.SetTone(mode, color, static_cast<float>(CommandNumber(command, "amount", 1.0)),
                        static_cast<int>(CommandNumber(command, "duration", 800.0)));
        return true;
    }
    if (opcode == ScreenEffect && command.Get("preset") == "flash" &&
        command.Has("color")) {
        // A coloured flash: `color` is RRGGBB, `alpha` the peak 0..1, `duration`
        // the whole rise-and-fall in milliseconds and `loop` the repeat count.
        // Over when skipping or seeking: its end state is no flash.
        if (m_vm.FastForward() || m_vm.Seeking()) return true;
        const std::string hex = command.Get("color");
        Color color{255, 255, 255, 255};
        if (hex.size() == 6 || (hex.size() == 7 && hex[0] == '#')) {
            const std::size_t offset = hex.size() - 6;
            const auto channel = [&](const std::size_t index) {
                return static_cast<std::uint8_t>(std::strtoul(
                    hex.substr(offset + index * 2, 2).c_str(), nullptr, 16));
            };
            color = {channel(0), channel(1), channel(2), 255};
        }
        const int halfMs = std::max(1, static_cast<int>(CommandNumber(command, "duration", 200.0)) / 2);
        m_stage.Flash(color, static_cast<float>(CommandNumber(command, "alpha", 1.0)), halfMs,
                      static_cast<int>(CommandNumber(command, "loop", 1.0)));
        return true;
    }
    if (opcode == ScreenEffect && command.Get("preset") == "none") {
        // [effect none]: the project Stage effect goes away.
        m_stage.ClearCustomEffect();
        return true;
    }
    if (opcode == ScreenEffect) {
        const std::string preset = command.Get("preset");
        if (m_services.renderer.HasCustomEffect(preset, "stage")) {
            // A project Stage effect starts from nothing with the authored
            // uniforms; its clip then brings the progress up to 1.
            const auto parameters = EffectParameters(command);
            if (!parameters || !m_stage.SetCustomEffect(preset, 0.0f, *parameters))
                (void)RestoreFailure("Stage effect parameters are invalid", preset);
        }
        const animation::AnimationClip* selected = nullptr;
        for (const auto& [_, clip] : m_timeline.RegisteredClips()) {
            if (clip.name == preset || clip.name == "Screen/" + preset) { selected = &clip; break; }
        }
        if (!selected) {
            (void)RestoreFailure("Unknown screen effect preset", preset);
            return true;
        }
        float speed = 1.0f;
        const double durationMs = CommandNumber(command, "duration", 0.0);
        if (durationMs > 0.0 && selected->duration > 0.0f)
            speed = selected->duration / static_cast<float>(durationMs / 1000.0);
        // A seek lands the clip at its end at once (a looping one keeps playing).
        if (m_vm.Seeking() && !selected->loop) {
            if (const auto handle = m_timeline.Play(selected->id, false, speed)) (void)m_timeline.Finish(handle);
            return true;
        }
        const bool await = CommandBool(command, "await");
        const auto handle = m_timeline.Play(selected->id, await, speed);
        if (await && handle) { m_awaitingTimeline = handle; m_vm.WaitExternal(); }
        return true;
    }
    return m_extensionCommandHandler ? m_extensionCommandHandler(command) : false;
}

bool RuntimeSession::StartScenario(const std::string& scriptPath, const bool resetVariables) {
    m_runtimeProgramIdentity.reset();
    m_awaitingStageMotion = false;
    m_awaitingTimeline.reset();
    m_externalResumePending = false;
    m_stage.ClearAll();
    m_dialogue.Clear();
    m_backlog.Clear();
    if (resetVariables) m_variables.Reset(false);
    return m_vm.LoadScript(scriptPath);
}

bool RuntimeSession::StartScenarioText(const std::string_view text,
                                       const std::string& scriptPath,
                                       const bool resetVariables) {
    m_runtimeProgramIdentity.reset();
    m_awaitingStageMotion = false;
    m_awaitingTimeline.reset();
    m_externalResumePending = false;
    m_stage.ClearAll();
    m_dialogue.Clear();
    m_backlog.Clear();
    if (resetVariables) m_variables.Reset(false);
    return m_vm.LoadScenarioText(text, scriptPath);
}

bool RuntimeSession::StartRuntimeIr(const std::string& sourcePath,
                                    const bool resetVariables) {
    auto program = PrepareRuntimeIr(sourcePath);
    return StartPreparedRuntimeIr(std::move(program), sourcePath,
                                  resetVariables);
}

bool RuntimeSession::StartPreparedRuntimeIr(
    std::shared_ptr<const vn::Program> program,
    const std::string& sourcePath,
    const bool resetVariables) {
    if (!program) return false;
    m_awaitingStageMotion = false;
    m_awaitingTimeline.reset();
    m_externalResumePending = false;
    m_stage.ClearAll();
    m_dialogue.Clear();
    m_backlog.Clear();
    if (resetVariables) m_variables.Reset(false);
    // A linked program is shared, not copied; an unlinked one (built by
    // hand) runs as a linked copy while keeping the caller's identity.
    if (!m_vm.LoadCompiledProgram(program, sourcePath)) return false;
    m_runtimeProgramIdentity = program;
    return true;
}

std::shared_ptr<const vn::Program> RuntimeSession::PrepareRuntimeIr(
    const std::string& sourcePath) {
    auto source = m_services.vfs.Read(sourcePath);
    if (!source) {
        m_lastStartDiagnostics.clear();
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Error,
            .code = "PXRUNTIME7320",
            .category = "Runtime.IR",
            .message = "Compiled Story Runtime IR could not be read",
            .details = sourcePath};
        diagnostic.source.path = sourcePath;
        m_lastStartDiagnostics.push_back(std::move(diagnostic));
        diag::Emit(m_lastStartDiagnostics.front());
        return {};
    }
    auto program = CompileRuntimeIrText(
        std::string_view(reinterpret_cast<const char*>(source->data()), source->size()), sourcePath);
    return program ? std::make_shared<const vn::Program>(std::move(*program))
                   : std::shared_ptr<const vn::Program>{};
}

bool RuntimeSession::StartRuntimeIrText(const std::string_view text,
                                        const std::string& sourcePath,
                                        const bool resetVariables) {
    auto program = CompileRuntimeIrText(text, sourcePath);
    if (!program) return false;
    m_awaitingStageMotion = false;
    m_awaitingTimeline.reset();
    m_externalResumePending = false;
    const auto identity =
        std::make_shared<const vn::Program>(std::move(*program));
    m_stage.ClearAll();
    m_dialogue.Clear();
    m_backlog.Clear();
    if (resetVariables) m_variables.Reset(false);
    if (!m_vm.LoadCompiledProgram(identity, sourcePath)) return false;
    m_runtimeProgramIdentity = identity;
    return true;
}

vn::ProgramPatchStatus RuntimeSession::PatchRuntimeIrText(
    const std::string_view text, const std::string& sourcePath) {
    auto program = CompileRuntimeIrText(text, sourcePath);
    if (!program) return vn::ProgramPatchStatus::InvalidProgram;
    const auto result = m_vm.PatchCompiledProgram(std::move(*program), sourcePath);
    if (result == vn::ProgramPatchStatus::Applied) {
        m_runtimeProgramIdentity = m_vm.SharedProgram();
    }
    return result;
}

vn::ProgramSeekStatus RuntimeSession::SeekRuntimeIrOperation(
    const std::string_view text, const std::string& sourcePath,
    const int operationIndex) {
    auto program = CompileRuntimeIrText(text, sourcePath);
    if (!program) return vn::ProgramSeekStatus::InvalidProgram;
    m_stage.ClearAll();
    m_dialogue.Clear();
    m_backlog.Clear();
    m_variables.Reset(false);
    return m_vm.LoadCompiledProgramAt(
        std::move(*program), sourcePath, operationIndex);
}

std::shared_ptr<const vn::Program> RuntimeSession::PrepareRuntimeIrDocument(
    sdk::RuntimeIrDocument document, const std::string& sourcePath) {
    sdk::RuntimeIrParseResult parsed;
    parsed.document = std::move(document);
    auto program = CompileRuntimeIrDocument(std::move(parsed), sourcePath);
    return program ? std::make_shared<const vn::Program>(std::move(*program))
                   : std::shared_ptr<const vn::Program>{};
}

vn::ProgramPatchStatus RuntimeSession::PatchPreparedRuntimeIr(
    std::shared_ptr<const vn::Program> program, const std::string& sourcePath) {
    if (!program) return vn::ProgramPatchStatus::InvalidProgram;
    const auto result = m_vm.PatchCompiledProgram(std::move(program), sourcePath);
    if (result == vn::ProgramPatchStatus::Applied) {
        m_runtimeProgramIdentity = m_vm.SharedProgram();
    }
    return result;
}

std::optional<vn::Program> RuntimeSession::CompileRuntimeIrText(
    const std::string_view text, const std::string& sourcePath) {
    // The binary form compiles from views of the text: its strings are
    // copied once, into the program, instead of into a document first.
    if (sdk::IsBinaryRuntimeIr(text)) {
        auto parsed = sdk::ParseRuntimeIrView(text);
        return CompileParsedRuntimeIr(parsed, sourcePath);
    }
    return CompileRuntimeIrDocument(sdk::ParseRuntimeIr(text), sourcePath);
}

std::optional<vn::Program> RuntimeSession::CompileRuntimeIrDocument(
    sdk::RuntimeIrParseResult parsed, const std::string& sourcePath) {
    return CompileParsedRuntimeIr(parsed, sourcePath);
}

template <typename Parsed>
std::optional<vn::Program> RuntimeSession::CompileParsedRuntimeIr(
    Parsed& parsed, const std::string& sourcePath) {
    m_lastStartDiagnostics.clear();
    if (!parsed.Valid()) {
        for (const auto& issue : parsed.diagnostics) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Error,
                .code = issue.code,
                .category = "Runtime.IR",
                .message = issue.message};
            diagnostic.source.path = sourcePath;
            if (issue.operationIndex < parsed.document.operations.size()) {
                diagnostic.source.line = static_cast<int>(
                    parsed.document.operations[issue.operationIndex].sourceLine);
                diagnostic.operationId =
                    std::string(parsed.document.operations[issue.operationIndex].operationId);
            }
            m_lastStartDiagnostics.push_back(std::move(diagnostic));
        }
        for (const auto& diagnostic : m_lastStartDiagnostics) diag::Emit(diagnostic);
        return std::nullopt;
    }
    if (m_sourceMap) {
        const auto sourceMapFailure = [this, &sourcePath](
                                          std::string message,
                                          std::string details = {}) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Error,
                .code = "PXRUNTIME7323",
                .category = "Runtime.SourceMap",
                .message = std::move(message),
                .details = std::move(details)};
            diagnostic.source.path = m_sourceMapPath.empty()
                                         ? sourcePath
                                         : m_sourceMapPath;
            m_lastStartDiagnostics.push_back(std::move(diagnostic));
        };
        if (m_sourceMap->documentId != parsed.document.documentId) {
            sourceMapFailure("Source map documentId does not match Runtime IR",
                             m_sourceMap->documentId + " != " +
                                 parsed.document.documentId);
        } else if (m_sourceMap->mappings.size() !=
                   parsed.document.operations.size()) {
            sourceMapFailure("Source map must contain exactly one mapping per Runtime IR operation");
        } else {
            for (const auto& operation : parsed.document.operations) {
                const auto* mapping = m_sourceMap->Find(operation.operationId);
                if (!mapping) {
                    sourceMapFailure("Source map is missing a Runtime IR operation",
                                     std::string(operation.operationId));
                    continue;
                }
                if (mapping->sourceId != operation.sourceId ||
                    mapping->startLine != operation.sourceLine) {
                    sourceMapFailure("Source map identity or source line disagrees with Runtime IR",
                                     std::string(operation.operationId));
                }
            }
        }
        if (!m_lastStartDiagnostics.empty()) {
            for (const auto& diagnostic : m_lastStartDiagnostics) {
                diag::Emit(diagnostic);
            }
            return std::nullopt;
        }
    }
    // The parsed document is not needed again: the adapter moves its strings
    // into the commands instead of copying a 100k-line story a second time
    // (a binary file's views are copied from the file, once).
    vn::Program program = [&] {
        if constexpr (std::is_same_v<Parsed, sdk::RuntimeIrViewParseResult>)
            return CompileRuntimeIr(parsed.document, *m_commands);
        else
            return CompileRuntimeIr(std::move(parsed.document), *m_commands);
    }();
    if (!program.errors.empty()) {
        for (const auto& error : program.errors) {
            diag::Diagnostic diagnostic{
                .severity = diag::Severity::Error,
                .code = "PXRUNTIME7309",
                .category = "Runtime.IR",
                .message = "Runtime IR could not be compiled",
                .details = error};
            diagnostic.source.path = sourcePath;
            m_lastStartDiagnostics.push_back(std::move(diagnostic));
        }
        for (const auto& diagnostic : m_lastStartDiagnostics) diag::Emit(diagnostic);
        return std::nullopt;
    }
    if (UsesRuntimeAssetReferences(program)) {
        const auto manifest = m_services.vfs.ReadText("project.pxproject");
        auto resolved = ResolveRuntimeAssetReferences(
            std::move(program), manifest.value_or(std::string{}),
            [this](const std::string_view path) {
                if (m_services.vfs.Exists(path)) return true;
                // A development game draws a missing picture as a labelled
                // stand-in (Stage::MissingPicture) rather than refuse its Story.
                return m_missingPicturesAllowed &&
                       (path.ends_with(".png") || path.ends_with(".jpg") || path.ends_with(".jpeg") ||
                        path.ends_with(".webp") || path.ends_with(".avif"));
            },
            sourcePath);
        if (!resolved) {
            m_lastStartDiagnostics = resolved.Diagnostics();
            for (const auto& diagnostic : m_lastStartDiagnostics) {
                diag::Emit(diagnostic);
            }
            return std::nullopt;
        }
        program = resolved.TakeValue();
    }
    // Linked here, after the asset resolver rewrote arguments, so the VM
    // can share the program as it is.
    vn::LinkProgram(program);
    return program;
}

graphics::ScreenEffectHandle RuntimeSession::PlayScreenTransition(
    const graphics::ScreenTransitionSpec& spec) {
    if (m_vm.FastForward() || m_vm.Seeking() || m_landOnEndState) return 0;
    const auto handle = m_services.renderer.PlayScreenTransition(spec);
    HoldTransitionForImages(handle);
    return handle;
}

// A transition's clock starts once every new picture is decoded and
// uploaded: until then it shows the frame before the change.
void RuntimeSession::HoldTransitionForImages(const graphics::ScreenEffectHandle handle) {
    if (handle == 0 || m_stage.IncomingImagesSettled()) return;
    (void)m_services.renderer.PauseScreenEffect(handle, true);
    m_transitionAwaitingImages = handle;
    m_transitionHeldSinceNs = SDL_GetTicksNS();
}

void RuntimeSession::Update(const std::uint64_t nowMs, const float deltaSeconds,
                            const float realDeltaSeconds) {
    if (m_transitionAwaitingImages != 0) {
        // Bounded: a picture that never decodes cannot hold the Story.
        constexpr std::uint64_t kMaxHoldNs = 3'000'000'000ull;
        const std::uint64_t held = SDL_GetTicksNS() - m_transitionHeldSinceNs;
        if (!m_services.renderer.ScreenEffectPlaying(m_transitionAwaitingImages) ||
            m_stage.IncomingImagesSettled() || held >= kMaxHoldNs || m_vm.FastForward()) {
            (void)m_services.renderer.PauseScreenEffect(m_transitionAwaitingImages, false);
            if (diag::FrameProfiler::Instance().Enabled())
                diag::FrameProfiler::Instance().Note("transition-held:" + std::to_string(held / 1'000'000) + "ms");
            m_transitionAwaitingImages = 0;
        }
    }
    m_vm.Update(nowMs, deltaSeconds, realDeltaSeconds);
    // Until the loaded Story waits for the player again.
    if (m_vm.State() == vn::VMState::WaitingClick || m_vm.State() == vn::VMState::WaitingChoice)
        m_landOnEndState = false;
    m_timeline.Update(deltaSeconds);
    m_routes.UpdateTransition();
    if (m_externalResumePending) {
        m_externalResumePending = false;
        m_vm.NotifyExternalDone();
    }
    // Leaving fast-forward re-runs lookahead: audio is not read ahead while
    // skipping, and the next line's voice is needed now.
    // Without worker threads (the Web Player and the WASM preview) a
    // lookahead decode runs on this thread: while a transition, a fade or a
    // move plays it waits, so the decode lands after it instead of stalling
    // it partway.
    const bool decodeInline=jobs::JobSystem::Shared().WorkerCount()==0;
    const bool transitionPlaying=m_services.renderer.ActiveScreenEffect().has_value()||m_stage.Animating();
    if((!decodeInline||!transitionPlaying)&&
       (m_preloadScript!=m_vm.CurrentScript()||m_preloadPc!=m_vm.ProgramCounter()||
        m_preloadFastForward!=m_vm.FastForward())){
        m_preloadScript=m_vm.CurrentScript();m_preloadPc=m_vm.ProgramCounter();
        m_preloadFastForward=m_vm.FastForward();
        const std::uint64_t started=SDL_GetTicksNS();
        PreloadUpcomingVisuals();
        if(const std::uint64_t ms=(SDL_GetTicksNS()-started)/1'000'000;
           ms>=4&&diag::FrameProfiler::Instance().Enabled())
            diag::FrameProfiler::Instance().Note("lookahead:"+std::to_string(ms)+"ms");
    }
}

void RuntimeSession::PreloadUpcomingVisuals() {
    // Walk the control flow the player can actually reach next: follow
    // jumps and calls, and every choice and condition target, so the
    // background after a branch is decoded before it is shown. Budgets
    // bound the per-advance cost and the number of textures requested.
    constexpr int kInstructionBudget = 160;
    constexpr int kImageBudget = 24;
    // Voices, sound effects and music are read ahead too; a cold voice file stalled
    // the frame that played it by up to 150 ms.
    constexpr int kAudioBudget = 6;
    const auto& program = m_vm.CurrentProgram();
    const int size = static_cast<int>(program.code.size());
    std::vector<int> pending{m_preloadPc};
    std::vector<bool> visited(static_cast<std::size_t>(std::max(size, 0)), false);
    int instructions = 0;
    int images = 0;
    int audio = 0;
    const auto enqueue = [&](const std::string& target) {
        const int index = program.LabelIndex(target);
        if (index >= 0) pending.push_back(index);
    };
    while (!pending.empty() && instructions < kInstructionBudget && images < kImageBudget) {
        int index = pending.front();
        pending.erase(pending.begin());
        while (index >= 0 && index < size && !visited[static_cast<std::size_t>(index)] &&
               instructions < kInstructionBudget && images < kImageBudget) {
            visited[static_cast<std::size_t>(index)] = true;
            ++instructions;
            const auto& command = program.code[static_cast<std::size_t>(index)];
            using enum vn::CommandOpcode;
            const vn::CommandOpcode type = command.opcode;
            if (type == Bg || type == Char || type == Cg || type == Layer) {
                for (const char* field : {"file", "image", "rule"}) {
                    const Variant* value = command.FindTyped(field);
                    const auto* resource = value ? value->TryGet<ResourceRefValue>() : nullptr;
                    if (!resource || resource->lastKnownPath.empty()) continue;
                    ++images;
                    if (type == Char && std::string_view(field) == "file")
                        m_stage.PreloadCharacter(resource->lastKnownPath);
                    else
                        m_services.assets.PreloadTexture(resource->lastKnownPath);
                }
            } else if (!m_vm.FastForward() && audio < kAudioBudget &&
                       (type == Voice || type == Se || type == Bgm || type == Say)) {
                // The same arguments the VM plays from.
                const std::string file = type == Say
                    ? command.Get("voice") : command.Get("file", command.Get("value"));
                if (!file.empty()) {
                    ++audio;
                    const auto& config = m_vm.Config();
                    m_services.audio.Prefetch(m_vm.Resolve(
                        type == Se ? config.seDir : type == Bgm ? config.bgmDir
                                                                    : config.voiceDir,
                        file));
                }
            }
            const int resolved = index < static_cast<int>(program.branch.size())
                ? program.branch[static_cast<std::size_t>(index)] : -1;
            if (type == Jump) {
                index = resolved >= 0 ? resolved : program.LabelIndex(command.Get("target"));
                continue;
            }
            if (type == Call) {
                enqueue(command.Get("target"));
                if (resolved >= 0) pending.push_back(resolved);
            } else if (type == Choice) {
                enqueue(command.Get("target"));
            } else if (type == Branch) {
                enqueue(command.Get("trueTarget"));
                enqueue(command.Get("falseTarget"));
                break;
            } else if (type == Return) {
                break;
            }
            ++index;
        }
    }
}

void RuntimeSession::Advance() {
    if (m_dialogueAdvanceHandler && m_dialogueAdvanceHandler(m_dialogue)) return;
    m_vm.OnAdvance();
}

void RuntimeSession::SelectChoice(const int index) {
    m_vm.SelectChoice(index);
}

RuntimeSession::GameState RuntimeSession::CaptureState(const std::uint64_t playtimeMs,
                                                      const bool includeBacklog) const {
    GameState state;
    state.vm = m_vm.CaptureState();
    state.runtimeProgram = m_runtimeProgramIdentity;
    state.dialogue = m_dialogue.CaptureState();
    for (const auto& [name, entry] : m_variables.Values()) {
        if (entry.scope == vn::VariableScope::Session)
            state.typedVariables.emplace(name, entry.value.Clone());
    }
    state.stage = m_stage.CaptureState();
    // The focus is on the line's own speaker almost always: the dialogue
    // names it, so the Stage leaves it out.
    if (state.stage.focus && *state.stage.focus == state.dialogue.state.faceCharacter)
        state.stage.focus.reset();
    state.audio = m_services.audio.CaptureState();
    if (includeBacklog) state.backlog = m_backlog.Entries();
    state.routes = m_routes.CaptureState();
    state.timelines = m_timeline.CaptureState();
    for (const auto& [_, clip] : m_timeline.RegisteredClips()) state.animationClips.push_back(clip);
    // In id order, not the hash table's: the same story then saves the same
    // bytes with every standard library (MSVC's, libstdc++, libc++).
    std::ranges::sort(state.animationClips, {}, &animation::AnimationClip::id);
    if (m_captureUIState) state.ui = m_captureUIState();
    state.playtimeMs = playtimeMs;
    return state;
}

Result<RuntimeSession::PreparedRestore> RuntimeSession::PrepareRestore(
    const GameState& state, const std::uint64_t nowMs) {
    constexpr std::size_t kRestoreCollectionLimit = 1'000'000;
    if (state.typedVariables.size() > kRestoreCollectionLimit ||
        state.backlog.size() > kRestoreCollectionLimit ||
        state.animationClips.size() > kRestoreCollectionLimit ||
        state.timelines.size() > kRestoreCollectionLimit ||
        state.stage.actors.size() > kRestoreCollectionLimit ||
        state.stage.layers.size() > kRestoreCollectionLimit ||
        state.stage.tweens.size() > kRestoreCollectionLimit ||
        state.stage.nodes.size() > kRestoreCollectionLimit ||
        state.stage.particleEmitters.size() > kRestoreCollectionLimit) {
        return Result<PreparedRestore>::Failure(
            RestoreFailure("Restore candidate exceeds runtime collection limits")
                .Diagnostics());
    }
    if ((!state.vm.scriptPath.empty() || state.runtimeProgram) &&
        !state.runtimeProgram && !m_services.vfs.Exists(state.vm.scriptPath)) {
        return Result<PreparedRestore>::Failure(
            RestoreFailure("Scenario execution source is unavailable",
                           state.vm.scriptPath)
                .Diagnostics());
    }
    if (state.runtimeProgram &&
        (!state.runtimeProgram->errors.empty() || state.vm.pc < 0 ||
         state.vm.pc > static_cast<int>(state.runtimeProgram->code.size()))) {
        return Result<PreparedRestore>::Failure(
            RestoreFailure("Compiled scenario execution state is invalid",
                           state.vm.scriptPath)
                .Diagnostics());
    }
    if (const Status routes = m_routes.ValidateState(state.routes); !routes)
        return Result<PreparedRestore>::Failure(routes.Diagnostics());
    if (!m_services.audio.PrepareRestoreState(state.audio)) {
        return Result<PreparedRestore>::Failure(
            RestoreFailure("Audio restore candidate is invalid, undecodable, or has an out-of-range seek position")
                .Diagnostics());
    }

    vn::Stage candidateStage(m_services.renderer, m_services.assets);
    if (const Status stage = candidateStage.RestoreState(state.stage); !stage)
        return Result<PreparedRestore>::Failure(stage.Diagnostics());

    const auto requireTexture = [this](const std::string& path) -> Status {
        if (path.empty()) return Status::Ok();
        if (!m_services.vfs.Exists(path))
            return RestoreFailure("Stage restore candidate references a missing asset", path);
        m_services.assets.PreloadTexture(path);
        return Status::Ok();
    };
    for (const auto* path : {&state.stage.background,
                             &state.stage.previousBackground})
        if (const Status asset = requireTexture(*path); !asset)
            return Result<PreparedRestore>::Failure(asset.Diagnostics());
    const auto requireCharacter = [this, &candidateStage](
                                      const std::string& path) -> Status {
        if (path.empty()) return Status::Ok();
        if (!m_services.vfs.Exists(path))
            return RestoreFailure("Stage restore candidate references a missing asset", path);
        candidateStage.PreloadCharacter(path);
        return Status::Ok();
    };
    for (const auto& actor : state.stage.actors) {
        if (const Status asset = requireCharacter(actor.imagePath); !asset)
            return Result<PreparedRestore>::Failure(asset.Diagnostics());
        if (const Status asset = requireCharacter(actor.previousImagePath); !asset)
            return Result<PreparedRestore>::Failure(asset.Diagnostics());
    }
    for (const auto& layer : state.stage.layers)
        if (const Status asset = requireTexture(layer.imagePath); !asset)
            return Result<PreparedRestore>::Failure(asset.Diagnostics());

    vn::Dialogue candidateDialogue;
    vn::VariableStore candidateVariables;
    vn::Backlog candidateBacklog;
    for (const auto& [name, value] : state.typedVariables)
        candidateVariables.SetValue(name, value.Clone(),
                                    vn::VariableScope::Session);
    for (const auto& entry : state.backlog)
        candidateBacklog.Push(entry.speaker, entry.text, entry.voice,
                              entry.isChoice, entry.sourceId,
                              entry.operationId, entry.sequence, entry.continues);
    candidateDialogue.RestoreState(state.dialogue);
    vn::VM candidateVm(m_services.vfs, m_services.audio, candidateStage,
                       candidateDialogue, candidateVariables, candidateBacklog);
    candidateVm.SetConfig(m_vm.Config());
    candidateVm.SetCommandRegistry(m_commands.get());
    bool vmValid = true;
    if (!state.vm.scriptPath.empty() || state.runtimeProgram) {
        vmValid = state.runtimeProgram
                      ? candidateVm.RestoreCompiledState(
                            state.vm, state.runtimeProgram, nowMs)
                      : candidateVm.RestoreState(state.vm, nowMs);
    }
    if (!vmValid)
        return Result<PreparedRestore>::Failure(
            RestoreFailure("Scenario execution state could not be prepared",
                           state.vm.scriptPath)
                .Diagnostics());

    animation::TimelinePlayer candidateTimeline;
    if (const Status registered =
            candidateTimeline.ReplaceRegisteredClips(state.animationClips);
        !registered)
        return Result<PreparedRestore>::Failure(registered.Diagnostics());
    candidateTimeline.SetApply(
        [&candidateStage, this, &state](const animation::TrackBinding& binding,
                                const Variant& value) -> Status {
            if (binding.kind == animation::TargetKind::Stage ||
                binding.kind == animation::TargetKind::Camera ||
                binding.kind == animation::TargetKind::Shader) {
                const std::string target =
                    binding.kind == animation::TargetKind::Camera ||
                            binding.kind == animation::TargetKind::Shader
                        ? "$camera"
                        : binding.target;
                return candidateStage.ApplyAnimationProperty(
                           target, binding.property, value)
                           ? Status::Ok()
                           : RestoreFailure(
                                 "Timeline restore target is incompatible",
                                 target + "." + binding.property);
            }
            if (binding.kind == animation::TargetKind::Audio) {
                const bool numeric = value.TryGet<double>() ||
                                     value.TryGet<std::int64_t>();
                return numeric ? Status::Ok()
                               : RestoreFailure(
                                     "Timeline audio restore value is invalid",
                                     binding.property);
            }
            if (const auto validator=m_animationValidators.find(binding.kind);
                validator!=m_animationValidators.end())
                return validator->second(binding,value,state.ui);
            return m_animationHandlers.contains(binding.kind)
                ? Status::Ok()
                : RestoreFailure("Timeline restore target has no runtime binding",
                                 binding.target + "." + binding.property);
        });
    if (const Status timeline =
            candidateTimeline.RestoreState(state.timelines, true);
        !timeline)
        return Result<PreparedRestore>::Failure(timeline.Diagnostics());
    if (m_validateUIState) {
        const Status ui = m_validateUIState(state.ui);
        if (!ui) return Result<PreparedRestore>::Failure(ui.Diagnostics());
    }
    return Result<PreparedRestore>::Success(PreparedRestore{state, nowMs});
}

Status RuntimeSession::CommitRestore(PreparedRestore prepared) {
    // PreparedRestore is a public value: its fields and live resource/UI
    // dependencies may have changed since preparation.
    {
        const auto validated = PrepareRestore(prepared.state, prepared.nowMs);
        if (!validated) return Status::Fail(validated.Diagnostics());
    }
    const GameState previous = CaptureState();
    const bool previousResumePending = m_externalResumePending;
    const Status restored = ApplyState(prepared.state, prepared.nowMs);
    if (restored) return restored;
    const Status rolledBack = ApplyState(previous, prepared.nowMs);
    if (rolledBack) m_externalResumePending = previousResumePending;
    if (!rolledBack) {
        diag::Diagnostic diagnostic{
            .severity = diag::Severity::Fatal,
            .code = "PXRUNTIME7321",
            .category = "Runtime.Session",
            .message = "Runtime restore failed and the previous session could not be recovered"};
        diag::Emit(std::move(diagnostic));
    }
    return restored;
}

Status RuntimeSession::RestoreState(const GameState& state, const std::uint64_t nowMs) {
    auto prepared = PrepareRestore(state, nowMs);
    return prepared ? CommitRestore(prepared.TakeValue())
                    : Status::Fail(prepared.Diagnostics());
}

Status RuntimeSession::ApplyState(const GameState& state,
                                  const std::uint64_t nowMs) {
    if (const Status registered =
            m_timeline.ReplaceRegisteredClips(state.animationClips);
        !registered)
        return registered;
    std::vector<std::pair<std::string, vn::Value>> profileVariables;
    for (const auto& [name, entry] : m_variables.Values())
        if (entry.scope == vn::VariableScope::Profile)
            profileVariables.emplace_back(name, entry.value.Clone());
    m_variables.Reset(false);
    for (const auto& [name, value] : state.typedVariables) {
        m_variables.SetValue(name, value.Clone(), vn::VariableScope::Session);
    }
    for (auto& [name, value] : profileVariables)
        m_variables.SetValue(name, std::move(value), vn::VariableScope::Profile);
    // The focus left out of the Stage is on the saved line's speaker.
    const auto restoreStage = [&] {
        if (state.stage.focus) return m_stage.RestoreState(state.stage);
        auto stage = state.stage;
        stage.focus = state.dialogue.state.faceCharacter;
        return m_stage.RestoreState(stage);
    };
    if (const Status stageStatus = restoreStage(); !stageStatus) {
        return stageStatus;
    }
    // A save file loaded during a transition shows its end; moves resume.
    // Rollback and checkpoints restore exactly what was on screen.
    if (state.loadedFromSave) m_stage.FinishFades();
    // A save made while a transition held the Story resumes at that
    // transition: it lands on its end state instead of playing again.
    m_landOnEndState = state.loadedFromSave;
    if (state.loadedFromSave) m_transitionAwaitingImages = 0;
    m_awaitingStageMotion = state.stage.motion && state.stage.motion->awaiting;
    if (!m_services.audio.RestoreState(state.audio, !state.loadedFromSave,
                                       state.loadedFromSave ? audio::AudioEngine::MusicRestore::Load
                                                            : audio::AudioEngine::MusicRestore::Exact)) {
        return RestoreFailure("Audio state could not be restored");
    }
    m_backlog.Clear();
    for (const auto& entry : state.backlog) {
        m_backlog.Push(entry.speaker, entry.text, entry.voice, entry.isChoice,
                       entry.sourceId, entry.operationId, entry.sequence, entry.continues);
    }
    m_dialogue.RestoreState(state.dialogue);
    bool vmRestored = true;
    if (!state.vm.scriptPath.empty() || state.runtimeProgram) {
        vmRestored = !state.runtimeProgram
            ? m_vm.RestoreState(state.vm, nowMs)
            : m_vm.RestoreCompiledState(state.vm, state.runtimeProgram, nowMs);
    }
    if (!vmRestored) {
        return RestoreFailure("Scenario execution state could not be restored",
                              state.vm.scriptPath);
    }
    m_vm.OverrideCurrentBgm(state.vm.currentBgm);
    // A choice that is up reads its options from the program that runs now,
    // with the variables just restored (a load after an update, a language
    // switch); the same program gives the same options.
    m_vm.RefreshPendingChoice();
    m_runtimeProgramIdentity = state.runtimeProgram;
    // Full-screen route/effect playbacks are render-time transients. Loading a
    // checkpoint restores the incoming UI/Stage state and retires any direct
    // JavaScript effect that happened to be active at the load boundary.
    if (const auto activeEffect = m_services.renderer.ActiveScreenEffect())
        (void)m_services.renderer.CancelScreenEffect(activeEffect->handle);
    if (const Status routeStatus = m_routes.RestoreState(state.routes);
        !routeStatus) return routeStatus;
    if (m_restoreUIState) {
        const Status uiStatus = m_restoreUIState(state.ui);
        if (!uiStatus) return uiStatus;
    }
    // UI topology must be live before Timeline sampling applies UI/Text tracks.
    if (const Status timelineStatus = m_timeline.RestoreState(state.timelines);
        !timelineStatus) {
        return timelineStatus;
    }
    m_awaitingTimeline.reset();
    for (const auto& playback : state.timelines)
        if (playback.Active() && playback.awaiting) {
            m_awaitingTimeline = playback.handle;
            break;
        }
    // Completion notifications belong to the state that queued them. A loaded
    // await must be resumed only by its own restored playback.
    m_externalResumePending = false;
    return Status::Ok();
}

}  // namespace px
