#include "Engine/Script/JavaScriptHostInternal.h"

// ctx.input.

namespace px::script {

namespace {

std::optional<InputAction> ParseInputAction(const std::string_view name) {
    if (name == "navigate-up") return InputAction::NavigateUp;
    if (name == "navigate-down") return InputAction::NavigateDown;
    if (name == "navigate-left") return InputAction::NavigateLeft;
    if (name == "navigate-right") return InputAction::NavigateRight;
    if (name == "accept") return InputAction::Accept;
    if (name == "cancel") return InputAction::Cancel;
    if (name == "focus-next") return InputAction::FocusNext;
    if (name == "focus-previous") return InputAction::FocusPrevious;
    if (name == "advance") return InputAction::Advance;
    if (name == "menu") return InputAction::Menu;
    if (name == "backlog") return InputAction::Backlog;
    if (name == "toggle-auto") return InputAction::ToggleAuto;
    if (name == "toggle-skip") return InputAction::ToggleSkip;
    if (name == "toggle-ui") return InputAction::ToggleUi;
    if (name == "quick-save") return InputAction::QuickSave;
    if (name == "quick-load") return InputAction::QuickLoad;
    if (name == "rollback") return InputAction::Rollback;
    if (name == "pause") return InputAction::Pause;
    return std::nullopt;
}

}  // namespace

// ctx.input: events, named actions, contexts, key bindings and capture.
JSValue JavaScriptHost::Impl::InputOperation(
    const std::string_view operation, const int count, JSValueConst* values) {
    std::string first;
    std::string second;
    std::int64_t integer = 0;
    bool boolean = false;
    if (!services.input) return JS_ThrowInternalError(context, "Input is unavailable");
    if (operation == "input.events") {
        VariantArray inputEvents;
        inputEvents.reserve(services.input->FrameEvents().size());
        for (const auto& event : services.input->FrameEvents()) {
            const char* type = "pointer-move";
            if (event.type == InputEventType::PointerDown)
                type = "pointer-down";
            else if (event.type == InputEventType::PointerUp)
                type = "pointer-up";
            else if (event.type == InputEventType::PointerWheel)
                type = "pointer-wheel";
            else if (event.type == InputEventType::TextInput)
                type = "text";
            else if (event.type == InputEventType::Action)
                type = "action";
            const char* button = "none";
            if (event.button == PointerButton::Primary)
                button = "primary";
            else if (event.button == PointerButton::Secondary)
                button = "secondary";
            else if (event.button == PointerButton::Middle)
                button = "middle";
            inputEvents.emplace_back(VariantObject{
                {"id", static_cast<std::int64_t>(event.id)},
                {"frame", static_cast<std::int64_t>(event.frame)},
                {"type", type},
                {"pointerId", static_cast<std::int64_t>(event.pointerId)},
                {"button", button}, {"x", event.x}, {"y", event.y},
                {"deltaX", event.deltaX}, {"deltaY", event.deltaY},
                {"text", event.text}, {"action", event.action}});
        }
        return ToJavaScript(Variant(std::move(inputEvents)));
    }
    if (operation == "input.consume" ||
        operation == "input.suppressDefault") {
        if (!IntegerArgument(count, values, 0, integer) || integer <= 0)
            return JS_ThrowRangeError(
                context, "input event control requires a positive id");
        return JS_NewBool(
            context, operation == "input.consume"
                         ? services.input->ConsumeEvent(
                               static_cast<std::uint64_t>(integer))
                         : services.input->SuppressDefault(
                               static_cast<std::uint64_t>(integer)));
    }
    if (operation == "input.registerAction" ||
        operation == "input.namedActionPressed" ||
        operation == "input.namedActionDown") {
        if (!StringArgument(count, values, 0, first) || first.empty())
            return JS_ThrowTypeError(
                context, "named input action requires an id");
        if (operation == "input.registerAction")
            return JS_NewBool(context,
                              services.input->RegisterAction(first));
        return JS_NewBool(
            context, operation == "input.namedActionPressed"
                         ? services.input->ActionPressed(first)
                         : services.input->ActionDown(first));
    }
    if (operation == "input.setActionContext") {
        if (!StringArgument(count, values, 0, first) ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(
                context, "SetInputActionContext requires an action and context");
        return JS_NewBool(context,
            services.input->SetActionContext(first, std::move(second)));
    }
    if (operation == "input.pushContext") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "PushInputContext requires a context");
        return JS_NewBool(context,
            services.input->PushContext(std::move(first)));
    }
    if (operation == "input.popContext")
        return JS_NewBool(context, services.input->PopContext());
    if (operation == "input.contexts") {
        VariantArray contexts;
        for (const auto& name : services.input->ActiveContexts())
            contexts.emplace_back(name);
        return ToJavaScript(Variant(std::move(contexts)));
    }
    if (operation == "input.bindKey") {
        if (!StringArgument(count, values, 0, first) || first.empty() ||
            !IntegerArgument(count, values, 1, integer) || integer < 0 ||
            integer > (std::numeric_limits<int>::max)())
            return JS_ThrowTypeError(
                context, "BindInputKey requires an action and scancode");
        return JS_NewBool(
            context, services.input->BindKey(
                         first, static_cast<int>(integer)));
    }
    if (operation == "input.keyBindings") {
        if (!StringArgument(count, values, 0, first) || first.empty())
            return JS_ThrowTypeError(
                context, "GetInputKeyBindings requires an action");
        VariantArray bindings;
        for (const int scancode : services.input->KeyBindings(first))
            bindings.emplace_back(scancode);
        return ToJavaScript(Variant(std::move(bindings)));
    }
    if (operation == "input.wheelBinding") {
        if (!StringArgument(count, values, 0, first) || first.empty())
            return JS_ThrowTypeError(
                context, "GetInputWheelBinding requires an action");
        const auto binding = services.input->GetWheelBinding(first);
        if (!binding) return JS_NULL;
        const char* direction = binding->direction == WheelDirection::Up
            ? "up" : binding->direction == WheelDirection::Down
            ? "down" : "none";
        return ToJavaScript(Variant(VariantObject{
            {"direction", Variant(std::string(direction))},
            {"threshold", Variant(static_cast<double>(binding->threshold))}}));
    }
    if (operation == "input.setWheelBinding") {
        if (!StringArgument(count, values, 0, first) || first.empty() ||
            !StringArgument(count, values, 1, second))
            return JS_ThrowTypeError(
                context, "SetInputWheelBinding requires an action and direction");
        const WheelDirection direction = second == "up"
            ? WheelDirection::Up : second == "down"
            ? WheelDirection::Down : WheelDirection::None;
        if (second != "up" && second != "down" && second != "none")
            return JS_ThrowTypeError(
                context, "wheel direction must be up, down, or none");
        double threshold = 0.0;
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !NumberArgument(count, values, 2, threshold))
            return JS_ThrowTypeError(context, "wheel threshold must be numeric");
        return JS_NewBool(context, services.input->SetWheelBinding(
            first, direction, static_cast<float>(threshold)));
    }
    if (operation == "input.keyCode") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context, "key name must be a string");
        const auto code = Input::KeyCode(first);
        return code ? JS_NewInt32(context, *code) : JS_NULL;
    }
    if (operation == "input.keyName") {
        if (!IntegerArgument(count, values, 0, integer) ||
            integer < (std::numeric_limits<int>::min)() ||
            integer > (std::numeric_limits<int>::max)())
            return JS_ThrowTypeError(context, "scancode must be an integer");
        return JS_NewString(context, Input::KeyName(static_cast<int>(integer)).c_str());
    }
    if (operation == "input.rebindKey" ||
        operation == "input.addKeyBinding" ||
        operation == "input.removeKeyBinding") {
        if (!StringArgument(count, values, 0, first) || first.empty())
            return JS_ThrowTypeError(
                context, "input binding edit requires an action");
        int scancode = 0;
        if (count >= 2 && JS_IsString(values[1])) {
            if (!StringArgument(count, values, 1, second))
                return JS_ThrowTypeError(context, "key name must be a string");
            scancode = Input::KeyCode(second).value_or(0);
        } else if (IntegerArgument(count, values, 1, integer) &&
                   integer >= (std::numeric_limits<int>::min)() &&
                   integer <= (std::numeric_limits<int>::max)()) {
            scancode = static_cast<int>(integer);
        } else {
            return JS_ThrowTypeError(
                context, "input binding edit requires a key name or integer scancode");
        }
        if (operation == "input.removeKeyBinding")
            return JS_NewBool(
                context, services.input->RemoveKeyBinding(first, scancode));
        boolean = false;
        if (count >= 3 && !JS_IsUndefined(values[2]) &&
            !BoolArgument(count, values, 2, boolean))
            return JS_ThrowTypeError(
                context, "allowConflict must be boolean");
        const auto result = operation == "input.addKeyBinding"
            ? services.input->AddKeyBinding(first, scancode, boolean)
            : services.input->RebindKey(first, scancode, boolean);
        const char* status = "unknown-action";
        switch (result.status) {
            case KeyRebindStatus::Applied: status = "applied"; break;
            case KeyRebindStatus::UnknownAction: break;
            case KeyRebindStatus::InvalidScancode:
                status = "invalid-scancode"; break;
            case KeyRebindStatus::MissingBinding:
                status = "missing-binding"; break;
            case KeyRebindStatus::Conflict: status = "conflict"; break;
            case KeyRebindStatus::LimitReached:
                status = "limit-reached"; break;
        }
        VariantArray conflicts;
        for (const auto& action : result.conflicts)
            conflicts.emplace_back(action);
        return ToJavaScript(Variant(VariantObject{
            {"status", status}, {"conflicts", std::move(conflicts)}}));
    }
    if (operation == "input.beginKeyCapture")
        return JS_NewBool(context, services.input->BeginKeyCapture());
    if (operation == "input.keyCaptureActive")
        return JS_NewBool(context, services.input->KeyCaptureActive());
    if (operation == "input.takeCapturedKey") {
        const auto key = services.input->TakeCapturedKey();
        return key ? JS_NewInt32(context, *key) : JS_NULL;
    }
    if (operation == "input.cancelKeyCapture") {
        services.input->CancelKeyCapture();
        return JS_UNDEFINED;
    }
    if (operation == "input.mouseX") return JS_NewFloat64(context, services.input->MouseX());
    if (operation == "input.mouseY") return JS_NewFloat64(context, services.input->MouseY());
    if (operation == "input.leftClick") return JS_NewBool(context, services.input->LeftClick());
    if (operation == "input.rightClick") return JS_NewBool(context, services.input->RightClick());
    if (operation == "input.actionPressed" ||
        operation == "input.actionDown") {
        if (!StringArgument(count, values, 0, first))
            return JS_ThrowTypeError(context,
                                     "input action requires a name");
        const auto action = ParseInputAction(first);
        if (!action)
            return JS_ThrowRangeError(context,
                                      "unknown logical input action");
        return JS_NewBool(
            context, operation == "input.actionPressed"
                         ? services.input->ActionPressed(*action)
                         : services.input->ActionDown(*action));
    }
    return JS_ThrowRangeError(context, "unknown input operation");
}

}  // namespace px::script
