#include "Engine/SDK/PackagerInternal.h"

// Package requests and events on the wire: parsing, serialization, and the
// package manifest document.

namespace px::sdk::packager {

namespace {

std::filesystem::path JsonPath(const Json& root, const char* key) {
    const auto found = root.find(key);
    if (found == root.end() || !found->is_string()) return {};
    return Utf8Path(found->get<std::string>());
}

bool RequiredString(const Json& root, const char* key, std::string& value, std::vector<PackageDiagnostic>& diagnostics) {
    const auto found = root.find(key);
    if (found == root.end() || !found->is_string() || found->empty()) {
        AddDiagnostic(diagnostics, "PXPKG1101", std::string(key) + " must be a non-empty string");
        return false;
    }
    value = found->get<std::string>();
    return true;
}

}  // namespace

}  // namespace px::sdk::packager

namespace px::sdk {

using namespace packager;

std::string detail::SerializePackageManifest(
    const detail::PackageManifest& manifest) {
    Json routes = Json::array();
    for (const auto& route : manifest.routes) {
        routes.push_back({{"id", route.id}, {"sceneId", route.sceneId},
                          {"scene", route.scene}});
    }
    Json archives = Json::array();
    for (const auto& archive : manifest.archives) {
        archives.push_back({{"file", archive.file}, {"group", archive.group},
                            {"optional", archive.optional}});
    }
    Json migrations = Json::array();
    for (const auto& migration : manifest.saveMigrations) {
        migrations.push_back(
            {{"id", migration.id},
             {"from", {{"contentVersion", migration.fromContentVersion},
                       {"saveVersion", migration.fromSaveVersion}}},
             {"to", {{"contentVersion", migration.toContentVersion},
                     {"saveVersion", migration.toSaveVersion}}},
             {"asset", migration.asset}});
    }
    const Json extensions = manifest.extensions;
    Json customEffects = Json::array();
    for (const auto& effect : manifest.customEffects) {
        Json uniforms = Json::array();
        for (const auto& uniform : effect.uniforms) {
            Json defaultValue = uniform.defaultValue[0];
            if (uniform.type == "vec2")
                defaultValue = Json::array(
                    {uniform.defaultValue[0], uniform.defaultValue[1]});
            else if (uniform.type == "color")
                defaultValue = Json::array(
                    {uniform.defaultValue[0], uniform.defaultValue[1],
                     uniform.defaultValue[2], uniform.defaultValue[3]});
            uniforms.push_back({{"name", uniform.name},
                                {"type", uniform.type},
                                {"slot", uniform.slot},
                                {"default", std::move(defaultValue)},
                                {"minimum", uniform.minimum},
                                {"maximum", uniform.maximum}});
        }
        Json artifacts = Json::array();
        for (const auto& artifact : effect.artifacts)
            artifacts.push_back({{"format", artifact.format},
                                 {"asset", artifact.asset},
                                 {"fingerprint", artifact.fingerprint}});
        customEffects.push_back(
            {{"id", effect.id},
             {"schemaRevision", effect.schemaRevision},
             {"targetLayer", effect.targetLayer},
             {"uniforms", std::move(uniforms)},
             {"artifacts", std::move(artifacts)},
             {"reflection", {{"samplers", effect.samplerCount},
                              {"uniformBuffers", effect.uniformBufferCount},
                              {"storageTextures", 0},
                              {"storageBuffers", 0}}}});
    }
    Json root{
        {"format", "PrismatiXPackageManifest"},
        {"schemaRevision", 1},
        {"engineVersion", manifest.engineVersion},
        {"gameId", manifest.gameId},
        {"title", manifest.title},
        {"resolution", {{"width", manifest.width}, {"height", manifest.height}}},
        {"entry", {{"runtimeIr", manifest.startRuntimeIr},
                   {"sourceMap", manifest.sourceMap},
                   {"route", manifest.startRoute}}},
        {"routes", std::move(routes)},
        {"archives", std::move(archives)},
        {"saveMigrations", std::move(migrations)},
        {"extensions", extensions},
        {"customEffects", std::move(customEffects)},
        {"contentVersion", manifest.contentVersion},
        {"saveVersion", manifest.saveVersion},
        {"packageFingerprint", manifest.packageFingerprint},
        {"persistence",
         {{"dataId", manifest.persistenceDataId},
          {"keyId", manifest.persistenceKeyId},
          {"legacyReaders", [&manifest] {
               Json readers = Json::array();
               for (const auto& reader :
                    manifest.legacyPersistenceReaders) {
                   readers.push_back({{"keyId", reader.keyId},
                                      {"secret", reader.secret}});
               }
               return readers;
           }()},
          {"compatibleSaveFingerprints",
           manifest.compatibleSaveFingerprints}}},
        {"encryption", {{"enabled", manifest.encrypted},
                        {"archiveKey", manifest.archiveKey}}},
        {"graphicsTier", manifest.graphicsTier}};
    if (!manifest.publisherPublicKey.empty())
        root["publisherPublicKey"] = manifest.publisherPublicKey;
    if (manifest.looseContent) root["looseContent"] = true;
    return root.dump(2) + "\n";
}

std::filesystem::path DistributionDataRoot(const std::filesystem::path& distribution) {
    std::error_code error;
    const auto hasManifest = [&](const std::filesystem::path& directory) {
        std::error_code ignored;
        return std::filesystem::is_regular_file(directory / "Package" / "manifest.json", ignored);
    };
    if (hasManifest(distribution)) return distribution;
    std::vector<std::filesystem::path> found;
    std::size_t visited = 0;
    for (std::filesystem::directory_iterator iterator(distribution, error);
         !error && iterator != std::filesystem::directory_iterator() && visited < 4096;
         iterator.increment(error), ++visited) {
        std::error_code entryError;
        if (!iterator->is_directory(entryError) || iterator->is_symlink(entryError)) continue;
        // An engine folder carries its assembly manifest, so the parent of an
        // ordinary distribution is not mistaken for one.
        const bool app = Lower(px::PathToUtf8(iterator->path().extension())) == ".app";
        const auto candidate = app ? iterator->path() / "Contents" / "Resources" : iterator->path();
        const auto marker = candidate / Utf8Path(px::PathToUtf8(iterator->path().filename()) + ".manifest");
        if ((app || std::filesystem::is_regular_file(marker, entryError)) && hasManifest(candidate))
            found.push_back(candidate);
    }
    return found.size() == 1 ? found.front() : distribution;
}

PackageRequestParseResult ParsePackageRequest(const std::string_view text) {
    PackageRequestParseResult result;
    if (text.size() > 16 * 1024 * 1024) {
        AddDiagnostic(result.diagnostics, "PXPKG1099", "Package request exceeds the 16 MiB contract limit");
        return result;
    }
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        AddDiagnostic(result.diagnostics, "PXPKG1100", "Package request must be a JSON object");
        return result;
    }
    const auto format = root.find("format");
    if (format == root.end() || !format->is_string() || format->get<std::string>() != "PrismatiXPackageRequest") {
        AddDiagnostic(result.diagnostics, "PXPKG1102", "format must be PrismatiXPackageRequest");
    }
    const auto revision = root.find("schemaRevision");
    const auto revisionValue = revision == root.end() ? std::optional<int>{} : JsonInt(*revision);
    if (!revisionValue || *revisionValue != 1) {
        AddDiagnostic(result.diagnostics, "PXPKG1103", "schemaRevision must be 1");
    }
    RequiredString(root, "requestId", result.request.requestId, result.diagnostics);
    RequiredString(root, "gameId", result.request.gameId, result.diagnostics);
    result.request.projectRoot = JsonPath(root, "projectRoot");
    result.request.outputDir = JsonPath(root, "outputDir");
    const auto cacheSource = root.find("cacheSourceDir");
    if (cacheSource != root.end()) {
        if (!cacheSource->is_string() || cacheSource->empty()) {
            AddDiagnostic(result.diagnostics, "PXPKG1240",
                          "cacheSourceDir must be a non-empty path string when provided");
        } else {
            result.request.cacheSourceDir = JsonPath(root, "cacheSourceDir");
        }
    }
    const auto retireCacheSource =
        root.find("retireCacheSourceAfterPromotion");
    if (retireCacheSource != root.end()) {
        if (!retireCacheSource->is_boolean())
            AddDiagnostic(result.diagnostics, "PXPKG1242",
                          "retireCacheSourceAfterPromotion must be a boolean");
        else
            result.request.retireCacheSourceAfterPromotion =
                retireCacheSource->get<bool>();
    }
    result.request.playerExecutable = JsonPath(root, "playerExecutable");
    if (const auto name = root.find("executableName"); name != root.end()) {
        if (!name->is_string() || !PortableExecutableName(name->get<std::string>()))
            AddDiagnostic(result.diagnostics, "PXPKG1269",
                          "executableName must be a portable file name of at most 64 bytes without an extension");
        else
            result.request.executableName = name->get<std::string>();
    }
    if (const auto icon = root.find("icon"); icon != root.end()) {
        if (!icon->is_string() || icon->get<std::string>().empty())
            AddDiagnostic(result.diagnostics, "PXPKG1270", "icon must be an absolute .ico or .png path");
        else
            result.request.icon = JsonPath(root, "icon");
    }
    // Version-information strings: bounded single-line text.
    for (const auto& [key, target] : std::initializer_list<std::pair<const char*, std::string*>>{
             {"productName", &result.request.productName}, {"companyName", &result.request.companyName},
             {"copyright", &result.request.copyright}, {"version", &result.request.version}}) {
        const auto found = root.find(key);
        if (found == root.end()) continue;
        if (!found->is_string() || found->get<std::string>().empty() ||
            found->get<std::string>().size() > 256 ||
            std::ranges::any_of(found->get<std::string>(),
                                [](const unsigned char c) { return c < 0x20 || c == 0x7f; }))
            AddDiagnostic(result.diagnostics, "PXPKG1272",
                          std::string(key) + " must be a single-line string of 1 to 256 bytes");
        else
            *target = found->get<std::string>();
    }
    if (const auto layout = root.find("layout"); layout != root.end()) {
        if (!layout->is_string() || (layout->get<std::string>() != "flat" && layout->get<std::string>() != "bundled"))
            AddDiagnostic(result.diagnostics, "PXPKG1273", "layout must be flat or bundled");
        else
            result.request.layout = layout->get<std::string>();
    }
    if (const auto folder = root.find("engineFolder"); folder != root.end()) {
        if (!folder->is_string() || !branding::ValidEngineFolder(folder->get<std::string>()))
            AddDiagnostic(result.diagnostics, "PXPKG1274",
                          "engineFolder must be 1 to 64 letters, digits, '.', '_' or '-', not a reserved name");
        else
            result.request.engineFolder = folder->get<std::string>();
    }
    if (result.request.layout == "bundled" && result.request.engineFolder.empty())
        result.request.engineFolder = "Engine";
    if (const auto platformLayout = root.find("platformLayout"); platformLayout != root.end()) {
        if (!platformLayout->is_boolean())
            AddDiagnostic(result.diagnostics, "PXPKG1275", "platformLayout must be a boolean");
        else
            result.request.platformLayout = platformLayout->get<bool>();
    }
    if (const auto target = root.find("targetPlatform"); target != root.end()) {
        if (!target->is_string() || !branding::TargetLayoutPlatform(target->get<std::string>()))
            AddDiagnostic(result.diagnostics, "PXPKG1277",
                          "targetPlatform must be win32-x64, win32-arm64, linux-x64, linux-arm64, darwin-x64 or darwin-arm64");
        else
            result.request.targetPlatform = target->get<std::string>();
    }
    if (const auto identifier = root.find("bundleIdentifier"); identifier != root.end()) {
        if (!identifier->is_string() || !branding::ValidBundleIdentifier(identifier->get<std::string>()))
            AddDiagnostic(result.diagnostics, "PXPKG1276",
                          "bundleIdentifier must be reverse-DNS: dot-separated letters, digits and hyphens");
        else
            result.request.bundleIdentifier = identifier->get<std::string>();
    }
    result.request.cancelFile = JsonPath(root, "cancelFile");
    RequiredString(root, "title", result.request.title, result.diagnostics);
    RequiredString(root, "startScript", result.request.startScript, result.diagnostics);
    RequiredString(root, "sourceMap", result.request.sourceMap, result.diagnostics);
    RequiredString(root, "contentVersion", result.request.contentVersion, result.diagnostics);
    RequiredString(root, "graphicsTier", result.request.graphicsTier,
                   result.diagnostics);
    if (const auto publisherKey = root.find("publisherPublicKey");
        publisherKey != root.end()) {
        if (!publisherKey->is_string())
            AddDiagnostic(result.diagnostics, "PXPKG1243",
                          "publisherPublicKey must be a string");
        else
            result.request.publisherPublicKey = publisherKey->get<std::string>();
    }
    if (result.request.graphicsTier != "basic" &&
        result.request.graphicsTier != "gpu-effects")
        AddDiagnostic(result.diagnostics, "PXPKG1120",
                      "graphicsTier must be basic or gpu-effects");
    const auto saveVersion = root.find("saveVersion");
    const auto saveVersionValue = saveVersion == root.end()
                                      ? std::optional<int>{}
                                      : JsonInt(*saveVersion);
    if (!saveVersionValue || *saveVersionValue <= 0) {
        AddDiagnostic(result.diagnostics, "PXPKG1114",
                      "saveVersion must be a positive integer");
    } else {
        result.request.saveVersion = static_cast<std::uint32_t>(*saveVersionValue);
    }

    const auto startRoute = root.find("startRoute");
    if (startRoute == root.end() || !startRoute->is_string()) {
        AddDiagnostic(result.diagnostics, "PXPKG1104", "startRoute must be a string");
    }
    else {
        result.request.startRoute = startRoute->get<std::string>();
    }
    for (const char* key : { "projectRoot", "outputDir", "playerExecutable", "cancelFile" }) {
        const auto value = root.find(key);
        if (value == root.end() || !value->is_string() || value->empty()) {
            AddDiagnostic(result.diagnostics, "PXPKG1105", std::string(key) + " must be a non-empty path string");
        }
    }
    const auto width = root.find("width");
    const auto height = root.find("height");
    const auto widthValue = width == root.end() ? std::optional<int>{} : JsonInt(*width);
    const auto heightValue = height == root.end() ? std::optional<int>{} : JsonInt(*height);
    if (!widthValue || !heightValue) {
        AddDiagnostic(result.diagnostics, "PXPKG1106", "width and height must be integers");
    }
    else {
        result.request.width = *widthValue;
        result.request.height = *heightValue;
    }
    const auto encryption = root.find("encryption");
    if (encryption == root.end() || !encryption->is_boolean()) {
        AddDiagnostic(result.diagnostics, "PXPKG1107", "encryption must be a boolean");
    }
    else {
        result.request.encryption = encryption->get<bool>();
    }
    const auto compression = root.find("compression");
    if (compression == root.end() || !compression->is_string()) {
        AddDiagnostic(result.diagnostics, "PXPKG1108", "compression must be none, fast, balanced, or maximum");
    }
    else {
        const std::string value = compression->get<std::string>();
        if (value == "none")
            result.request.compression = PackageCompression::None;
        else if (value == "fast") {
            result.request.compression = PackageCompression::Fast;
        }
        else if (value == "balanced") {
            result.request.compression = PackageCompression::Balanced;
        }
        else if (value == "maximum") {
            result.request.compression = PackageCompression::Maximum;
        }
        else {
            AddDiagnostic(result.diagnostics, "PXPKG1108", "compression must be none, fast, balanced, or maximum");
        }
    }

    const auto archiveShards = root.find("archiveShards");
    if (archiveShards != root.end()) {
        const auto count = JsonInt(*archiveShards);
        if (!count || *count < 1 || *count > 64) {
            AddDiagnostic(result.diagnostics, "PXPKG1241",
                          "archiveShards must be an integer from 1 to 64");
        } else {
            result.request.archiveShards = static_cast<std::uint32_t>(*count);
        }
    }

    if (const auto lineage = root.find("saveLineage"); lineage != root.end()) {
        const auto isFingerprint = [](const Json& value) {
            return value.is_string() && value.get<std::string>().size() == 64 &&
                   std::ranges::all_of(value.get<std::string>(),
                                       [](const unsigned char character) {
                                           return std::isxdigit(character) != 0;
                                       });
        };
        PackageSaveLineage parsed;
        bool valid = lineage->is_object();
        if (valid) {
            const auto fingerprint = lineage->find("packageFingerprint");
            const auto content = lineage->find("contentVersion");
            const auto save = lineage->find("saveVersion");
            const auto saveValue = save == lineage->end()
                                       ? std::optional<int>{}
                                       : JsonInt(*save);
            const auto compatible = lineage->find("compatibleSaveFingerprints");
            const auto readers = lineage->find("legacyReaders");
            valid = fingerprint != lineage->end() && isFingerprint(*fingerprint) &&
                    content != lineage->end() && content->is_string() &&
                    !content->get<std::string>().empty() &&
                    saveValue && *saveValue > 0 &&
                    compatible != lineage->end() && compatible->is_array() &&
                    compatible->size() <= 64 &&
                    readers != lineage->end() && readers->is_array() &&
                    readers->size() <= 64;
            if (valid) {
                parsed.packageFingerprint = Lower(fingerprint->get<std::string>());
                parsed.contentVersion = content->get<std::string>();
                parsed.saveVersion = static_cast<std::uint32_t>(*saveValue);
                for (const auto& value : *compatible) {
                    if (!isFingerprint(value)) {
                        valid = false;
                        break;
                    }
                    parsed.compatibleSaveFingerprints.push_back(
                        Lower(value.get<std::string>()));
                }
                for (const auto& value : *readers) {
                    PackagePersistenceKey reader{
                        value.is_object() ? value.value("keyId", std::string{})
                                          : std::string{},
                        value.is_object() ? value.value("secret", std::string{})
                                          : std::string{}};
                    if ((reader.keyId != "legacy-archive-v1" &&
                         reader.keyId != "legacy-fingerprint-v1") ||
                        reader.secret.empty() || reader.secret.size() > 1024) {
                        valid = false;
                        break;
                    }
                    parsed.legacyReaders.push_back(std::move(reader));
                }
            }
        }
        if (!valid)
            AddDiagnostic(result.diagnostics, "PXPKG1121",
                          "saveLineage must name a package fingerprint, content and save version, "
                          "and at most 64 compatible fingerprints and legacy readers");
        else
            result.request.saveLineage = std::move(parsed);
    }

    const auto inputs = root.find("inputs");
    if (inputs == root.end() || !inputs->is_array()) {
        AddDiagnostic(result.diagnostics, "PXPKG1109", "inputs must be an array");
    }
    else if (inputs->size() > kMaxInputs) {
        AddDiagnostic(result.diagnostics, "PXPKG1113", "inputs exceeds the package contract limit");
    }
    else {
        result.request.inputs.reserve(inputs->size());
        for (const auto& item : *inputs) {
            if (!item.is_object() || !item.contains("uri") || !item["uri"].is_string() || !item.contains("fingerprint") || !item["fingerprint"].is_string() || !item.contains("size") || !item["size"].is_number_unsigned()) {
                AddDiagnostic(result.diagnostics, "PXPKG1110", "each input requires uri, fingerprint, and unsigned size");
                continue;
            }
            result.request.inputs.push_back({ item["uri"].get<std::string>(), item["fingerprint"].get<std::string>(), item["size"].get<std::uint64_t>() });
        }
    }
    if (const auto loose = root.find("looseContent"); loose != root.end()) {
        if (!loose->is_boolean())
            AddDiagnostic(result.diagnostics, "PXPKG1292", "looseContent must be a boolean");
        else
            result.request.looseContent = loose->get<bool>();
    }
    const auto externalInputs = root.find("externalInputs");
    if (externalInputs != root.end()) {
        if (!externalInputs->is_array() || externalInputs->size() > kMaxInputs) {
            AddDiagnostic(result.diagnostics, "PXPKG1290", "externalInputs must be a bounded array of URIs");
        } else {
            result.request.externalInputs.reserve(externalInputs->size());
            for (const auto& item : *externalInputs) {
                if (!item.is_string()) {
                    AddDiagnostic(result.diagnostics, "PXPKG1290", "externalInputs must be a bounded array of URIs");
                    break;
                }
                result.request.externalInputs.push_back(item.get<std::string>());
            }
        }
    }

    const auto routes = root.find("routes");
    if (routes != root.end()) {
        if (!routes->is_array()) {
            AddDiagnostic(result.diagnostics, "PXPKG1111", "routes must be an array when present");
        }
        else {
            for (const auto& item : *routes) {
                if (!item.is_object() || !item.contains("id") || !item["id"].is_string() || !item.contains("scene") || !item["scene"].is_string()) {
                    AddDiagnostic(result.diagnostics, "PXPKG1112", "each route requires string id and scene");
                    continue;
                }
                result.request.routes.push_back({ item["id"].get<std::string>(), item["scene"].get<std::string>() });
            }
        }
    }
    const auto extensions = root.find("extensions");
    if (extensions == root.end() || !extensions->is_array() ||
        extensions->size() > 1024) {
        AddDiagnostic(result.diagnostics, "PXPKG1118",
                      "extensions must be a bounded array");
    } else {
        std::set<std::string> paths;
        for (const auto& value : *extensions) {
            if (!value.is_string() ||
                !IsSafeUri(value.get<std::string>()) ||
                !value.get<std::string>().ends_with(".pxextension") ||
                !paths.insert(value.get<std::string>()).second) {
                AddDiagnostic(result.diagnostics, "PXPKG1119",
                              "extension path is unsafe or duplicated");
                continue;
            }
            result.request.extensions.push_back(value.get<std::string>());
        }
    }
    const auto migrations = root.find("saveMigrations");
    if (migrations != root.end()) {
        if (!migrations->is_array() || migrations->size() > 64) {
            AddDiagnostic(result.diagnostics, "PXPKG1115",
                          "saveMigrations must be an array with at most 64 entries");
        } else {
            for (const auto& item : *migrations) {
                if (!item.is_object() || !item.contains("from") ||
                    !item["from"].is_object() || !item.contains("to") ||
                    !item["to"].is_object()) {
                    AddDiagnostic(result.diagnostics, "PXPKG1116",
                                  "each save migration requires from and to objects");
                    continue;
                }
                PackageSaveMigration migration;
                migration.id = item.value("id", std::string{});
                migration.asset = item.value("asset", std::string{});
                migration.fromContentVersion =
                    item["from"].value("contentVersion", std::string{});
                migration.fromSaveVersion =
                    item["from"].value("saveVersion", std::uint32_t{0});
                migration.toContentVersion =
                    item["to"].value("contentVersion", std::string{});
                migration.toSaveVersion =
                    item["to"].value("saveVersion", std::uint32_t{0});
                result.request.saveMigrations.push_back(std::move(migration));
            }
        }
    }
    return result;
}

std::string SerializePackageEvent(const PackageEvent& event) {
    Json object{ { "protocolVersion", 1 }, { "requestId", event.requestId } };
    switch (event.kind) {
        case PackageEventKind::Progress:
            object["event"] = "progress";
            object["phase"] = event.phase;
            object["current"] = event.current;
            object["total"] = event.total;
            object["message"] = event.message;
            break;
        case PackageEventKind::Completed:
            object["event"] = "completed";
            object["outputDir"] = px::PathToUtf8(event.outputDir);
            object["playerExecutable"] = px::PathToUtf8(event.playerExecutable);
            object["manifestPath"] = px::PathToUtf8(event.manifestPath);
            object["inputCount"] = event.inputCount;
            break;
        case PackageEventKind::Validated:
            object["event"] = "validated";
            object["inputCount"] = event.inputCount;
            object["deferredMediaCount"] = event.deferredMediaCount;
            break;
        case PackageEventKind::Cancelled:
            object["event"] = "cancelled";
            object["message"] = event.message;
            break;
        case PackageEventKind::Failed:
            object["event"] = "failed";
            object["code"] = event.code;
            object["message"] = event.message;
            object["retryable"] = event.retryable;
            {
                const auto diagnosticJson = [](const PackageDiagnostic& diagnostic) {
                    Json span = nullptr;
                    if (diagnostic.span) {
                        span = {{"path", diagnostic.span->path},
                                {"start", {{"line", diagnostic.span->start.line},
                                           {"column", diagnostic.span->start.column},
                                           {"offset", diagnostic.span->start.offset}}},
                                {"end", {{"line", diagnostic.span->end.line},
                                         {"column", diagnostic.span->end.column},
                                         {"offset", diagnostic.span->end.offset}}}};
                    }
                    return Json{{"severity", diagnostic.severity},
                                {"code", diagnostic.code},
                                {"message", diagnostic.message},
                                {"documentId", diagnostic.documentId},
                                {"sourceId", diagnostic.sourceId},
                                {"span", std::move(span)},
                                {"hint", diagnostic.hint},
                                {"cause", diagnostic.cause},
                                {"retryable", diagnostic.retryable}};
                };
                std::vector<PackageDiagnostic> diagnostics = event.diagnostics;
                if (diagnostics.empty())
                    diagnostics.push_back(
                        {event.code, event.message, event.retryable});
                object["diagnostic"] = diagnosticJson(diagnostics.front());
                object["diagnostics"] = Json::array();
                for (const auto& diagnostic : diagnostics)
                    object["diagnostics"].push_back(diagnosticJson(diagnostic));
                const auto& primary = diagnostics.front();
                object["severity"] = primary.severity;
                object["documentId"] = primary.documentId;
                object["sourceId"] = primary.sourceId;
                object["span"] = object["diagnostic"]["span"];
                object["hint"] = primary.hint;
                object["cause"] = primary.cause;
            }
            break;
    }
    return object.dump();
}

}  // namespace px::sdk
