#include "Engine/SDK/UiParseInternal.h"

#include "Engine/Core/IndexedPropertyPath.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <unordered_set>

namespace px::sdk::ui_parse {

namespace {

std::optional<UiAnimationEase> ParseAnimationEase(
    const std::string_view value) {
    if (value == "linear") return UiAnimationEase::Linear;
    if (value == "easeIn") return UiAnimationEase::EaseIn;
    if (value == "easeOut") return UiAnimationEase::EaseOut;
    if (value == "easeInOut") return UiAnimationEase::EaseInOut;
    if (value == "step") return UiAnimationEase::Step;
    if (value == "easeOutCubic") return UiAnimationEase::EaseOutCubic;
    if (value == "easeOutQuint") return UiAnimationEase::EaseOutQuint;
    if (value == "easeOutExpo") return UiAnimationEase::EaseOutExpo;
    return std::nullopt;
}

std::optional<UiVisualStateEase> ParseVisualStateEase(
    const std::string_view value) {
    if (value == "step") return UiVisualStateEase::Step;
    if (value == "linear") return UiVisualStateEase::Linear;
    if (value == "easeIn") return UiVisualStateEase::EaseIn;
    if (value == "easeOut") return UiVisualStateEase::EaseOut;
    if (value == "easeInOut") return UiVisualStateEase::EaseInOut;
    if (value == "backOut") return UiVisualStateEase::BackOut;
    return std::nullopt;
}

std::optional<UiAnimationInterpolation> ParseAnimationInterpolation(
    const std::string_view value) {
    if (value == "linear") return UiAnimationInterpolation::Linear;
    if (value == "discrete") return UiAnimationInterpolation::Discrete;
    return std::nullopt;
}

std::optional<UiAnimationParameterType> ParseAnimationParameterType(
    const std::string_view value) {
    if (value == "trigger") return UiAnimationParameterType::Trigger;
    if (value == "bool") return UiAnimationParameterType::Bool;
    if (value == "number") return UiAnimationParameterType::Number;
    return std::nullopt;
}

std::optional<UiAnimationConditionOperator> ParseAnimationCondition(
    const std::string_view value) {
    if (value == "triggered")
        return UiAnimationConditionOperator::Triggered;
    if (value == "equal") return UiAnimationConditionOperator::Equal;
    if (value == "notEqual") return UiAnimationConditionOperator::NotEqual;
    if (value == "less") return UiAnimationConditionOperator::Less;
    if (value == "lessEqual")
        return UiAnimationConditionOperator::LessEqual;
    if (value == "greater") return UiAnimationConditionOperator::Greater;
    if (value == "greaterEqual")
        return UiAnimationConditionOperator::GreaterEqual;
    return std::nullopt;
}

bool SameAnimationValueType(const UiValue& left,
                            const UiValue& right) {
    if (IsNumber(left) && IsNumber(right)) return true;
    return left.index() == right.index();
}

}  // namespace

void ParseVisualStateSection(
    const Json& root, UiParseResult& result,
    const std::unordered_map<std::string, const UiNode*>& uiNodes) {
    const auto groups = root.find("visualStateGroups");
    if (groups == root.end()) return;
    if (!groups->is_array() || groups->size() > 10'000) {
        AddDiagnostic(result, "PXSDKUI1066",
                      "UI document visualStateGroups must be a bounded array");
        return;
    }
    std::unordered_set<std::string> groupIds;
    for (const auto& item : *groups) {
        UiVisualStateGroup group;
        const auto states = item.is_object() ? item.find("states") : item.end();
        const auto transitions =
            item.is_object() ? item.find("transitions") : item.end();
        if (!item.is_object() || !ReadString(item, "id", group.id) ||
            !IsIdentifier(group.id) || !groupIds.insert(group.id).second ||
            !ReadString(item, "defaultState", group.defaultState) ||
            !IsIdentifier(group.defaultState) || states == item.end() ||
            !states->is_array() || states->empty() ||
            transitions == item.end() || !transitions->is_array()) {
            AddDiagnostic(result, "PXSDKUI1067",
                          "Visual State Group fields are invalid");
            continue;
        }
        std::unordered_set<std::string> stateIds;
        for (const auto& stateValue : *states) {
            UiVisualState state;
            const auto overrides = stateValue.is_object()
                                       ? stateValue.find("overrides")
                                       : stateValue.end();
            if (!stateValue.is_object() ||
                !ReadString(stateValue, "id", state.id) ||
                !IsIdentifier(state.id) ||
                !stateIds.insert(state.id).second ||
                overrides == stateValue.end() || !overrides->is_array()) {
                AddDiagnostic(result, "PXSDKUI1068",
                              "Visual State fields are invalid");
                continue;
            }
            std::unordered_set<std::string> targets;
            for (const auto& overrideValue : *overrides) {
                UiVisualStateOverride stateOverride;
                const auto authoredValue = overrideValue.is_object()
                                               ? overrideValue.find("value")
                                               : overrideValue.end();
                if (!overrideValue.is_object() ||
                    !ReadString(overrideValue, "nodeId",
                                stateOverride.nodeId) ||
                    !IsUuid(stateOverride.nodeId) ||
                    !uiNodes.contains(stateOverride.nodeId) ||
                    !ReadString(overrideValue, "property",
                                stateOverride.property) ||
                    !IsPropertyPath(stateOverride.property) ||
                    authoredValue == overrideValue.end() ||
                    !ParseValue(*authoredValue, stateOverride.value) ||
                    !targets.insert(stateOverride.nodeId + "/" +
                                    stateOverride.property)
                         .second) {
                    AddDiagnostic(result, "PXSDKUI1069",
                                  "Visual State override is invalid");
                    continue;
                }
                state.overrides.push_back(std::move(stateOverride));
            }
            group.states.push_back(std::move(state));
        }
        if (!stateIds.contains(group.defaultState)) {
            AddDiagnostic(result, "PXSDKUI1067",
                          "Visual State Group defaultState is unresolved");
            continue;
        }
        for (const auto& transitionValue : *transitions) {
            UiVisualStateTransition transition;
            std::string easing;
            const auto duration = transitionValue.is_object()
                                      ? transitionValue.find("duration")
                                      : transitionValue.end();
            const auto animationClipId = transitionValue.is_object()
                                             ? transitionValue.find(
                                                   "animationClipId")
                                             : transitionValue.end();
            const auto parsedEase =
                transitionValue.is_object() &&
                        ReadString(transitionValue, "easing", easing)
                    ? ParseVisualStateEase(easing)
                    : std::nullopt;
            if (!transitionValue.is_object() ||
                !ReadString(transitionValue, "from", transition.from) ||
                !stateIds.contains(transition.from) ||
                !ReadString(transitionValue, "to", transition.to) ||
                !stateIds.contains(transition.to) ||
                duration == transitionValue.end() || !duration->is_number() ||
                !std::isfinite(transition.duration = duration->get<float>()) ||
                transition.duration < 0.0f || !parsedEase ||
                (animationClipId != transitionValue.end() &&
                 (!animationClipId->is_string() ||
                  !IsUuid(animationClipId->get_ref<const std::string&>())))) {
                AddDiagnostic(result, "PXSDKUI1069",
                              "Visual State transition is invalid");
                continue;
            }
            transition.easing = *parsedEase;
            if (animationClipId != transitionValue.end())
                transition.animationClipId =
                    animationClipId->get<std::string>();
            group.transitions.push_back(std::move(transition));
        }
        result.document.visualStateGroups.push_back(std::move(group));
    }
}

void ParseAnimationSection(
    const Json& root, UiParseResult& result,
    std::unordered_set<std::string>& identities,
    const std::unordered_map<std::string, const UiNode*>& uiNodes) {
    const auto value = root.find("animations");
    if (value == root.end() || value->is_null()) return;
    if (!value->is_object()) {
        AddDiagnostic(result, "PXSDKUI1070",
                      "UI document animations must be an object or null");
        return;
    }
    UiAnimations animations;
    const auto clips = value->find("clips");
    const auto machine = value->find("stateMachine");
    if (clips == value->end() || !clips->is_array() ||
        machine == value->end() || !machine->is_object()) {
        AddDiagnostic(
            result, "PXSDKUI1071",
            "Animations require clips and a named stateMachine object");
        return;
    }

    std::unordered_map<std::string, const UiNode*> nodes = uiNodes;
    std::unordered_set<std::string> clipIds;
    std::unordered_set<std::string> clipNames;
    for (const auto& item : *clips) {
        UiAnimationClip clip;
        const auto duration = item.is_object() ? item.find("duration") : item.end();
        const auto loop = item.is_object() ? item.find("loop") : item.end();
        const auto tracks = item.is_object() ? item.find("tracks") : item.end();
        if (!item.is_object() || !ReadString(item, "id", clip.id) ||
            !IsUuid(clip.id) || !identities.insert(clip.id).second ||
            !clipIds.insert(clip.id).second ||
            !ReadString(item, "name", clip.name) ||
            !clipNames.insert(clip.name).second || duration == item.end() ||
            !duration->is_number() ||
            !std::isfinite(clip.duration = duration->get<float>()) ||
            clip.duration < 0.0f || loop == item.end() ||
            !loop->is_boolean() || tracks == item.end() ||
            !tracks->is_array()) {
            AddDiagnostic(result, "PXSDKUI1072",
                          "Animation clip fields are invalid");
            continue;
        }
        clip.loop = loop->get<bool>();
        for (const auto& trackValue : *tracks) {
            UiAnimationTrack track;
            const auto keys = trackValue.is_object()
                                  ? trackValue.find("keys")
                                  : trackValue.end();
            if (!trackValue.is_object() ||
                !ReadString(trackValue, "id", track.id) ||
                !IsUuid(track.id) ||
                !identities.insert(track.id).second ||
                !ReadString(trackValue, "nodeId", track.nodeId) ||
                !nodes.contains(track.nodeId) ||
                !ReadString(trackValue, "property", track.property) ||
                !SupportedRuntimeProperty(track.property) ||
                keys == trackValue.end() || !keys->is_array() ||
                keys->empty()) {
                AddDiagnostic(result, "PXSDKUI1073",
                              "Animation track fields are invalid");
                continue;
            }
            float previous = -1.0f;
            for (const auto& keyValue : *keys) {
                UiAnimationKey key;
                std::string easing;
                std::string interpolation;
                const auto time = keyValue.is_object()
                                      ? keyValue.find("time")
                                      : keyValue.end();
                const auto authoredValue =
                    keyValue.is_object() ? keyValue.find("value")
                                         : keyValue.end();
                const auto parsedEase =
                    keyValue.is_object() &&
                            ReadString(keyValue, "easing", easing)
                        ? ParseAnimationEase(easing)
                        : std::nullopt;
                const auto parsedInterpolation =
                    keyValue.is_object() &&
                            ReadString(keyValue, "interpolation", interpolation)
                        ? ParseAnimationInterpolation(interpolation)
                        : std::nullopt;
                if (!keyValue.is_object() ||
                    !ReadString(keyValue, "id", key.id) ||
                    !IsUuid(key.id) ||
                    !identities.insert(key.id).second ||
                    time == keyValue.end() || !time->is_number() ||
                    !std::isfinite(key.time = time->get<float>()) ||
                    key.time < previous || key.time < 0.0f ||
                    key.time > clip.duration ||
                    authoredValue == keyValue.end() ||
                    !ParseValue(*authoredValue, key.value) ||
                    !RuntimePropertyValueMatches(track.property, key.value) ||
                    (!track.keys.empty() &&
                     !SameAnimationValueType(track.keys.front().value,
                                             key.value)) ||
                    !parsedEase || !parsedInterpolation) {
                    AddDiagnostic(result, "PXSDKUI1074",
                                  "Animation key fields or value type are invalid");
                    continue;
                }
                key.easing = *parsedEase;
                key.interpolation = *parsedInterpolation;
                previous = key.time;
                track.keys.push_back(std::move(key));
            }
            if (!track.keys.empty()) clip.tracks.push_back(std::move(track));
        }
        animations.clips.push_back(std::move(clip));
    }

    auto& stateMachine = animations.stateMachine;
    if (!ReadString(*machine, "entryStateId", stateMachine.entryStateId) ||
        !IsUuid(stateMachine.entryStateId)) {
        AddDiagnostic(result, "PXSDKUI1075",
                      "Animation stateMachine entryStateId must be a UUID");
    }
    const auto parameters = machine->find("parameters");
    const auto states = machine->find("states");
    const auto transitions = machine->find("transitions");
    if (parameters == machine->end() || !parameters->is_array() ||
        states == machine->end() || !states->is_array() ||
        transitions == machine->end() || !transitions->is_array()) {
        AddDiagnostic(
            result, "PXSDKUI1076",
            "Animation stateMachine requires parameters, states, and transitions");
        return;
    }

    std::unordered_map<std::string, UiAnimationParameterType>
        parameterTypes;
    for (const auto& item : *parameters) {
        UiAnimationParameter parameter;
        std::string type;
        const auto defaultValue =
            item.is_object() ? item.find("defaultValue") : item.end();
        const auto parsedType =
            item.is_object() && ReadString(item, "type", type)
                ? ParseAnimationParameterType(type)
                : std::nullopt;
        if (!item.is_object() || !ReadString(item, "id", parameter.id) ||
            !IsUuid(parameter.id) ||
            !identities.insert(parameter.id).second ||
            !ReadString(item, "name", parameter.name) ||
            !IsIdentifier(parameter.name) ||
            parameterTypes.contains(parameter.name) || !parsedType ||
            defaultValue == item.end() ||
            !ParseValue(*defaultValue, parameter.defaultValue) ||
            ((*parsedType == UiAnimationParameterType::Trigger ||
              *parsedType == UiAnimationParameterType::Bool) &&
             !std::holds_alternative<bool>(parameter.defaultValue)) ||
            (*parsedType == UiAnimationParameterType::Number &&
             !IsNumber(parameter.defaultValue))) {
            AddDiagnostic(result, "PXSDKUI1077",
                          "Animation parameter fields are invalid");
            continue;
        }
        parameter.type = *parsedType;
        parameterTypes.emplace(parameter.name, parameter.type);
        stateMachine.parameters.push_back(std::move(parameter));
    }

    std::unordered_set<std::string> stateIds;
    std::unordered_set<std::string> stateNames;
    for (const auto& item : *states) {
        UiAnimationState state;
        const auto position =
            item.is_object() ? item.find("position") : item.end();
        if (!item.is_object() || !ReadString(item, "id", state.id) ||
            !IsUuid(state.id) || !identities.insert(state.id).second ||
            !stateIds.insert(state.id).second ||
            !ReadString(item, "name", state.name) ||
            !stateNames.insert(state.name).second ||
            !ReadString(item, "clipId", state.clipId) ||
            !clipIds.contains(state.clipId) || position == item.end() ||
            !position->is_object() ||
            !ReadFiniteFloat(*position, "x", state.x) ||
            !ReadFiniteFloat(*position, "y", state.y)) {
            AddDiagnostic(result, "PXSDKUI1078",
                          "Animation state fields are invalid");
            continue;
        }
        stateMachine.states.push_back(std::move(state));
    }
    if (stateMachine.states.empty() ||
        !stateIds.contains(stateMachine.entryStateId))
        AddDiagnostic(result, "PXSDKUI1079",
                      "Animation stateMachine requires a valid entry state");

    for (const auto& item : *transitions) {
        UiAnimationTransition transition;
        const auto from =
            item.is_object() ? item.find("fromStateId") : item.end();
        const auto conditions =
            item.is_object() ? item.find("conditions") : item.end();
        const auto hasExitTime =
            item.is_object() ? item.find("hasExitTime") : item.end();
        const auto exitTime =
            item.is_object() ? item.find("exitTime") : item.end();
        const auto duration =
            item.is_object() ? item.find("duration") : item.end();
        const auto priority =
            item.is_object() ? item.find("priority") : item.end();
        if (!item.is_object() ||
            !ReadString(item, "id", transition.id) ||
            !IsUuid(transition.id) ||
            !identities.insert(transition.id).second ||
            from == item.end() ||
            (!from->is_null() && !from->is_string()) ||
            !ReadString(item, "toStateId", transition.toStateId) ||
            !stateIds.contains(transition.toStateId) ||
            conditions == item.end() || !conditions->is_array() ||
            hasExitTime == item.end() || !hasExitTime->is_boolean() ||
            exitTime == item.end() || !exitTime->is_number() ||
            duration == item.end() || !duration->is_number() ||
            priority == item.end() || !priority->is_number_integer()) {
            AddDiagnostic(result, "PXSDKUI1080",
                          "Animation transition fields are invalid");
            continue;
        }
        if (from->is_string()) {
            transition.fromStateId = from->get<std::string>();
            if (!IsUuid(*transition.fromStateId) ||
                !stateIds.contains(*transition.fromStateId)) {
                AddDiagnostic(result, "PXSDKUI1080",
                              "Animation transition source state is invalid");
                continue;
            }
        }
        transition.hasExitTime = hasExitTime->get<bool>();
        transition.exitTime = exitTime->get<float>();
        transition.duration = duration->get<float>();
        transition.priority = priority->get<int>();
        if (!std::isfinite(transition.exitTime) ||
            !std::isfinite(transition.duration) ||
            transition.exitTime < 0.0f || transition.exitTime > 1.0f ||
            transition.duration < 0.0f) {
            AddDiagnostic(result, "PXSDKUI1080",
                          "Animation transition timing is invalid");
            continue;
        }
        for (const auto& conditionValue : *conditions) {
            UiAnimationCondition condition;
            std::string operation;
            const auto expected = conditionValue.is_object()
                                      ? conditionValue.find("value")
                                      : conditionValue.end();
            const auto parsedOperation =
                conditionValue.is_object() &&
                        ReadString(conditionValue, "operator", operation)
                    ? ParseAnimationCondition(operation)
                    : std::nullopt;
            if (!conditionValue.is_object() ||
                !ReadString(conditionValue, "id", condition.id) ||
                !IsUuid(condition.id) ||
                !identities.insert(condition.id).second ||
                !ReadString(conditionValue, "parameter",
                            condition.parameter) ||
                !parameterTypes.contains(condition.parameter) ||
                !parsedOperation || expected == conditionValue.end() ||
                !ParseValue(*expected, condition.value)) {
                AddDiagnostic(result, "PXSDKUI1081",
                              "Animation condition fields are invalid");
                continue;
            }
            const auto type = parameterTypes.at(condition.parameter);
            const bool valid =
                (type == UiAnimationParameterType::Trigger &&
                 *parsedOperation ==
                     UiAnimationConditionOperator::Triggered &&
                 std::holds_alternative<bool>(condition.value)) ||
                (type == UiAnimationParameterType::Bool &&
                 (*parsedOperation ==
                      UiAnimationConditionOperator::Equal ||
                  *parsedOperation ==
                      UiAnimationConditionOperator::NotEqual) &&
                 std::holds_alternative<bool>(condition.value)) ||
                (type == UiAnimationParameterType::Number &&
                 *parsedOperation !=
                     UiAnimationConditionOperator::Triggered &&
                 IsNumber(condition.value));
            if (!valid) {
                AddDiagnostic(result, "PXSDKUI1082",
                              "Animation condition does not match its parameter");
                continue;
            }
            condition.operation = *parsedOperation;
            transition.conditions.push_back(std::move(condition));
        }
        stateMachine.transitions.push_back(std::move(transition));
    }
    result.document.animations = std::move(animations);
}

void ValidateBehaviorAnimationReferences(UiParseResult& result) {
    using Kind = UiBehaviorNodeKind;
    std::unordered_set<std::string> stateNames;
    std::unordered_set<std::string> clipIds;
    std::unordered_map<std::string, UiAnimationParameterType> parameters;
    if (result.document.animations) {
        for (const auto& clip : result.document.animations->clips)
            clipIds.insert(clip.id);
        for (const auto& state :
             result.document.animations->stateMachine.states)
            stateNames.insert(state.name);
        for (const auto& parameter :
             result.document.animations->stateMachine.parameters)
            parameters.emplace(parameter.name, parameter.type);
    }
    for (const auto& group : result.document.visualStateGroups)
        for (const auto& transition : group.transitions)
            if (transition.animationClipId &&
                !clipIds.contains(*transition.animationClipId))
                AddDiagnostic(
                    result, "PXSDKUI1087",
                    "Visual State transition animationClipId is unresolved");
    for (const auto& node : result.document.behaviorGraph.nodes) {
        if (node.kind == Kind::PlayAnimation ||
            node.kind == Kind::TravelAnimationState) {
            const char* property =
                node.kind == Kind::PlayAnimation ? "name" : "state";
            const auto* name = String(Property(node, property));
            if (!result.document.animations || !name ||
                (*name != "default" && *name != "embedded" &&
                 !stateNames.contains(*name)))
                AddDiagnostic(
                    result, "PXSDKUI1085",
                    "Behavior animation state must exist in this UI document");
        } else if (node.kind == Kind::SetAnimationParameter) {
            const auto* name = String(Property(node, "name"));
            const auto found =
                name ? parameters.find(*name) : parameters.end();
            const auto* value = Property(node, "value");
            const bool matches =
                found != parameters.end() && value &&
                ((found->second == UiAnimationParameterType::Trigger) ||
                 (found->second == UiAnimationParameterType::Bool &&
                  std::holds_alternative<bool>(*value)) ||
                 (found->second == UiAnimationParameterType::Number &&
                  IsNumber(*value)));
            if (!matches)
                AddDiagnostic(
                    result, "PXSDKUI1086",
                    "Behavior animation parameter must exist with a matching type");
        }
    }
}

}  // namespace px::sdk::ui_parse
