#pragma once

#include "Engine/Core/Result.h"
#include "Engine/Core/Variant.h"
#include "Engine/VN/Commands/Command.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace px::vn {

enum class CommandWaitPolicy : std::uint8_t { Immediate, Input, Timer, Async };
enum class RollbackPolicy : std::uint8_t { Reversible, Boundary, Transient };
// What a Preview does at an extension command (its manifest's `preview`):
// Default runs it when its safety flags allow and skips it otherwise; Run
// always runs it; Skip passes it without running it.
enum class PreviewMode : std::uint8_t { Default, Run, Skip };
enum class CommandEditorWidget : std::uint8_t {
    Default,
    Multiline,
    Resource,
    Character,
    Expression,
    Target,
    Preset,
    Hidden,
    Enum,
    Color,
    Route,
    Node,
    Animation,
    Token,
};

// Which layer executes a command. The VM runs the Story's own commands;
// Session commands need the RuntimeSession's renderer, router or timeline;
// Player commands are presentation state the host application owns. All
// reach their layer through the VM's dispatch: Session and Player commands
// through the command hook, extension commands through their executor or
// the hook.
enum class CommandHost : std::uint8_t { Vm, Session, Player, Extension };

struct CommandParameterDescriptor {
    std::string name;
    std::string label;
    std::string description;
    VariantType type = VariantType::String;
    Variant defaultValue;
    bool hasDefault = false;
    bool required = false;
    CommandEditorWidget widget = CommandEditorWidget::Default;
    std::string resourceType;
    std::vector<std::string> options;
    std::optional<double> minimum;
    std::optional<double> maximum;
};

struct CommandExecutionContext {
    void* runtimeSession = nullptr;
};

enum class CommandExecutionState : std::uint8_t { Complete, Suspended, Error };
struct CommandExecutionResult {
    CommandExecutionState state = CommandExecutionState::Complete;
    Status status = Status::Ok();
};

using CommandExecutor =
    std::function<CommandExecutionResult(CommandExecutionContext&, const Command&)>;

// Arguments of one invocation, as the Runtime IR adapter produces them:
// strings in `args`, everything else typed. Built-ins declare samples so the
// consistency tests can execute every command without a hand-kept list.
struct CommandSample {
    std::vector<Arg> args;
    VariantObject typedArgs;
};

struct CommandDescriptor {
    std::string id;
    int version = 1;
    std::string displayName;
    std::string description;
    std::string category;
    // Empty for engine built-ins. Third-party registrations must carry the
    // manifest id so reload/unload can replace the complete source atomically.
    std::string sourceId;
    std::vector<CommandParameterDescriptor> parameters;
    CommandWaitPolicy waitPolicy = CommandWaitPolicy::Immediate;
    RollbackPolicy rollbackPolicy = RollbackPolicy::Reversible;
    bool previewSafe = true;
    bool deterministic = true;
    bool seekSafe = true;
    bool rollbackSafe = true;
    bool allowAdditionalParameters = false;
    PreviewMode previewMode = PreviewMode::Default;
    // What the command does that a Preview skipping it does not show, in
    // the author's words (the manifest's preview.effect).
    std::string previewEffect;
    // The value a skipped command's `-> name` gets in a Preview (a stub).
    std::shared_ptr<const Variant> previewResult;
    // Engine built-ins only; ignored on registration.
    CommandOpcode opcode = CommandOpcode::None;
    CommandHost host = CommandHost::Extension;
    std::vector<CommandSample> samples;
    // Runs an extension command in the VM. Without one, the command goes to
    // the VM's command hook (the RuntimeSession's extension handler).
    CommandExecutor executor;
};

// A command registry is the engine built-ins, shared by every registry and
// never copied or changed, plus the extension commands registered on this
// instance. Each RuntimeSession owns one, so two sessions in one process see
// only their own extensions; Global() remains the registry of hosts that do
// not pass one (it, too, starts with only the built-ins).
class CommandRegistry {
public:
    CommandRegistry() = default;

    // Extension registration. A built-in id can never be registered,
    // replaced or removed.
    Status Register(CommandDescriptor descriptor);
    Status ReplaceSource(std::string_view sourceId,
                         std::vector<CommandDescriptor> descriptors);
    Status RemoveSource(std::string_view sourceId);

    // Built-ins first: an extension can never shadow one.
    [[nodiscard]] const CommandDescriptor* Find(std::string_view id) const;
    // Every descriptor: the built-ins, then this registry's extensions.
    [[nodiscard]] std::vector<const CommandDescriptor*> Descriptors() const;
    [[nodiscard]] const std::vector<CommandDescriptor>& ExtensionDescriptors() const {
        return m_descriptors;
    }
    // Changes whenever an extension is registered, replaced or removed, so a
    // VM can drop descriptors it resolved earlier.
    [[nodiscard]] std::uint64_t Generation() const { return m_generation; }

    [[nodiscard]] Status Validate(const Command& command, const std::string& sourcePath = {}) const;
    [[nodiscard]] Status ValidateParameters(std::string_view commandId,
                                            const VariantObject& parameters,
                                            const std::string& sourcePath = {},
                                            const Uuid& nodeId = {}) const;

    // A registry with no extensions.
    [[nodiscard]] static const CommandRegistry& Builtins();
    // The process-wide registry of hosts that do not own one.
    [[nodiscard]] static CommandRegistry& Global();

    [[nodiscard]] static std::span<const CommandDescriptor> BuiltinDescriptors();
    [[nodiscard]] static const CommandDescriptor* FindBuiltin(std::string_view id);
    [[nodiscard]] static const CommandDescriptor* BuiltinDescriptor(CommandOpcode opcode);
    [[nodiscard]] static CommandOpcode BuiltinOpcode(std::string_view id);
    // The schema checks registration applies, for a descriptor not (yet)
    // registered: the built-in table and staged extension manifests.
    [[nodiscard]] static Status ValidateDescriptor(CommandDescriptor descriptor);

private:
    struct StringHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view value) const {
            return std::hash<std::string_view>{}(value);
        }
    };

    static Status NormalizeAndValidateDescriptor(CommandDescriptor& descriptor);
    void Reindex();

    std::vector<CommandDescriptor> m_descriptors;
    std::unordered_map<std::string, std::size_t, StringHash, std::equal_to<>> m_byId;
    std::uint64_t m_generation = 0;
};

}  // namespace px::vn
