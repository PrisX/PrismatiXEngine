#include "Engine/Script/JavaScriptHostInternal.h"

// Extension state providers: capture, restore and migration.

namespace px::script {

namespace {

constexpr std::string_view kRenderTreeStateProvider =
    "$prismatix.render-tree";
constexpr std::string_view kRandomStateProvider = "$prismatix.random";

}  // namespace

Result<ExtensionStates> JavaScriptHost::Impl::CaptureStateProviders() {
    std::vector<std::string> ids;
    ids.reserve(stateProviders.size());
    for (const auto& [id, _] : stateProviders) ids.push_back(id);
    std::ranges::sort(ids);

    ExtensionStates snapshots;
    snapshots.reserve(ids.size());
    for (const auto& id : ids) {
        auto& provider = stateProviders.at(id);
        StateCallbackScope scope(*this);
        BeginExecution();
        JSValue result =
            JS_Call(context, provider.capture, JS_UNDEFINED, 0, nullptr);
        EndExecution();
        if (JS_IsException(result)) {
            const std::string details = Exception();
            JS_FreeValue(context, result);
            return Result<ExtensionStates>::Failure(ScriptDiagnostic(
                "PXJS7601", "Extension state capture failed",
                id + ": " + details, extensionId));
        }
        if (JS_IsPromise(result)) {
            JS_FreeValue(context, result);
            return Result<ExtensionStates>::Failure(ScriptDiagnostic(
                "PXJS7602",
                "Extension state capture must be synchronous", id,
                extensionId));
        }
        auto converted = FromJavaScript(result);
        JS_FreeValue(context, result);
        if (!converted || !IsJsonValue(*converted))
            return Result<ExtensionStates>::Failure(ScriptDiagnostic(
                "PXJS7603",
                "Extension state capture returned a non-JSON value", id,
                extensionId));
        snapshots.push_back({extensionId, id, provider.version,
                             converted->Clone()});
    }
    return Result<ExtensionStates>::Success(std::move(snapshots));
}

Status JavaScriptHost::Impl::RestoreStateProviders(
    const ExtensionStates& snapshots) {
    std::unordered_map<std::string, const ExtensionStateSnapshot*> saved;
    for (const auto& snapshot : snapshots) {
        if (snapshot.sourceId != extensionId || snapshot.providerId.empty() ||
            !saved.emplace(snapshot.providerId, &snapshot).second)
            return Status::Fail(ScriptDiagnostic(
                "PXJS7610",
                "Extension state checkpoint contains an invalid provider identity",
                snapshot.providerId, extensionId));
    }
    for (const auto& [id, _] : saved) {
        if (!stateProviders.contains(id))
            return Status::Fail(ScriptDiagnostic(
                "PXJS7611",
                "Saved extension state provider is no longer registered", id,
                extensionId));
    }

    std::vector<std::string> ids;
    ids.reserve(stateProviders.size());
    for (const auto& [id, _] : stateProviders) ids.push_back(id);
    std::ranges::sort(ids);
    for (const auto& id : ids) {
        auto& provider = stateProviders.at(id);
        const auto found = saved.find(id);
        Variant value;
        std::uint32_t version = 0;
        if (found != saved.end()) {
            value = found->second->state.Clone();
            version = found->second->version;
        }
        if (!IsJsonValue(value) || version > provider.version)
            return Status::Fail(ScriptDiagnostic(
                "PXJS7612",
                "Saved extension state version or value is incompatible", id,
                extensionId));

        StateCallbackScope scope(*this);
        if (version != provider.version) {
            if (JS_IsUndefined(provider.migrate))
                return Status::Fail(ScriptDiagnostic(
                    "PXJS7613",
                    "Extension state requires an explicit migration", id,
                    extensionId));
            JSValue arguments[] = {
                ToJavaScript(value), JS_NewUint32(context, version),
                JS_NewUint32(context, provider.version)};
            BeginExecution();
            JSValue migrated = JS_Call(context, provider.migrate,
                                       JS_UNDEFINED, 3, arguments);
            EndExecution();
            for (auto& argument : arguments)
                JS_FreeValue(context, argument);
            if (JS_IsException(migrated)) {
                const std::string details = Exception();
                JS_FreeValue(context, migrated);
                return Status::Fail(ScriptDiagnostic(
                    "PXJS7614", "Extension state migration failed",
                    id + ": " + details, extensionId));
            }
            if (JS_IsPromise(migrated)) {
                JS_FreeValue(context, migrated);
                return Status::Fail(ScriptDiagnostic(
                    "PXJS7615",
                    "Extension state migration must be synchronous", id,
                    extensionId));
            }
            auto converted = FromJavaScript(migrated);
            JS_FreeValue(context, migrated);
            if (!converted || !IsJsonValue(*converted))
                return Status::Fail(ScriptDiagnostic(
                    "PXJS7616",
                    "Extension state migration returned a non-JSON value",
                    id, extensionId));
            value = converted->Clone();
        }

        JSValue argument = ToJavaScript(value);
        BeginExecution();
        JSValue restored = JS_Call(context, provider.restore, JS_UNDEFINED,
                                   1, &argument);
        EndExecution();
        JS_FreeValue(context, argument);
        if (JS_IsException(restored)) {
            const std::string details = Exception();
            JS_FreeValue(context, restored);
            return Status::Fail(ScriptDiagnostic(
                "PXJS7617", "Extension state restore failed",
                id + ": " + details, extensionId));
        }
        if (JS_IsPromise(restored)) {
            JS_FreeValue(context, restored);
            return Status::Fail(ScriptDiagnostic(
                "PXJS7618",
                "Extension state restore must be synchronous", id,
                extensionId));
        }
        JS_FreeValue(context, restored);
    }
    return Status::Ok();
}

Result<ExtensionStates> JavaScriptHost::CaptureExtensionStateInCurrentRealm() {
    auto captured = m_impl->CaptureStateProviders();
    if (!captured) return captured;
    auto values = captured.TakeValue();
    if (m_impl->renderTree.Size() != 0)
        values.push_back({m_impl->extensionId,
                          std::string(kRenderTreeStateProvider), 1,
                          m_impl->renderTree.CaptureState()});
    if (m_impl->randomUsed) {
        char hex[17]{};
        (void)std::to_chars(hex, hex + 16, m_impl->randomState, 16);
        values.push_back({m_impl->extensionId, std::string(kRandomStateProvider), 1,
                          Variant(VariantObject{{"state", std::string(hex)}})});
    }
    return Result<ExtensionStates>::Success(std::move(values));
}

Result<ExtensionStates> JavaScriptHost::CaptureExtensionState() {
    ExtensionStates combined;
    auto append = [&combined](Result<ExtensionStates> captured)
        -> std::optional<std::vector<diag::Diagnostic>> {
        if (!captured) return captured.Diagnostics();
        auto values = captured.TakeValue();
        combined.insert(combined.end(),
                        std::make_move_iterator(values.begin()),
                        std::make_move_iterator(values.end()));
        return std::nullopt;
    };
    if (auto failure = append(CaptureExtensionStateInCurrentRealm()))
        return Result<ExtensionStates>::Failure(std::move(*failure));
    for (const auto& realm : m_impl->extensionRealms) {
        if (auto failure = append(realm->CaptureExtensionStateInCurrentRealm()))
            return Result<ExtensionStates>::Failure(std::move(*failure));
    }
    std::ranges::sort(combined, [](const auto& left, const auto& right) {
        return std::tie(left.sourceId, left.providerId) <
               std::tie(right.sourceId, right.providerId);
    });
    return Result<ExtensionStates>::Success(std::move(combined));
}

Status JavaScriptHost::RestoreExtensionStateInCurrentRealm(
    const ExtensionStates& state) {
    ExtensionStates providers;
    const ExtensionStateSnapshot* renderTree = nullptr;
    std::optional<std::uint64_t> random;
    providers.reserve(state.size());
    for (const auto& snapshot : state) {
        if (snapshot.providerId == kRandomStateProvider) {
            const auto* object = snapshot.state.AsObject();
            const auto found = object ? object->find("state") : VariantObject::const_iterator{};
            const auto* text = object && found != object->end() ? found->second.TryGet<std::string>() : nullptr;
            std::uint64_t value = 0;
            if (random || snapshot.version != 1 || snapshot.sourceId != m_impl->extensionId || !text ||
                text->empty() || text->size() > 16 ||
                std::from_chars(text->data(), text->data() + text->size(), value, 16).ptr !=
                    text->data() + text->size())
                return Status::Fail(ScriptDiagnostic(
                    "PXJS7624", "Saved random generator state is incompatible", snapshot.sourceId));
            random = value;
        } else if (snapshot.providerId == kRenderTreeStateProvider) {
            if (renderTree || snapshot.version != 1 ||
                snapshot.sourceId != m_impl->extensionId)
                return Status::Fail(ScriptDiagnostic(
                    "PXJS7623",
                    "Retained render tree checkpoint is incompatible",
                    snapshot.sourceId));
            renderTree = &snapshot;
        } else {
            providers.push_back(snapshot);
        }
    }
    ScriptRenderTree candidate;
    if (renderTree) {
        if (const Status restored = candidate.RestoreState(renderTree->state);
            !restored)
            return restored;
    }
    if (const Status restored = m_impl->RestoreStateProviders(providers);
        !restored)
        return restored;
    m_impl->renderTree = std::move(candidate);
    if (random) {
        (void)m_impl->RandomState();
        m_impl->randomState = *random;
        m_impl->randomUsed = true;
    } else {
        m_impl->randomState = m_impl->randomInitial.value_or(0);
        m_impl->randomUsed = false;
    }
    return Status::Ok();
}

Status JavaScriptHost::RestoreExtensionStateUnchecked(
    const ExtensionStates& state) {
    ExtensionStates local;
    std::unordered_map<JavaScriptHost*, ExtensionStates> grouped;
    std::set<std::pair<std::string, std::string>> identities;
    for (const auto& saved : state) {
        if (!identities.emplace(saved.sourceId, saved.providerId).second)
            return Status::Fail(ScriptDiagnostic(
                "PXJS7620",
                "Extension state checkpoint contains duplicate providers",
                saved.sourceId + ":" + saved.providerId));
        if (saved.sourceId.empty()) {
            local.push_back(saved);
            continue;
        }
        const auto realm = std::ranges::find_if(
            m_impl->extensionRealms, [&](const auto& candidate) {
                return candidate->m_impl->extensionId == saved.sourceId;
            });
        if (realm == m_impl->extensionRealms.end())
            return Status::Fail(ScriptDiagnostic(
                "PXJS7621", "Saved extension state realm is unavailable",
                saved.sourceId));
        grouped[realm->get()].push_back(saved);
    }
    if (Status restored = RestoreExtensionStateInCurrentRealm(local); !restored)
        return restored;
    for (const auto& realm : m_impl->extensionRealms) {
        if (Status restored = realm->RestoreExtensionStateInCurrentRealm(
                grouped[realm.get()]);
            !restored)
            return restored;
    }
    return Status::Ok();
}

Status JavaScriptHost::RestoreExtensionState(const ExtensionStates& state) {
    auto previous = CaptureExtensionState();
    if (!previous)
        return Status::Fail(previous.Diagnostics());
    const Status restored = RestoreExtensionStateUnchecked(state);
    if (restored) return restored;
    if (const Status rolledBack =
            RestoreExtensionStateUnchecked(previous.Value());
        !rolledBack) {
        diag::Emit(diag::Diagnostic{
            .severity = diag::Severity::Fatal,
            .code = "PXJS7622",
            .category = "Script.Restore",
            .message =
                "Extension state rollback could not recover the active realms"});
    }
    return restored;
}

}  // namespace px::script
