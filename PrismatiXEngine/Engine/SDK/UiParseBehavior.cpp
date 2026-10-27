#include "Engine/SDK/UiParseInternal.h"

#include "Engine/Core/IndexedPropertyPath.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace px::sdk::ui_parse {

namespace {

std::optional<UiBehaviorNodeKind> ParseBehaviorKind(
    const std::string_view value) {
    if (value == "signalEntry") return UiBehaviorNodeKind::SignalEntry;
    if (value == "action") return UiBehaviorNodeKind::Action;
    if (value == "sequence") return UiBehaviorNodeKind::Sequence;
    if (value == "branch") return UiBehaviorNodeKind::Branch;
    if (value == "delay") return UiBehaviorNodeKind::Delay;
    if (value == "constant") return UiBehaviorNodeKind::Constant;
    if (value == "compare") return UiBehaviorNodeKind::Compare;
    if (value == "boolean") return UiBehaviorNodeKind::Boolean;
    if (value == "getVariable") return UiBehaviorNodeKind::GetVariable;
    if (value == "setVariable") return UiBehaviorNodeKind::SetVariable;
    if (value == "getProperty") return UiBehaviorNodeKind::GetProperty;
    if (value == "setProperty") return UiBehaviorNodeKind::SetProperty;
    if (value == "playAnimation") return UiBehaviorNodeKind::PlayAnimation;
    if (value == "setAnimationParameter")
        return UiBehaviorNodeKind::SetAnimationParameter;
    if (value == "travelAnimationState")
        return UiBehaviorNodeKind::TravelAnimationState;
    return std::nullopt;
}

std::optional<UiBehaviorReentry> ParseBehaviorReentry(
    const std::string_view value) {
    if (value == "allow") return UiBehaviorReentry::Allow;
    if (value == "ignoreWhileRunning")
        return UiBehaviorReentry::IgnoreWhileRunning;
    if (value == "restart") return UiBehaviorReentry::Restart;
    return std::nullopt;
}

bool AllowedProperties(
    const UiBehaviorNode& node,
    const std::initializer_list<std::string_view> allowed) {
    return std::all_of(node.properties.begin(), node.properties.end(),
                       [&](const auto& item) {
                           return std::find(allowed.begin(), allowed.end(),
                                            item.first) != allowed.end();
                       });
}

bool ValidateBehaviorNode(const UiBehaviorNode& node,
                          const std::unordered_set<std::string>& uiNodeIds) {
    using Kind = UiBehaviorNodeKind;
    if (!std::isfinite(node.x) || !std::isfinite(node.y)) return false;
    if (node.kind != Kind::Action && !node.arguments.empty()) return false;
    if (node.kind == Kind::SignalEntry || node.kind == Kind::Sequence)
        return node.properties.empty();
    if (node.kind == Kind::Action) {
        const auto* action = String(Property(node, "action"));
        const auto* wait = Property(node, "wait");
        return AllowedProperties(node, {"action", "wait"}) && action &&
               KnownAction(*action) &&
               (!wait || std::holds_alternative<bool>(*wait));
    }
    if (node.kind == Kind::Branch) {
        const auto* condition = Property(node, "condition");
        return AllowedProperties(node, {"condition"}) &&
               (!condition || std::holds_alternative<bool>(*condition));
    }
    if (node.kind == Kind::Delay) {
        const auto seconds = Number(Property(node, "seconds"));
        return AllowedProperties(node, {"seconds"}) && seconds && *seconds >= 0.0;
    }
    if (node.kind == Kind::Constant)
        return AllowedProperties(node, {"value"}) && Property(node, "value");
    if (node.kind == Kind::Compare) {
        const auto* operation = String(Property(node, "operator"));
        static const std::unordered_set<std::string_view> operations = {
            "Equal", "NotEqual", "Less", "LessEqual", "Greater",
            "GreaterEqual"};
        return AllowedProperties(node, {"left", "right", "operator"}) &&
               operation && operations.contains(*operation);
    }
    if (node.kind == Kind::Boolean) {
        const auto* operation = String(Property(node, "operator"));
        const auto* left = Property(node, "left");
        const auto* right = Property(node, "right");
        return AllowedProperties(node, {"left", "right", "operator"}) &&
               operation &&
               (*operation == "Not" || *operation == "And" ||
                *operation == "Or") &&
               (!left || std::holds_alternative<bool>(*left)) &&
               (!right || std::holds_alternative<bool>(*right));
    }
    if (node.kind == Kind::GetVariable || node.kind == Kind::SetVariable) {
        const auto* name = String(Property(node, "name"));
        return AllowedProperties(
                   node, node.kind == Kind::GetVariable
                             ? std::initializer_list<std::string_view>{"name"}
                             : std::initializer_list<std::string_view>{"name",
                                                                       "value"}) &&
               name && IsIdentifier(*name) &&
               (node.kind == Kind::GetVariable || Property(node, "value"));
    }
    if (node.kind == Kind::GetProperty || node.kind == Kind::SetProperty) {
        const auto* target =
            Property(node, "target")
                ? std::get_if<UiNodeReferenceValue>(
                      Property(node, "target"))
                : nullptr;
        const auto* property = String(Property(node, "property"));
        const auto* value = Property(node, "value");
        return AllowedProperties(
                   node, node.kind == Kind::GetProperty
                             ? std::initializer_list<std::string_view>{
                                   "target", "property"}
                             : std::initializer_list<std::string_view>{
                                   "target", "property", "value"}) &&
               target && uiNodeIds.contains(target->nodeId) && property &&
               SupportedRuntimeProperty(*property) &&
               (node.kind == Kind::GetProperty ||
                (value && RuntimePropertyValueMatches(*property, *value)));
    }
    if (node.kind == Kind::PlayAnimation) {
        const auto* name = String(Property(node, "name"));
        const auto* wait = Property(node, "wait");
        return AllowedProperties(node, {"name", "wait"}) && name &&
               !name->empty() && (!wait || std::holds_alternative<bool>(*wait));
    }
    if (node.kind == Kind::SetAnimationParameter) {
        const auto* name = String(Property(node, "name"));
        return AllowedProperties(node, {"name", "value"}) && name &&
               IsIdentifier(*name) && Property(node, "value");
    }
    const auto* state = String(Property(node, "state"));
    const auto duration = Number(Property(node, "duration"));
    return AllowedProperties(node, {"state", "duration"}) && state &&
           !state->empty() && (!duration || *duration >= 0.0);
}

bool BehaviorOutputPin(const UiBehaviorNode& node,
                       const std::string_view pin) {
    using Kind = UiBehaviorNodeKind;
    if (node.kind == Kind::SignalEntry)
        return pin == "out" || pin.starts_with("arg:");
    if (node.kind == Kind::Action || node.kind == Kind::Delay ||
        node.kind == Kind::SetVariable || node.kind == Kind::SetProperty ||
        node.kind == Kind::PlayAnimation ||
        node.kind == Kind::SetAnimationParameter ||
        node.kind == Kind::TravelAnimationState)
        return pin == "out";
    if (node.kind == Kind::Sequence) return !pin.empty();
    if (node.kind == Kind::Branch) return pin == "true" || pin == "false";
    if (node.kind == Kind::Constant || node.kind == Kind::Compare ||
        node.kind == Kind::Boolean || node.kind == Kind::GetVariable ||
        node.kind == Kind::GetProperty)
        return pin == "value";
    return false;
}

bool BehaviorInputPin(const UiBehaviorNode& node,
                      const std::string_view pin) {
    using Kind = UiBehaviorNodeKind;
    if (node.kind == Kind::Action)
        return pin == "in" || pin.starts_with("arg:");
    if (node.kind == Kind::Sequence) return pin == "in";
    if (node.kind == Kind::SetVariable || node.kind == Kind::SetProperty ||
        node.kind == Kind::SetAnimationParameter)
        return pin == "in" || pin == "value";
    if (node.kind == Kind::Branch)
        return pin == "in" || pin == "condition";
    if (node.kind == Kind::Delay)
        return pin == "in" || pin == "seconds";
    if (node.kind == Kind::Compare)
        return pin == "left" || pin == "right";
    if (node.kind == Kind::Boolean)
        return pin == "left" || pin == "right";
    if (node.kind == Kind::PlayAnimation ||
        node.kind == Kind::TravelAnimationState)
        return pin == "in";
    return false;
}

bool FlowOutputPin(const UiBehaviorNode& node,
                   const std::string_view pin) {
    using Kind = UiBehaviorNodeKind;
    if (node.kind == Kind::SignalEntry || node.kind == Kind::Action ||
        node.kind == Kind::Delay || node.kind == Kind::SetVariable ||
        node.kind == Kind::SetProperty ||
        node.kind == Kind::PlayAnimation ||
        node.kind == Kind::SetAnimationParameter ||
        node.kind == Kind::TravelAnimationState)
        return pin == "out";
    if (node.kind == Kind::Sequence) return !pin.empty();
    if (node.kind == Kind::Branch) return pin == "true" || pin == "false";
    return false;
}

}  // namespace

void ParseBehaviorSections(
    const Json& root, UiParseResult& result,
    std::unordered_set<std::string>& identities,
    const std::unordered_map<std::string, const UiNode*>& uiNodes) {
    const auto graphValue = root.find("behaviorGraph");
    if (graphValue != root.end()) {
        if (!graphValue->is_object()) {
            AddDiagnostic(result, "PXSDKUI1050",
                          "UI document behaviorGraph must be an object");
        } else {
            const auto nodes = graphValue->find("nodes");
            const auto links = graphValue->find("links");
            const auto groups = graphValue->find("groups");
            if (nodes == graphValue->end() || !nodes->is_array() ||
                links == graphValue->end() || !links->is_array() ||
                groups == graphValue->end() || !groups->is_array()) {
                AddDiagnostic(
                    result, "PXSDKUI1051",
                    "Behavior Graph requires nodes, links, and groups arrays");
            } else {
                for (const auto& item : *nodes) {
                    UiBehaviorNode node;
                    std::string kind;
                    const auto position = item.is_object()
                                              ? item.find("position")
                                              : item.end();
                    const auto properties = item.is_object()
                                                ? item.find("properties")
                                                : item.end();
                    const auto arguments = item.is_object()
                                               ? item.find("arguments")
                                               : item.end();
                    const auto parsedKind =
                        item.is_object() && ReadString(item, "kind", kind)
                            ? ParseBehaviorKind(kind)
                            : std::nullopt;
                    if (!kind.empty() && !parsedKind) {
                        AddDiagnostic(
                            result, "PXSDKUI1059",
                            "Unsupported Behavior node kind cannot execute: " +
                                kind);
                        continue;
                    }
                    if (!item.is_object() ||
                        !ReadString(item, "id", node.id) ||
                        !IsUuid(node.id) ||
                        !identities.insert(node.id).second || !parsedKind ||
                        position == item.end() || !position->is_object() ||
                        !ReadFiniteFloat(*position, "x", node.x) ||
                        !ReadFiniteFloat(*position, "y", node.y) ||
                        properties == item.end() ||
                        !ReadValueMap(*properties, node.properties) ||
                        arguments == item.end() ||
                        !ReadValueMap(*arguments, node.arguments)) {
                        AddDiagnostic(
                            result, "PXSDKUI1052",
                            "Behavior node requires a unique UUID, named kind, "
                            "finite position, properties, and arguments");
                        continue;
                    }
                    node.kind = *parsedKind;
                    result.document.behaviorGraph.nodes.push_back(
                        std::move(node));
                }
                for (const auto& item : *links) {
                    UiBehaviorLink link;
                    if (!item.is_object() ||
                        !ReadString(item, "id", link.id) ||
                        !IsUuid(link.id) ||
                        !identities.insert(link.id).second ||
                        !ReadString(item, "fromNodeId", link.fromNodeId) ||
                        !IsUuid(link.fromNodeId) ||
                        !ReadString(item, "fromPin", link.fromPin) ||
                        !ReadString(item, "toNodeId", link.toNodeId) ||
                        !IsUuid(link.toNodeId) ||
                        !ReadString(item, "toPin", link.toPin)) {
                        AddDiagnostic(result, "PXSDKUI1053",
                                      "Behavior link fields are invalid");
                        continue;
                    }
                    result.document.behaviorGraph.links.push_back(
                        std::move(link));
                }
                for (const auto& item : *groups) {
                    UiBehaviorGroup group;
                    const auto bounds =
                        item.is_object() ? item.find("bounds") : item.end();
                    if (!item.is_object() ||
                        !ReadString(item, "id", group.id) ||
                        !IsUuid(group.id) ||
                        !identities.insert(group.id).second ||
                        !ReadString(item, "title", group.title) ||
                        bounds == item.end() || !bounds->is_object() ||
                        !ReadFiniteFloat(*bounds, "x", group.bounds.x) ||
                        !ReadFiniteFloat(*bounds, "y", group.bounds.y) ||
                        !ReadFiniteFloat(*bounds, "width",
                                         group.bounds.width) ||
                        !ReadFiniteFloat(*bounds, "height",
                                         group.bounds.height) ||
                        group.bounds.width <= 0.0f ||
                        group.bounds.height <= 0.0f) {
                        AddDiagnostic(result, "PXSDKUI1054",
                                      "Behavior group fields are invalid");
                        continue;
                    }
                    result.document.behaviorGraph.groups.push_back(
                        std::move(group));
                }
            }
        }
    }

    std::unordered_map<std::string, const UiBehaviorNode*> graphNodes;
    std::unordered_set<std::string> uiNodeIds;
    for (const auto& [id, _] : uiNodes) uiNodeIds.insert(id);
    for (const auto& node : result.document.behaviorGraph.nodes) {
        graphNodes.emplace(node.id, &node);
        if (!ValidateBehaviorNode(node, uiNodeIds))
            AddDiagnostic(result, "PXSDKUI1055",
                          "Behavior node properties do not match its named kind");
    }
    std::unordered_set<std::string> occupiedInputs;
    std::unordered_map<std::string, std::vector<std::string>> flow;
    for (const auto& link : result.document.behaviorGraph.links) {
        const auto from = graphNodes.find(link.fromNodeId);
        const auto to = graphNodes.find(link.toNodeId);
        const std::string input = link.toNodeId + "/" + link.toPin;
        if (from == graphNodes.end() || to == graphNodes.end() ||
            link.fromNodeId == link.toNodeId ||
            !BehaviorOutputPin(*from->second, link.fromPin) ||
            !BehaviorInputPin(*to->second, link.toPin) ||
            !occupiedInputs.insert(input).second) {
            AddDiagnostic(result, "PXSDKUI1056",
                          "Behavior link endpoint or pin is invalid");
            continue;
        }
        if (FlowOutputPin(*from->second, link.fromPin)) {
            if (link.toPin != "in")
                AddDiagnostic(result, "PXSDKUI1057",
                              "Behavior flow output must connect to a flow input");
            else flow[link.fromNodeId].push_back(link.toNodeId);
        }
    }
    std::unordered_set<std::string> visiting;
    std::unordered_set<std::string> visited;
    const auto hasCycle = [&](const auto& self,
                              const std::string& id) -> bool {
        if (visiting.contains(id)) return true;
        if (visited.contains(id)) return false;
        visiting.insert(id);
        for (const auto& next : flow[id])
            if (self(self, next)) return true;
        visiting.erase(id);
        visited.insert(id);
        return false;
    };
    for (const auto& [id, _] : graphNodes)
        if (hasCycle(hasCycle, id)) {
            AddDiagnostic(result, "PXSDKUI1058",
                          "Behavior Graph flow cannot contain a cycle");
            break;
        }

    const auto triggers = root.find("behaviorTriggers");
    if (triggers == root.end()) return;
    if (!triggers->is_array()) {
        AddDiagnostic(result, "PXSDKUI1060",
                      "UI document behaviorTriggers must be an array");
        return;
    }
    std::unordered_set<std::string> triggerSources;
    for (const auto& item : *triggers) {
        UiBehaviorTrigger trigger;
        std::string reentry;
        const auto parsedReentry =
            item.is_object() && ReadString(item, "reentry", reentry)
                ? ParseBehaviorReentry(reentry)
                : std::nullopt;
        if (!item.is_object() || !ReadString(item, "id", trigger.id) ||
            !IsUuid(trigger.id) || !identities.insert(trigger.id).second ||
            !ReadString(item, "nodeId", trigger.nodeId) ||
            !IsUuid(trigger.nodeId) ||
            !ReadString(item, "signal", trigger.signal) ||
            !ReadString(item, "entryNodeId", trigger.entryNodeId) ||
            !IsUuid(trigger.entryNodeId) || !parsedReentry) {
            AddDiagnostic(result, "PXSDKUI1061",
                          "Behavior trigger fields are invalid");
            continue;
        }
        trigger.reentry = *parsedReentry;
        const auto source = uiNodes.find(trigger.nodeId);
        const auto entry = graphNodes.find(trigger.entryNodeId);
        const std::string sourceSignal = trigger.nodeId + "/" + trigger.signal;
        const bool dynamicSignal =
            source != uiNodes.end() &&
            source->second->runtimeType.has_value() &&
            !source->second->runtimeType->empty() && !trigger.signal.empty() &&
            trigger.signal.size() <= 128;
        if (source == uiNodes.end() ||
            !(ValidSignal(source->second->kind, trigger.signal) ||
              dynamicSignal) ||
            entry == graphNodes.end() ||
            entry->second->kind != UiBehaviorNodeKind::SignalEntry ||
            !triggerSources.insert(sourceSignal).second) {
            AddDiagnostic(
                result, "PXSDKUI1062",
                "Behavior trigger must reference one valid signal and Signal Entry");
            continue;
        }
        result.document.behaviorTriggers.push_back(std::move(trigger));
    }
}

}  // namespace px::sdk::ui_parse
