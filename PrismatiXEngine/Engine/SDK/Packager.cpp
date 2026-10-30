#include "Engine/SDK/PackagerInternal.h"

// Planning and running a package request: inputs, save identity, the
// package manifest and content index, the runtime and the distribution layout.

namespace px::sdk::packager {

namespace {

std::filesystem::path PackagedPlayerName(const PackageRequest& request) {
    if (request.executableName.empty()) return request.playerExecutable.filename();
    return Utf8Path(request.executableName + px::PathToUtf8(request.playerExecutable.extension()));
}

// The platform a request packs for: its targetPlatform, else this host.
branding::LayoutPlatform TargetPlatform(const PackageRequest& request) {
    if (request.targetPlatform.empty()) return branding::HostLayoutPlatform();
    return branding::TargetLayoutPlatform(request.targetPlatform).value_or(branding::LayoutPlatform::Other);
}

// How the target platform lays out the distribution (PackageBranding.h).
branding::LayoutRequest DistributionLayout(const PackageRequest& request) {
    const std::string player = px::PathToUtf8(PackagedPlayerName(request));
    const std::string displayName = request.productName.empty() ? request.title : request.productName;
    std::string appName = request.executableName;
    if (appName.empty())
        appName = PortableExecutableName(displayName) ? displayName
                                                      : px::PathToUtf8(Utf8Path(player).stem());
    return {.platform = TargetPlatform(request),
            .playerFile = player,
            .displayName = displayName,
            .version = request.version,
            .companyName = request.companyName,
            .copyright = request.copyright,
            .engineFolder = request.layout == "bundled" ? request.engineFolder : std::string{},
            .platformLayout = request.platformLayout,
            .icon = request.icon,
            .bundleIdentifier = request.bundleIdentifier.empty()
                ? branding::DefaultBundleIdentifier(request.gameId) : request.bundleIdentifier,
            .appName = appName};
}

Key DeriveKey(const std::string_view passphrase) { return Sha256Text(passphrase).value_or(Key{}); }

bool CouldBeJson(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return true;  // The subsequent read reports the actual failure.
    std::array<unsigned char, 4096> prefix{};
    input.read(reinterpret_cast<char*>(prefix.data()),
               static_cast<std::streamsize>(prefix.size()));
    const auto count = static_cast<std::size_t>(input.gcount());
    std::size_t offset = 0;
    if (count >= 3 && prefix[0] == 0xef && prefix[1] == 0xbb &&
        prefix[2] == 0xbf) offset = 3;
    for (; offset < count; ++offset) {
        const unsigned char value = prefix[offset];
        if (value == ' ' || value == '\t' || value == '\r' || value == '\n')
            continue;
        return value == '{' || value == '[' || value == '"' || value == '-' ||
               (value >= '0' && value <= '9') || value == 't' || value == 'f' ||
               value == 'n';
    }
    // A long whitespace prefix may still precede a valid JSON value.
    return !input.eof();
}

std::string ShardCacheName(const std::uint32_t index,
                           const std::uint32_t count) {
    if (count == 1) return "entry-cache.json";
    return "entry-cache-" + (index < 10 ? std::string("0") : std::string{}) +
           std::to_string(index) + ".json";
}

std::uint32_t ArchiveShardForUri(const std::string_view uri,
                                  const std::uint32_t count) {
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char value : uri) {
        hash ^= value;
        hash *= 1099511628211ull;
    }
    return static_cast<std::uint32_t>(hash % count);
}

struct PreviousPersistence {
    std::vector<detail::PackagePersistenceReader> readers;
    std::vector<std::string> compatibleSaveFingerprints;
    std::string packageFingerprint;
    std::string contentVersion;
    std::string manifestSha256;
    std::uint32_t saveVersion = 0;
    std::string error;
};

PreviousPersistence ParsePreviousPersistence(
    const std::string_view text, const std::string_view gameId) {
    PreviousPersistence result;
    if (text.empty() || text.size() > 4 * 1024 * 1024) {
        result.error = "The previous package manifest has an invalid size";
        return result;
    }
    const auto parsed = detail::ParsePackageManifest(text);
    if (!parsed.Valid()) {
        result.error =
            "The previous package manifest is unreadable; refusing to discard its persistence reader";
        return result;
    }
    const auto& manifest = parsed.manifest;
    if (manifest.gameId != gameId) return result;
    const auto digest = Sha256Text(text);
    if (!digest) {
        result.error = "The previous package manifest could not be hashed";
        return result;
    }
    result.manifestSha256 = Hex(*digest);
    result.packageFingerprint = manifest.packageFingerprint;
    result.contentVersion = manifest.contentVersion;
    result.saveVersion = manifest.saveVersion;
    if (manifest.persistenceKeyId.empty()) {
        if (manifest.encrypted && !manifest.archiveKey.empty()) {
            result.readers.push_back(
                {"legacy-archive-v1", manifest.archiveKey});
        } else {
            result.readers.push_back(
                {"legacy-fingerprint-v1", manifest.packageFingerprint});
        }
    } else {
        result.readers = manifest.legacyPersistenceReaders;
        result.compatibleSaveFingerprints =
            manifest.compatibleSaveFingerprints;
    }
    return result;
}

PreviousPersistence DiscoverPreviousPersistence(
    const std::filesystem::path& outputDir, const std::string_view gameId) {
    PreviousPersistence result;
    const auto path = outputDir / "Package/manifest.json";
    std::error_code error;
    if (!std::filesystem::exists(path, error)) return result;
    if (error || !std::filesystem::is_regular_file(path, error)) {
        result.error = "The previous package manifest could not be inspected";
        return result;
    }
    const auto size = std::filesystem::file_size(path, error);
    if (error || size == 0 || size > 4 * 1024 * 1024) {
        result.error = "The previous package manifest has an invalid size";
        return result;
    }
    const auto text = ReadTextFile(path, size);
    if (!text) {
        result.error = "The previous package manifest could not be read";
        return result;
    }
    return ParsePreviousPersistence(*text, gameId);
}

std::string UuidFromFingerprint(const std::string_view fingerprint) {
    std::string uuid(fingerprint.substr(0, 32));
    if (uuid.size() < 32) uuid.append(32 - uuid.size(), '0');
    uuid[12] = '4';
    const unsigned int variant = static_cast<unsigned int>(std::isdigit(static_cast<unsigned char>(uuid[16])) ? uuid[16] - '0' : std::tolower(static_cast<unsigned char>(uuid[16])) - 'a' + 10);
    static constexpr char hex[] = "0123456789abcdef";
    uuid[16] = hex[(variant & 0x3u) | 0x8u];
    uuid.insert(8, "-");
    uuid.insert(13, "-");
    uuid.insert(18, "-");
    uuid.insert(23, "-");
    return uuid;
}

detail::PackageManifest BuildPackageManifest(const PackageRequest& request,
                                     const std::string& packageFingerprint,
                                     const std::string& encryptionKey,
                                     const std::vector<ArchiveEntry>& entries,
                                     std::vector<detail::PackageArchiveMount> archives,
                                     std::vector<detail::PackageCustomEffect> customEffects,
                                     std::vector<detail::PackagePersistenceReader>
                                         legacyPersistenceReaders,
                                     std::vector<std::string>
                                         compatibleSaveFingerprints) {
    auto routesInOrder = request.routes;
    std::sort(routesInOrder.begin(), routesInOrder.end(), [](const auto& left, const auto& right) { return left.id < right.id; });
    detail::PackageManifest manifest;
    manifest.engineVersion = std::string(::px::sdk::kEngineVersion);
    manifest.gameId = request.gameId;
    manifest.title = request.title;
    manifest.width = request.width;
    manifest.height = request.height;
    manifest.startRuntimeIr = request.startScript;
    manifest.sourceMap = request.sourceMap;
    manifest.startRoute = request.startRoute;
    manifest.contentVersion = request.contentVersion;
    manifest.saveVersion = request.saveVersion;
    manifest.graphicsTier = request.graphicsTier;
    manifest.saveMigrations = request.saveMigrations;
    manifest.extensions = request.extensions;
    manifest.customEffects = std::move(customEffects);
    manifest.packageFingerprint = packageFingerprint;
    manifest.persistenceDataId = request.gameId;
    manifest.persistenceKeyId = "game-data-v1";
    manifest.legacyPersistenceReaders =
        std::move(legacyPersistenceReaders);
    manifest.compatibleSaveFingerprints =
        std::move(compatibleSaveFingerprints);
    manifest.encrypted = request.encryption;
    manifest.archiveKey = request.encryption ? encryptionKey : std::string{};
    manifest.publisherPublicKey = request.publisherPublicKey;
    manifest.archives = std::move(archives);
    manifest.looseContent = request.looseContent;
    for (const auto& route : routesInOrder) {
        const auto archived = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.uri == route.scene; });
        const auto sceneBytes = archived == entries.end()
                                    ? std::optional<Bytes>{}
                                    : ReadArchiveEntry(*archived);
        const auto sceneText = sceneBytes
                                   ? std::optional<std::string>(std::string(
                                         sceneBytes->begin(), sceneBytes->end()))
                                   : std::optional<std::string>{};
        const auto sceneId = sceneText ? PlayerUiSceneId(*sceneText) : std::optional<std::string>{};
        manifest.routes.push_back(
            {route.id, sceneId.value_or(UuidFromFingerprint(packageFingerprint)),
             route.scene});
    }
    return manifest;
}

bool RuntimeLibrary(const std::filesystem::path& path, const branding::LayoutPlatform platform) {
    const std::string filename = Lower(px::PathToUtf8(path.filename()));
    // Sanitizer runtimes sit beside instrumented test builds; no shipped
    // binary loads them.
    if (filename == "dxil.dll" ||
        filename.find("spirv-cross") != std::string::npos ||
        filename.starts_with("clang_rt."))
        return false;
    const std::string extension = Lower(px::PathToUtf8(path.extension()));
    switch (platform) {
        case branding::LayoutPlatform::Windows: return extension == ".dll";
        case branding::LayoutPlatform::MacOS: return extension == ".dylib";
        case branding::LayoutPlatform::Linux:
            return extension == ".so" || px::PathToUtf8(path.filename()).find(".so.") != std::string::npos;
        default: return false;
    }
}

PackageRunResult Fail(const PackageRequest& request, const PackageEventSink& sink, std::string code, std::string message, const bool retryable = false) {
    PackageDiagnostic diagnostic{std::move(code), std::move(message), retryable};
    PackageEvent event;
    event.kind = PackageEventKind::Failed;
    event.requestId = request.requestId;
    event.code = diagnostic.code;
    event.message = diagnostic.message;
    event.retryable = diagnostic.retryable;
    event.diagnostics.push_back(diagnostic);
    Emit(sink, std::move(event));
    PackageRunResult result;
    result.exitCode = PackageExitCode::Failed;
    result.diagnostics.push_back(std::move(diagnostic));
    return result;
}

PackageRunResult Fail(const PackageRequest& request, const PackageEventSink& sink,
                      std::vector<PackageDiagnostic> diagnostics) {
    PackageRunResult result;
    result.exitCode = PackageExitCode::Failed;
    result.diagnostics = std::move(diagnostics);
    PackageEvent event;
    event.kind = PackageEventKind::Failed;
    event.requestId = request.requestId;
    event.diagnostics = result.diagnostics;
    if (!event.diagnostics.empty()) {
        event.code = event.diagnostics.front().code;
        event.message = event.diagnostics.front().message;
        event.retryable = event.diagnostics.front().retryable;
    }
    Emit(sink, std::move(event));
    return result;
}

PackageRunResult Cancel(const PackageRequest& request, const PackageEventSink& sink, std::string message) {
    PackageEvent event;
    event.kind = PackageEventKind::Cancelled;
    event.requestId = request.requestId;
    event.message = message;
    Emit(sink, std::move(event));
    PackageRunResult result;
    result.exitCode = PackageExitCode::Cancelled;
    return result;
}

std::filesystem::path UniqueSibling(const std::filesystem::path& output, const std::string_view label, const std::string_view requestId) {
    const auto digest = Sha256Text(std::string(requestId) + "|" + px::PathToUtf8(output) + "|" + std::string(label));
    const std::string suffix = digest ? Hex(*digest).substr(0, 16) : std::string("0000000000000000");
    return output.parent_path() / Utf8Path(px::PathToUtf8(output.filename()) + "." + std::string(label) + "-" + suffix);
}

}  // namespace

}  // namespace px::sdk::packager

namespace px::sdk {

using namespace packager;

PackageRunResult ValidatePackageRequest(const PackageRequest& request,
                                        const PackageEventSink& eventSink,
                                        const PackageValidationDepth depth) {
    EmitProgress(request, eventSink, "validate", 0, request.inputs.size(),
                 "Validating package request");
    auto validated = Validate(request, eventSink, depth);
    if (validated.cancelled)
        return Cancel(request, eventSink,
                      "Package validation was cancelled while checking inputs");
    if (!validated.diagnostics.empty())
        return Fail(request, eventSink, std::move(validated.diagnostics));
    if (Cancelled(request))
        return Cancel(request, eventSink,
                      "Package validation was cancelled after checking inputs");
    PackageEvent completed;
    completed.kind = PackageEventKind::Validated;
    completed.requestId = request.requestId;
    completed.inputCount = validated.inputs.size();
    completed.deferredMediaCount = validated.deferredMediaCount;
    Emit(eventSink, std::move(completed));
    PackageRunResult result;
    result.exitCode = PackageExitCode::Completed;
    return result;
}

// Keep the package identity and resource inventory independent of archive
// writing. A content-only update can use this same plan without first writing
// a second complete distribution.
struct PackageContentPlan {
    std::vector<ArchiveEntry> entries;
    std::vector<detail::PackageCustomEffect> customEffects;
    std::vector<detail::PackagePersistenceReader> legacyPersistenceReaders;
    std::vector<std::string> compatibleSaveFingerprints;
    std::string packageFingerprint;
    std::string encryptionKey;
};

bool PreparePackageContent(const PackageRequest& request,
                           const PackageEventSink& eventSink,
                           std::vector<ValidatedInput> inputs,
                           PreviousPersistence previousPersistence,
                           PackageContentPlan& plan,
                           PackageRunResult& failure) {
    const auto reject = [&](std::string code, std::string message,
                            const bool retryable = false) {
        failure = Fail(request, eventSink, std::move(code),
                       std::move(message), retryable);
        return false;
    };
    std::sort(inputs.begin(), inputs.end(), [](const auto& left, const auto& right) {
        return left.input.uri < right.input.uri;
    });
    auto& entries = plan.entries;
    entries.reserve(inputs.size());
    std::string identityMaterial =
        "PrismatiXPackageManifest|2|" + std::string(::px::sdk::kEngineVersion) + "|" + request.gameId + "|" +
        request.contentVersion + "|" + std::to_string(request.saveVersion) + "|" +
        request.startScript + "|" + request.sourceMap + "|" + request.startRoute + "|" +
        request.graphicsTier + "|" +
        std::to_string(request.width) + "x" + std::to_string(request.height);
    auto identityRoutes = request.routes;
    std::sort(identityRoutes.begin(), identityRoutes.end(), [](const auto& left,
                                                               const auto& right) {
        return left.id < right.id;
    });
    for (const auto& route : identityRoutes)
        identityMaterial += "|route|" + route.id + "|" + route.scene;
    for (const auto& extension : request.extensions)
        identityMaterial += "|extension|" + extension;
    if (!request.publisherPublicKey.empty())
        identityMaterial += "|publisher-key|" + request.publisherPublicKey;
    auto identityMigrations = request.saveMigrations;
    std::sort(identityMigrations.begin(), identityMigrations.end(),
              [](const auto& left, const auto& right) {
                  return left.id < right.id;
              });
    for (const auto& migration : identityMigrations) {
        identityMaterial +=
            "|save-migration|" + migration.id + "|" +
            migration.fromContentVersion + "|" +
            std::to_string(migration.fromSaveVersion) + "|" +
            migration.toContentVersion + "|" +
            std::to_string(migration.toSaveVersion) + "|" +
            migration.asset;
    }
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        if (Cancelled(request)) {
            failure = Cancel(request, eventSink,
                             "Packaging was cancelled while reading inputs");
            return false;
        }
        const auto& input = inputs[index];
        if (!request.looseContent || index % 512 == 0)
            EmitProgress(request, eventSink, "archive", index, inputs.size(),
                         "Preparing " + input.input.uri);
        // Publishing defers source hashing until a verified read, archive
        // writing, or whole-shard reuse. JSON bytes also influence package
        // identity, so this read must match the declared fingerprint.
        std::string contentFingerprint = Lower(input.input.fingerprint);
        // A loose development package identifies documents by their bytes.
        if (!request.looseContent && input.input.size <= 16ull * 1024ull * 1024ull &&
            CouldBeJson(input.source)) {
            const auto bytes = ReadFile(input.source, input.input.size);
            if (!bytes)
                return reject("PXPKG1305",
                              "An input changed while packaging: " + input.input.uri,
                              true);
            const auto sourceDigest = Sha256Bytes(bytes->data(), bytes->size());
            if (!sourceDigest ||
                Hex(*sourceDigest) != Lower(input.input.fingerprint))
                return reject("PXPKG1305",
                              "An input changed while packaging: " + input.input.uri,
                              true);
            const Json normalized = Json::parse(
                std::string(bytes->begin(), bytes->end()), nullptr, false);
            if (!normalized.is_discarded()) {
                const std::string canonical = normalized.dump();
                if (const auto digest = Sha256Text(canonical))
                    contentFingerprint = Hex(*digest);
            }
        }
        entries.push_back(ArchiveEntry{.uri = input.input.uri,
                                       .source = input.source,
                                       .size = input.input.size,
                                       .fingerprint =
                                           Lower(input.input.fingerprint)});
        identityMaterial += "|" + input.input.uri + "|" + contentFingerprint;
    }
    auto customEffects = CompileCustomEffects(entries, TargetPlatform(request));
    if (!customEffects.diagnostics.empty()) {
        const auto& first = customEffects.diagnostics.front();
        return reject(first.code, first.message, first.retryable);
    }
    entries.erase(
        std::remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
            return customEffects.sourceAssets.contains(entry.uri);
        }),
        entries.end());
    for (auto& artifact : customEffects.artifacts) {
        if (FindArchiveEntry(entries, artifact.uri))
            return reject("PXPKG1511",
                          "Generated shader artifact collides with a project input: " +
                              artifact.uri);
        const auto digest = Sha256Bytes(artifact.data.data(), artifact.data.size());
        if (!digest) return reject("PXPKG1306", "SHA-256 is unavailable");
        artifact.fingerprint = Hex(*digest);
        identityMaterial += "|shader-artifact|" + artifact.uri + "|" + artifact.fingerprint;
        entries.push_back(std::move(artifact));
    }
    std::ranges::sort(entries, {}, &ArchiveEntry::uri);
    const auto packageDigest = Sha256Text(identityMaterial);
    if (!packageDigest) return reject("PXPKG1306", "SHA-256 is unavailable");
    plan.packageFingerprint = Hex(*packageDigest);
    // Both the distribution being replaced and the project's recorded release
    // lineage may know earlier builds; saves from either stay loadable.
    PreviousPersistence lineage;
    if (request.saveLineage) {
        lineage.packageFingerprint = request.saveLineage->packageFingerprint;
        lineage.contentVersion = request.saveLineage->contentVersion;
        lineage.saveVersion = request.saveLineage->saveVersion;
        lineage.compatibleSaveFingerprints =
            request.saveLineage->compatibleSaveFingerprints;
        for (const auto& reader : request.saveLineage->legacyReaders)
            lineage.readers.push_back({reader.keyId, reader.secret});
    }
    auto& compatibleSaveFingerprints = plan.compatibleSaveFingerprints;
    auto& legacyPersistenceReaders = plan.legacyPersistenceReaders;
    for (auto* previous : {&previousPersistence, &lineage}) {
        for (auto& reader : previous->readers) {
            if (std::ranges::none_of(legacyPersistenceReaders, [&](const auto& known) {
                    return known.keyId == reader.keyId &&
                           known.secret == reader.secret;
                }))
                legacyPersistenceReaders.push_back(std::move(reader));
        }
        if (previous->contentVersion != request.contentVersion ||
            previous->saveVersion != request.saveVersion)
            continue;
        compatibleSaveFingerprints.insert(
            compatibleSaveFingerprints.end(),
            previous->compatibleSaveFingerprints.begin(),
            previous->compatibleSaveFingerprints.end());
        if (!previous->packageFingerprint.empty())
            compatibleSaveFingerprints.push_back(previous->packageFingerprint);
    }
    if (legacyPersistenceReaders.size() > 64)
        return reject("PXPKG1429",
                      "The legacy save reader history exceeds 64 releases");
    std::erase(compatibleSaveFingerprints, plan.packageFingerprint);
    std::ranges::sort(compatibleSaveFingerprints);
    compatibleSaveFingerprints.erase(
        std::unique(compatibleSaveFingerprints.begin(),
                    compatibleSaveFingerprints.end()),
        compatibleSaveFingerprints.end());
    if (compatibleSaveFingerprints.size() > 64)
        return reject("PXPKG1428",
                      "The same-version save fingerprint history exceeds 64 releases");
    plan.customEffects = std::move(customEffects.manifests);
    plan.encryptionKey = "pxpkg-" + Hex(DeriveKey(
        "PrismatiXPackage|" + identityMaterial));
    return true;
}

bool WriteContentIndex(std::ostream& output, const PackageRequest& request,
                       const std::string_view packageFingerprint,
                       const std::vector<ArchiveEntry>& entries) {
    output << "{\"format\":\"PrismatiXContentIndex\",\"schemaRevision\":1,"
           << "\"gameId\":" << Json(request.gameId).dump()
           << ",\"packageFingerprint\":" << Json(packageFingerprint).dump()
           << ",\"entries\":[";
    bool firstEntry = true;
    for (const auto& entry : entries) {
        if (!firstEntry) output << ',';
        firstEntry = false;
        output << Json{
            {"uri", entry.uri},
            {"fingerprint", entry.fingerprint},
            {"size", entry.size},
            {"archive", ShardArchiveName(
                ArchiveShardForUri(entry.uri, request.archiveShards),
                request.archiveShards)}}.dump();
        if (!output || output.tellp() >
                static_cast<std::streamoff>(128ull * 1024ull * 1024ull))
            return false;
    }
    output << "]}";
    output.flush();
    return output && output.tellp() <=
        static_cast<std::streamoff>(128ull * 1024ull * 1024ull);
}

PackagePlanResult PlanPackageRequest(const PackageRequest& request,
                                     const PackageEventSink& eventSink,
                                     const PackageValidationDepth depth,
                                     const std::string_view previousManifestJson) {
    PackagePlanResult result;
    EmitProgress(request, eventSink, "validate", 0, request.inputs.size(),
                 "Validating package request for a content plan");
    auto validated = Validate(request, eventSink, depth,
                              depth == PackageValidationDepth::Structural);
    if (validated.cancelled) {
        result.diagnostics.push_back({"PXPKG1300", "Package planning was cancelled"});
        return result;
    }
    if (!validated.diagnostics.empty()) {
        result.diagnostics = std::move(validated.diagnostics);
        return result;
    }
    const auto persistenceSource = DistributionDataRoot(request.cacheSourceDir.empty()
        ? request.outputDir : request.cacheSourceDir);
    auto previousPersistence = previousManifestJson.empty()
        ? DiscoverPreviousPersistence(persistenceSource, request.gameId)
        : ParsePreviousPersistence(previousManifestJson, request.gameId);
    if (!previousManifestJson.empty() &&
        previousPersistence.packageFingerprint.empty() &&
        previousPersistence.error.empty())
        previousPersistence.error = "Previous package belongs to a different game";
    if (!previousPersistence.error.empty()) {
        result.diagnostics.push_back(
            {"PXPKG1317", std::move(previousPersistence.error), true});
        return result;
    }
    result.previousManifestSha256 = previousPersistence.manifestSha256;
    PackageContentPlan plan;
    PackageRunResult failure;
    if (!PreparePackageContent(request, eventSink, std::move(validated.inputs),
                               std::move(previousPersistence), plan, failure)) {
        result.diagnostics = std::move(failure.diagnostics);
        if (result.diagnostics.empty())
            result.diagnostics.push_back(
                {"PXPKG1300", "Package planning was cancelled"});
        return result;
    }
    std::vector<detail::PackageArchiveMount> mounts;
    for (std::uint32_t shard = 0; shard < request.archiveShards; ++shard) {
        if (std::ranges::any_of(plan.entries, [&](const ArchiveEntry& entry) {
                return ArchiveShardForUri(entry.uri, request.archiveShards) == shard;
            }))
            mounts.push_back({ShardArchiveName(shard, request.archiveShards),
                              "base", false});
    }
    result.manifestJson = detail::SerializePackageManifest(
        BuildPackageManifest(request, plan.packageFingerprint,
                             plan.encryptionKey, plan.entries,
                             std::move(mounts), std::move(plan.customEffects),
                             std::move(plan.legacyPersistenceReaders),
                             std::move(plan.compatibleSaveFingerprints)));
    if (const auto manifest = detail::ParsePackageManifest(result.manifestJson);
        !manifest.Valid()) {
        result.diagnostics = manifest.diagnostics;
        return result;
    }
    std::ostringstream contentIndex;
    if (!WriteContentIndex(contentIndex, request, plan.packageFingerprint,
                           plan.entries)) {
        result.diagnostics.push_back(
            {"PXPKG1311", "Package/content-index.json exceeds its size limit"});
        return result;
    }
    result.contentIndexJson = contentIndex.str();
    result.resources.reserve(plan.entries.size());
    for (auto& entry : plan.entries)
        result.resources.push_back({std::move(entry.uri), std::move(entry.source),
                                    std::move(entry.data), entry.size,
                                    std::move(entry.fingerprint)});
    result.allInputsVerified = depth == PackageValidationDepth::AllInputs;
    result.valid = true;
    return result;
}

PackageRunResult RunPackager(const PackageRequest& request, const PackageEventSink& eventSink) {
    EmitProgress(request, eventSink, "validate", 0, request.inputs.size(), "Validating package request");
    auto validated = Validate(request, eventSink,
                              PackageValidationDepth::Structural, true);
    if (validated.cancelled) {
        return Cancel(request, eventSink,
                      "Packaging was cancelled while validating inputs");
    }
    if (!validated.diagnostics.empty()) {
        return Fail(request, eventSink, std::move(validated.diagnostics));
    }
    if (Cancelled(request)) {
        return Cancel(request, eventSink, "Packaging was cancelled before staging");
    }

    // CLI packages into a fresh staging directory while the previous
    // distribution is supplied as its shard cache source.
    const auto persistenceSource = DistributionDataRoot(request.cacheSourceDir.empty()
        ? request.outputDir : request.cacheSourceDir);
    auto previousPersistence =
        DiscoverPreviousPersistence(persistenceSource, request.gameId);
    if (!previousPersistence.error.empty()) {
        return Fail(request, eventSink, "PXPKG1317",
                    previousPersistence.error, true);
    }

    std::error_code error;
    std::filesystem::create_directories(request.outputDir.parent_path(), error);
    if (error) {
        return Fail(request, eventSink, "PXPKG1301", "The output parent directory could not be created", true);
    }
    const auto staging = UniqueSibling(request.outputDir, "staging", request.requestId);
    const auto backup = UniqueSibling(request.outputDir, "backup", request.requestId);
    if (staging == request.outputDir || backup == request.outputDir || staging == backup) {
        return Fail(request, eventSink, "PXPKG1302", "Safe staging paths could not be created");
    }
    if (std::filesystem::exists(staging, error) || std::filesystem::exists(backup, error)) {
        return Fail(request, eventSink, "PXPKG1303", "A prior staging or backup directory still exists", true);
    }
    ScopedDirectory stagingCleanup{ staging };
    ScopedDirectory backupCleanup{ backup };
    std::filesystem::create_directories(staging, error);
    if (error) {
        return Fail(request, eventSink, "PXPKG1304", "The staging directory could not be created", true);
    }

    PackageContentPlan contentPlan;
    PackageRunResult planningFailure;
    if (!PreparePackageContent(request, eventSink, std::move(validated.inputs),
                               std::move(previousPersistence), contentPlan,
                               planningFailure))
        return planningFailure;
    auto& entries = contentPlan.entries;
    const auto& packageFingerprint = contentPlan.packageFingerprint;
    const auto& encryptionKey = contentPlan.encryptionKey;
    std::vector<std::vector<ArchiveEntry>> shards(request.archiveShards);
    for (const auto& entry : entries)
        shards[ArchiveShardForUri(entry.uri, request.archiveShards)].push_back(entry);
    const auto cacheSourceDirectory = request.cacheSourceDir.empty()
                                          ? request.outputDir : request.cacheSourceDir;
    const bool cacheSourceWillBeRetired =
        cacheSourceDirectory == request.outputDir ||
        request.retireCacheSourceAfterPromotion;
    // The previous distribution may use another layout (flat, an engine
    // folder or a macOS .app); its archives are wherever its manifest is.
    const auto cacheSource = DistributionDataRoot(cacheSourceDirectory);
    const auto previousShardIndex = cacheSourceWillBeRetired
        ? LoadShardReuseIndex(cacheSource, request.archiveShards,
                              request.compression, request.encryption)
        : std::optional<ShardReuseIndex>{};
    std::vector<detail::PackageArchiveMount> archiveMounts;
    std::vector<std::pair<std::string, std::vector<CachedArchiveEntry>>> cacheDocuments;
    std::vector<std::pair<std::string, ShardReuseRecord>> shardRecords;
    std::size_t writtenEntries = 0;
    std::size_t reusedEntries = 0;
    std::size_t cacheEntryCount = 0;
    std::size_t reusedShards = 0;
    if (request.looseContent) {
        // Files the Packager itself produced (compiled shaders) have no
        // project file to read in place: the Player mounts Content/.
        for (const auto& entry : entries) {
            if (entry.FileBacked()) continue;
            const auto path = staging / "Content" / Utf8Path(entry.uri);
            std::filesystem::create_directories(path.parent_path(), error);
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(entry.data.data()),
                         static_cast<std::streamsize>(entry.data.size()));
            if (error || !output)
                return Fail(request, eventSink, "PXPKG1307",
                            "Generated content could not be written: " + entry.uri, true);
        }
        EmitProgress(request, eventSink, "archive", entries.size(), entries.size(),
                     "Skipped archives: the Player reads this development content in place");
    }
    for (std::uint32_t index = 0; !request.looseContent && index < request.archiveShards; ++index) {
        const auto& shard = shards[index];
        if (shard.empty()) continue;
        const std::string archiveName = ShardArchiveName(index, request.archiveShards);
        const std::string cacheName = ShardCacheName(index, request.archiveShards);
        const auto contentFingerprint = ShardContentFingerprint(
            archiveName, shard, request.compression, request.encryption,
            encryptionKey);
        if (!contentFingerprint)
            return Fail(request, eventSink, "PXPKG1306",
                        "Archive shard fingerprint could not be computed");
        EmitProgress(request, eventSink, "archive", writtenEntries,
                     entries.size(), "Writing " + archiveName);
        const auto previousCache = !request.encryption &&
                                           CompressionLevel(request.compression) != 0
                                       ? LoadArchiveCache(cacheSource,
                                                          CompressionLevel(request.compression),
                                                          archiveName, cacheName)
                                       : std::optional<ArchiveCache>{};
        std::vector<CachedArchiveEntry> cacheEntries;
        std::size_t shardReused = 0;
        std::string archiveFingerprint;
        bool reusedWholeShard = false;
        const auto prior = previousShardIndex
                               ? previousShardIndex->find(archiveName)
                               : ShardReuseIndex::const_iterator{};
        if (previousShardIndex && prior != previousShardIndex->end() &&
            prior->second.contentFingerprint == *contentFingerprint) {
            const auto oldArchive = cacheSource / archiveName;
            error.clear();
            const auto status = std::filesystem::symlink_status(oldArchive, error);
            if (!error && std::filesystem::is_regular_file(status) &&
                ComputePackageFingerprint(oldArchive) ==
                    prior->second.archiveFingerprint) {
                // Validation happened earlier; a whole-shard reuse must still
                // recheck every current source at the writer's TOCTOU boundary.
                for (const auto& entry : shard) {
                    if (Cancelled(request))
                        return Cancel(request, eventSink,
                                      "Packaging was cancelled while verifying a shard");
                    if (entry.FileBacked() &&
                        ComputePackageFingerprint(entry.source) != entry.fingerprint)
                        return Fail(request, eventSink, "PXPKG1305",
                                    "An input changed while " + archiveName +
                                        " was being reused: " + entry.uri,
                                    true);
                }
                error.clear();
                std::filesystem::create_hard_link(
                    oldArchive, staging / archiveName, error);
                if (!error) {
                    reusedWholeShard = true;
                    archiveFingerprint = prior->second.archiveFingerprint;
                    ++reusedShards;
                    if (previousCache) {
                        for (const auto& [uri, cached] : previousCache->entries)
                            cacheEntries.push_back(cached);
                        std::ranges::sort(cacheEntries, {},
                                          &CachedArchiveEntry::uri);
                        shardReused = cacheEntries.size();
                    }
                    EmitProgress(request, eventSink, "archive-write",
                                 writtenEntries + shard.size(), entries.size(),
                                 "Reused unchanged " + archiveName);
                }
            }
        }
        if (!reusedWholeShard) {
            std::string archiveFailure;
            const auto archiveResult =
                WriteArchive(staging / archiveName, shard, request.compression,
                             request.encryption, DeriveKey(encryptionKey),
                             previousCache ? &*previousCache : nullptr,
                             cacheEntries, shardReused, archiveFailure,
                             [&](const std::size_t current, const std::size_t,
                                 const std::string& message) {
                                 EmitProgress(request, eventSink, "archive-write",
                                              writtenEntries + current,
                                              entries.size(), message);
                             });
            if (archiveResult == ArchiveWriteResult::InputChanged) {
                return Fail(request, eventSink, "PXPKG1305",
                            "An input changed while " + archiveName +
                                " was being written",
                            true);
            }
            if (archiveResult != ArchiveWriteResult::Completed) {
                return Fail(request, eventSink, "PXPKG1307",
                            archiveName + " could not be written" +
                                (archiveFailure.empty() ? std::string{} :
                                                          ": " + archiveFailure),
                            true);
            }
            archiveFingerprint = ComputePackageFingerprint(
                staging / archiveName);
            if (archiveFingerprint.empty())
                return Fail(request, eventSink, "PXPKG1307",
                            archiveName + " could not be fingerprinted", true);
        }
        archiveMounts.push_back({archiveName, "base", false});
        shardRecords.emplace_back(
            archiveName,
            ShardReuseRecord{*contentFingerprint, archiveFingerprint});
        writtenEntries += shard.size();
        reusedEntries += shardReused;
        cacheEntryCount += cacheEntries.size();
        cacheDocuments.emplace_back(cacheName, std::move(cacheEntries));
    }
    EmitProgress(request, eventSink, "archive-cache", reusedEntries,
                 cacheEntryCount, "Reused verified compressed entries");
    EmitProgress(request, eventSink, "archive-shard-reuse", reusedShards,
                 archiveMounts.size(), "Reused verified unchanged PDX shards");
    if (Cancelled(request)) {
        return Cancel(request, eventSink, "Packaging was cancelled after archive creation");
    }

    EmitProgress(request, eventSink, "runtime", 0, 1, "Copying Player and runtime libraries");
    const auto stagedPlayer = staging / PackagedPlayerName(request);
    std::filesystem::copy_file(request.playerExecutable, stagedPlayer, std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return Fail(request, eventSink, "PXPKG1308", "Player executable could not be copied", true);
    }
    std::vector<std::filesystem::path> libraries;
    error.clear();
    for (std::filesystem::directory_iterator iterator(request.playerExecutable.parent_path(), error); !error && iterator != std::filesystem::directory_iterator(); iterator.increment(error)) {
        std::error_code entryError;
        if (iterator->is_regular_file(entryError) && RuntimeLibrary(iterator->path(), TargetPlatform(request))) {
            libraries.push_back(iterator->path());
        }
    }
    if (error) {
        return Fail(request, eventSink, "PXPKG1309", "Adjacent runtime libraries could not be enumerated", true);
    }
    std::sort(libraries.begin(), libraries.end());
    for (const auto& library : libraries) {
        if (Cancelled(request)) {
            return Cancel(request, eventSink, "Packaging was cancelled while copying runtime libraries");
        }
        error.clear();
        std::filesystem::copy_file(library, staging / library.filename(), std::filesystem::copy_options::overwrite_existing, error);
        if (error) {
            return Fail(request, eventSink, "PXPKG1310", "Runtime library could not be copied: " + px::PathToUtf8(library.filename()), true);
        }
    }
    // The runtime this distribution was packed with, hashed before branding,
    // the layout or signing change the shipped bytes; content-only overlays
    // compare it with the Player that builds them (Package/runtime-identity.json).
    detail::PackageRuntimeIdentity runtimeIdentity;
    runtimeIdentity.player = {px::PathToUtf8(request.playerExecutable.filename()),
                              ComputePackageFingerprint(stagedPlayer)};
    runtimeIdentity.executable = px::PathToUtf8(branding::LaidOutPlayer(DistributionLayout(request)));
    for (const auto& library : libraries)
        runtimeIdentity.libraries.push_back({px::PathToUtf8(library.filename()),
                                             ComputePackageFingerprint(staging / library.filename())});
    std::ranges::sort(runtimeIdentity.libraries, {}, &detail::PackageRuntimeFile::file);
    const std::string runtimeIdentityText = detail::SerializePackageRuntimeIdentity(runtimeIdentity);
    if (detail::ParsePackageRuntimeIdentity(runtimeIdentityText) != std::optional{runtimeIdentity}) {
        return Fail(request, eventSink, "PXPKG1306", "The Player and runtime libraries could not be identified");
    }

    // Installed runtime bundles carry a versioned notice inventory. Keep the
    // Packager usable from a contributor build tree (where the share directory
    // is absent), but copy the complete inventory into every retail package
    // created from an installed runtime.
    const auto runtimeShare = request.playerExecutable.parent_path().parent_path() /
                              "share/PrismatiX";
    error.clear();
    const bool runtimeShareExists = std::filesystem::exists(runtimeShare, error);
    if (error) {
        return Fail(request, eventSink, "PXPKG1319",
                    "Runtime release inventory could not be inspected", true);
    }
    if (runtimeShareExists &&
        std::filesystem::is_directory(runtimeShare, error)) {
        const auto notices = staging / "Notices";
        std::filesystem::create_directories(notices, error);
        if (error) {
            return Fail(request, eventSink, "PXPKG1319",
                        "Release notice directory could not be created", true);
        }
        for (const auto& name : {"LICENSE", "THIRD_PARTY_NOTICES.md",
                                 "ASSET_PROVENANCE.json",
                                 "release-inventory.json"}) {
            const auto source = runtimeShare / name;
            error.clear();
            if (std::filesystem::is_regular_file(source, error)) {
                std::filesystem::copy_file(
                    source, notices / name,
                    std::filesystem::copy_options::overwrite_existing, error);
                if (error) {
                    return Fail(request, eventSink, "PXPKG1319",
                                std::string("Release notice could not be copied: ") +
                                    name,
                                true);
                }
            }
        }
        for (const auto& directory : {"licenses", "docs/releases"}) {
            const auto source = runtimeShare / directory;
            error.clear();
            if (std::filesystem::is_directory(source, error)) {
                const auto destination = notices / directory;
                std::filesystem::create_directories(destination.parent_path(),
                                                    error);
                if (error) {
                    return Fail(request, eventSink, "PXPKG1319",
                                std::string("Release inventory directory could not be created: ") +
                                    directory,
                                true);
                }
                std::filesystem::copy(
                    source, destination,
                    std::filesystem::copy_options::recursive |
                        std::filesystem::copy_options::overwrite_existing,
                    error);
                if (error) {
                    return Fail(request, eventSink, "PXPKG1319",
                                std::string("Release inventory could not be copied: ") +
                                    directory,
                                true);
                }
            }
        }
    } else if (error || runtimeShareExists) {
        return Fail(request, eventSink, "PXPKG1319",
                    "Runtime release inventory could not be inspected", true);
    }

    const std::string manifest = detail::SerializePackageManifest(
        BuildPackageManifest(request, packageFingerprint, encryptionKey, entries,
                             std::move(archiveMounts),
                             std::move(contentPlan.customEffects),
                             std::move(contentPlan.legacyPersistenceReaders),
                             std::move(contentPlan.compatibleSaveFingerprints)));
    const auto manifestSelfCheck = detail::ParsePackageManifest(manifest);
    if (!manifestSelfCheck.Valid()) {
        const auto& diagnostic = manifestSelfCheck.diagnostics.front();
        return Fail(request, eventSink, diagnostic.code, diagnostic.message);
    }
    {
        std::filesystem::create_directories(staging / "Package", error);
        if (error) {
            return Fail(request, eventSink, "PXPKG1311",
                        "Package manifest directory could not be created", true);
        }
        if (!request.encryption && CompressionLevel(request.compression) != 0) {
            for (const auto& [cacheName, cacheEntries] : cacheDocuments) {
                Json cacheDocument{{"format", "PrismatiXPackageEntryCache"},
                                   {"schemaRevision", 1},
                                   {"compressionLevel", CompressionLevel(request.compression)},
                                   {"entries", Json::array()}};
                for (const auto& entry : cacheEntries) {
                    cacheDocument["entries"].push_back({
                        {"uri", entry.uri}, {"fingerprint", entry.fingerprint},
                        {"offset", entry.offset}, {"rawSize", entry.rawSize},
                        {"storedSize", entry.storedSize}, {"crc", entry.crc}});
                }
                const std::string cacheText = cacheDocument.dump();
                if (cacheText.size() <= 64ull * 1024ull * 1024ull) {
                    std::ofstream cacheOutput(staging / "Package" / cacheName,
                                              std::ios::binary | std::ios::trunc);
                    cacheOutput << cacheText;
                    if (!cacheOutput) {
                        return Fail(request, eventSink, "PXPKG1311",
                                    "Package/" + cacheName + " could not be written", true);
                    }
                }
            }
        }
        Json shardIndex{{"format", "PrismatiXArchiveShardIndex"},
                        {"schemaRevision", 1},
                        {"archiveShards", request.archiveShards},
                        {"compressionLevel", CompressionLevel(request.compression)},
                        {"encrypted", request.encryption},
                        {"archives", Json::array()}};
        for (const auto& [file, record] : shardRecords)
            shardIndex["archives"].push_back(
                {{"file", file},
                 {"contentFingerprint", record.contentFingerprint},
                 {"archiveFingerprint", record.archiveFingerprint}});
        const std::string shardIndexText = shardIndex.dump();
        if (shardIndexText.size() > 64ull * 1024ull)
            return Fail(request, eventSink, "PXPKG1311",
                        "Package/archive-shards.json exceeds its size limit");
        std::ofstream shardIndexOutput(
            staging / "Package/archive-shards.json",
            std::ios::binary | std::ios::trunc);
        shardIndexOutput << shardIndexText;
        if (!shardIndexOutput)
            return Fail(request, eventSink, "PXPKG1311",
                        "Package/archive-shards.json could not be written", true);
        std::ofstream runtimeIdentityOutput(staging / std::string(detail::kRuntimeIdentityUri),
                                            std::ios::binary | std::ios::trunc);
        runtimeIdentityOutput << runtimeIdentityText;
        if (!runtimeIdentityOutput)
            return Fail(request, eventSink, "PXPKG1311",
                        std::string(detail::kRuntimeIdentityUri) + " could not be written", true);
        std::ofstream contentIndexOutput(
            staging / "Package/content-index.json",
            std::ios::binary | std::ios::trunc);
        if (!WriteContentIndex(contentIndexOutput, request,
                               packageFingerprint, entries))
            return Fail(request, eventSink, "PXPKG1311",
                        "Package/content-index.json exceeds its size limit or could not be written",
                        true);
        std::ofstream output(staging / "Package/manifest.json", std::ios::binary | std::ios::trunc);
        output << manifest;
        if (!output) {
            return Fail(request, eventSink, "PXPKG1311", "Package/manifest.json could not be written", true);
        }
    }
    if (Cancelled(request)) {
        return Cancel(request, eventSink, "Packaging was cancelled before output promotion");
    }

    {
        // Branding and the platform's shipping layout: icon and version
        // information in the executable, the Windows engine folder, the macOS
        // .app bundle or the Linux lib/ folder and .desktop entry.
        EmitProgress(request, eventSink, "layout", 0, 1, "Applying the distribution layout");
        branding::LayoutOutcome laidOut;
        std::string layoutError;
        if (!branding::ApplyLayout(staging, DistributionLayout(request), laidOut, layoutError))
            return Fail(request, eventSink, "PXPKG1320", "Distribution layout could not be applied: " + layoutError, true);
        for (const auto& note : laidOut.notes) EmitProgress(request, eventSink, "layout", 0, 1, note);
        EmitProgress(request, eventSink, "layout", 1, 1, "Applied the distribution layout");
    }

    EmitProgress(request, eventSink, "promote", 0, 1, "Promoting staged output");
    const bool previousOutput = std::filesystem::exists(request.outputDir, error);
    if (error) {
        return Fail(request, eventSink, "PXPKG1312", "The prior output could not be inspected", true);
    }
    if (previousOutput) {
        std::filesystem::rename(request.outputDir, backup, error);
        if (error) {
            return Fail(request, eventSink, "PXPKG1313", "The prior successful output could not be preserved", true);
        }
    }
    if (Cancelled(request)) {
        if (previousOutput) {
            error.clear();
            std::filesystem::rename(backup, request.outputDir, error);
            if (!error) backupCleanup.keep = true;
        }
        return error ? Fail(request, eventSink, "PXPKG1314", "Cancellation occurred and prior output restoration failed", true) : Cancel(request, eventSink, "Packaging was cancelled before output promotion");
    }
    error.clear();
    // On Windows a directory cannot be renamed while a scanner (Defender,
    // the search indexer) still has a freshly written file in it open, as
    // happens to a large Player executable; wait for it briefly.
    std::filesystem::rename(staging, request.outputDir, error);
#ifdef _WIN32
    for (int attempt = 0; attempt < 20 && error == std::errc::permission_denied && !Cancelled(request); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        error.clear();
        std::filesystem::rename(staging, request.outputDir, error);
    }
#endif
    if (error) {
        if (previousOutput) {
            std::error_code restoreError;
            std::filesystem::rename(backup, request.outputDir, restoreError);
            if (!restoreError) backupCleanup.keep = true;
        }
        return Fail(request, eventSink, "PXPKG1315", "Staged output promotion failed; prior output was restored", true);
    }
    if (previousOutput) {
        const auto previousSave = backup / "Save";
        error.clear();
        const bool hasPreviousSave =
            std::filesystem::exists(previousSave, error);
        if (!error && hasPreviousSave) {
            std::filesystem::rename(previousSave,
                                    request.outputDir / "Save", error);
        }
        if (error) {
            std::error_code discardError;
            std::filesystem::rename(request.outputDir, staging, discardError);
            std::error_code restoreError;
            if (!discardError)
                std::filesystem::rename(backup, request.outputDir,
                                        restoreError);
            if (discardError || restoreError) {
                backupCleanup.keep = true;
                stagingCleanup.keep = true;
                return Fail(
                    request, eventSink, "PXPKG1318",
                    "User save preservation failed and the prior output could not be restored; both copies were retained",
                    true);
            }
            backupCleanup.keep = true;
            return Fail(request, eventSink, "PXPKG1318",
                        "User save preservation failed; the prior output was restored",
                        true);
        }
    }
    stagingCleanup.keep = true;
    if (previousOutput) {
        error.clear();
        std::filesystem::remove_all(backup, error);
        if (error) {
            return Fail(request, eventSink, "PXPKG1316", "The obsolete output backup could not be removed", true);
        }
        backupCleanup.keep = true;
    }

    PackageEvent completed;
    completed.kind = PackageEventKind::Completed;
    completed.requestId = request.requestId;
    completed.outputDir = request.outputDir;
    completed.playerExecutable = request.outputDir / branding::LaidOutPlayer(DistributionLayout(request));
    completed.manifestPath = DistributionDataRoot(request.outputDir) / "Package/manifest.json";
    completed.inputCount = request.inputs.size();
    Emit(eventSink, std::move(completed));
    PackageRunResult result;
    result.exitCode = PackageExitCode::Completed;
    return result;
}

}  // namespace px::sdk
