#include "Engine/SDK/PackagerInternal.h"

// Validating a package request and its inputs before anything is written.

namespace px::sdk::packager {

namespace {

bool IsLocaleId(const std::string_view value) {
    std::size_t offset = 0;
    const auto separator = value.find('-');
    const auto language = value.substr(0, separator);
    if (language.size() < 2 || language.size() > 3 ||
        !std::ranges::all_of(language, [](const unsigned char character) {
            return std::isalpha(character) != 0;
        }))
        return false;
    if (separator == std::string_view::npos) return true;
    offset = separator + 1;
    while (offset < value.size()) {
        const auto next = value.find('-', offset);
        const auto segment = value.substr(
            offset, next == std::string_view::npos ? value.size() - offset
                                                    : next - offset);
        if (segment.size() < 2 || segment.size() > 8 ||
            !std::ranges::all_of(segment, [](const unsigned char character) {
                return std::isalnum(character) != 0;
            }))
            return false;
        if (next == std::string_view::npos) return true;
        offset = next + 1;
    }
    return false;
}

// These assets are not parsed by the project/Story/UI contract checks. Every
// archive path below independently hashes the source before promotion: the
// stream writer hashes the bytes it writes, cached entries recheck the source,
// and whole-shard reuse rehashes current sources. Deferring their first hash
// avoids reading large media twice while preserving a byte-level check.
bool CanDeferInputFingerprint(const std::string_view uri) {
    // MPEG transport streams and TypeScript modules share the .ts extension.
    // An authored module may be read during structural validation, so keep
    // ambiguous .ts inputs on the eager path.
    if (Lower(px::PathToUtf8(Utf8Path(uri).extension())) == ".ts")
        return false;
    return IsAlreadyCompressedMediaPath(uri) || IsStreamingMediaPath(uri);
}

std::filesystem::path WeakCanonical(const std::filesystem::path& path, std::error_code& error) {
    auto result = std::filesystem::weakly_canonical(path, error);
    if (error) return {};
    return result.lexically_normal();
}

bool EqualComponent(const std::filesystem::path& left, const std::filesystem::path& right) {
#ifdef _WIN32
    return Lower(px::PathToUtf8(left)) == Lower(px::PathToUtf8(right));
#else
    return left == right;
#endif
}

bool IsWithin(const std::filesystem::path& child, const std::filesystem::path& parent) {
    auto childIt = child.begin();
    for (auto parentIt = parent.begin(); parentIt != parent.end(); ++parentIt) {
        if (childIt == child.end() || !EqualComponent(*childIt, *parentIt)) {
            return false;
        }
        ++childIt;
    }
    return true;
}

bool ValidPublisherPublicKey(const std::string_view hex) {
    if (hex.size() != 130 || !hex.starts_with("04") || !CryptoReady())
        return false;
    std::array<std::uint8_t, 65> encoded{};
    const auto nibble = [](const char value) -> int {
        if (value >= '0' && value <= '9') return value - '0';
        if (value >= 'a' && value <= 'f') return value - 'a' + 10;
        return -1;
    };
    for (std::size_t index = 0; index < encoded.size(); ++index) {
        const auto high = nibble(hex[index * 2]);
        const auto low = nibble(hex[index * 2 + 1]);
        if (high < 0 || low < 0) return false;
        encoded[index] = static_cast<std::uint8_t>((high << 4) | low);
    }
    psa_key_attributes_t attributes = psa_key_attributes_init();
    psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_PUBLIC_KEY(
                                      PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attributes, 256);
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    mbedtls_svc_key_id_t keyId = MBEDTLS_SVC_KEY_ID_INIT;
    const auto imported = psa_import_key(&attributes, encoded.data(),
                                         encoded.size(), &keyId);
    psa_reset_key_attributes(&attributes);
    if (imported != PSA_SUCCESS) return false;
    return psa_destroy_key(keyId) == PSA_SUCCESS;
}

std::optional<std::string> ReadVerifiedTextFile(
    const ValidatedInput& input,
    std::vector<PackageDiagnostic>& diagnostics) {
    const auto text = ReadTextFile(input.source, input.input.size);
    if (!text) return std::nullopt;
    const auto digest = Sha256Text(*text);
    if (!digest || Hex(*digest) != Lower(input.input.fingerprint)) {
        AddDiagnostic(diagnostics, "PXPKG1216",
                      "input fingerprint changed: " + input.input.uri, true);
        return std::nullopt;
    }
    return text;
}

bool DecodeUtf8(const std::string_view text, std::set<std::uint32_t>& output) {
    for (std::size_t offset = 0; offset < text.size();) {
        const auto first = static_cast<std::uint8_t>(text[offset]);
        std::uint32_t codepoint = 0;
        std::size_t count = 0;
        if (first <= 0x7Fu) {
            codepoint = first;
            count = 1;
        } else if (first >= 0xC2u && first <= 0xDFu) {
            codepoint = first & 0x1Fu;
            count = 2;
        } else if (first >= 0xE0u && first <= 0xEFu) {
            codepoint = first & 0x0Fu;
            count = 3;
        } else if (first >= 0xF0u && first <= 0xF4u) {
            codepoint = first & 0x07u;
            count = 4;
        } else {
            return false;
        }
        if (offset + count > text.size()) return false;
        for (std::size_t index = 1; index < count; ++index) {
            const auto continuation =
                static_cast<std::uint8_t>(text[offset + index]);
            if ((continuation & 0xC0u) != 0x80u) return false;
            codepoint = (codepoint << 6u) | (continuation & 0x3Fu);
        }
        if ((count == 3 && codepoint < 0x800u) ||
            (count == 4 && codepoint < 0x10000u) ||
            codepoint > 0x10FFFFu ||
            (codepoint >= 0xD800u && codepoint <= 0xDFFFu))
            return false;
        const bool layoutControl = codepoint <= 0x20u ||
            (codepoint >= 0x7Fu && codepoint <= 0x9Fu) ||
            (codepoint >= 0x200Bu && codepoint <= 0x200Fu) ||
            (codepoint >= 0x202Au && codepoint <= 0x202Eu) ||
            (codepoint >= 0x2060u && codepoint <= 0x206Fu) ||
            (codepoint >= 0xFE00u && codepoint <= 0xFE0Fu) ||
            (codepoint >= 0xE0100u && codepoint <= 0xE01EFu) ||
            codepoint == 0xFEFFu;
        if (!layoutControl) output.insert(codepoint);
        offset += count;
    }
    return true;
}

std::string CodepointName(const std::uint32_t codepoint) {
    std::ostringstream output;
    output << "U+" << std::uppercase << std::hex << std::setfill('0')
           << std::setw(codepoint <= 0xFFFFu ? 4 : 6) << codepoint;
    return output.str();
}

void ValidateLocaleFontCoverage(
    const Json& localeDocument, const std::string_view locale,
    const RuntimeIrDocument* runtime,
    const std::unordered_map<std::string, const ValidatedInput*>& inputs,
    std::vector<PackageDiagnostic>& diagnostics) {
    const auto chain = localeDocument.find("fontChain");
    if (chain == localeDocument.end()) return;
    if (!chain->is_array() || chain->empty() || chain->size() > 16) {
        AddDiagnostic(diagnostics, "PXPKG1264",
                      "locale fontChain must contain 1 to 16 font assets: " +
                          std::string(locale));
        return;
    }

    std::set<std::string> fontPaths;
    std::vector<const ValidatedInput*> fontInputs;
    for (const auto& value : *chain) {
        if (!value.is_string()) {
            AddDiagnostic(diagnostics, "PXPKG1264",
                          "locale fontChain entries must be font asset paths: " +
                              std::string(locale));
            continue;
        }
        const std::string path = value.get<std::string>();
        const auto found = inputs.find(path);
        if (!IsSafeUri(path) ||
            (!path.ends_with(".ttf") && !path.ends_with(".otf")) ||
            !fontPaths.insert(path).second || found == inputs.end()) {
            AddDiagnostic(diagnostics, "PXPKG1265",
                          "locale font is unsafe, duplicated, unsupported, or missing from package inputs: " +
                              std::string(locale) + " -> " + path);
            continue;
        }
        fontInputs.push_back(found->second);
    }
    if (fontInputs.size() != chain->size()) return;

    std::set<std::uint32_t> codepoints;
    bool validText = true;
    for (auto entry = localeDocument["strings"].begin();
         entry != localeDocument["strings"].end(); ++entry) {
        if (!entry.value().is_string() ||
            !DecodeUtf8(entry.value().get_ref<const std::string&>(), codepoints)) {
            validText = false;
            AddDiagnostic(diagnostics, "PXPKG1266",
                          "locale strings must contain valid UTF-8 text values: " +
                              std::string(locale) + " -> " + entry.key());
        }
    }
    if (runtime) {
        for (const auto& operation : runtime->operations) {
            validText = DecodeUtf8(operation.text, codepoints) && validText;
            for (const auto& [name, value] : operation.arguments) {
                (void)name;
                validText = DecodeUtf8(value, codepoints) && validText;
            }
        }
    }
    if (!validText) return;

    static const bool ttfReady = TTF_Init();
    if (!ttfReady) {
        AddDiagnostic(diagnostics, "PXPKG1267",
                      "font coverage preflight could not initialize SDL_ttf", true);
        return;
    }
    struct FontCloser {
        void operator()(TTF_Font* font) const { TTF_CloseFont(font); }
    };
    std::vector<std::unique_ptr<TTF_Font, FontCloser>> fonts;
    for (const auto* input : fontInputs) {
        const auto encoded = input->source.generic_u8string();
        const std::string path(reinterpret_cast<const char*>(encoded.data()),
                               encoded.size());
        std::unique_ptr<TTF_Font, FontCloser> font(
            TTF_OpenFont(path.c_str(), 16.0f));
        if (!font) {
            AddDiagnostic(diagnostics, "PXPKG1267",
                          "locale font cannot be opened: " +
                              std::string(locale) + " -> " + input->input.uri);
            continue;
        }
        fonts.push_back(std::move(font));
    }
    if (fonts.size() != fontInputs.size()) return;

    std::vector<std::uint32_t> missing;
    for (const auto codepoint : codepoints) {
        if (!std::ranges::any_of(fonts, [codepoint](const auto& font) {
                return TTF_FontHasGlyph(font.get(), codepoint);
            }))
            missing.push_back(codepoint);
    }
    if (!missing.empty()) {
        std::ostringstream message;
        message << "locale fontChain does not cover " << missing.size()
                << " required glyph(s): " << locale << " -> ";
        const auto shown = (std::min)(missing.size(), std::size_t{16});
        for (std::size_t index = 0; index < shown; ++index) {
            if (index != 0) message << ", ";
            message << CodepointName(missing[index]);
        }
        if (shown != missing.size()) message << ", ...";
        AddDiagnostic(diagnostics, "PXPKG1268", message.str());
    }
}

// FreeType opens a font whose tables were shifted or truncated and then draws
// every glyph empty, so damage must be caught here rather than at runtime.
void ValidateFontFiles(const std::vector<ValidatedInput>& inputs,
                       std::vector<PackageDiagnostic>& diagnostics) {
    for (const auto& input : inputs) {
        const std::string uri = Lower(input.input.uri);
        if (!uri.ends_with(".ttf") && !uri.ends_with(".otf") && !uri.ends_with(".ttc"))
            continue;
        const auto bytes = ReadFile(input.source, input.input.size);
        if (!bytes) continue;
        const auto damage = FindFontFileDamage(*bytes);
        if (damage.empty()) continue;
        AddDiagnostic(diagnostics, "PXPKG1271",
                      "font file is damaged (" + damage +
                          ") and would draw no text; restore an unmodified copy and keep "
                          "text tools such as sed away from binary files: " +
                          input.input.uri,
                      false, input.input.uri);
    }
}

bool IsUuid(const std::string_view value) {
    if (value.size() != 36 || value[8] != '-' || value[13] != '-' || value[18] != '-' || value[23] != '-') {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (index == 8 || index == 13 || index == 18 || index == 23) continue;
        if (std::isxdigit(static_cast<unsigned char>(value[index])) == 0) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::optional<std::string> PlayerUiSceneId(const std::string_view text) {
    std::istringstream input{ std::string(text) };
    std::string line;
    while (std::getline(input, line)) {
        const auto first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos || line[first] == '#') continue;
        std::istringstream header(line.substr(first));
        std::string kind;
        int version = 0;
        std::string id;
        std::string type;
        header >> kind >> version >> id >> type;
        if (kind == "@pxscene" && version == 4 && IsUuid(id) && type == "UIScene") {
            return id;
        }
        break;
    }
    const auto studio = ParseUi(text);
    return studio.Valid() && IsUuid(studio.document.id)
               ? std::optional<std::string>{studio.document.id}
               : std::nullopt;
}

ValidationResult Validate(const PackageRequest& request,
                          const PackageEventSink& eventSink,
                          const PackageValidationDepth depth,
                          const bool deferFingerprintsUntilArchive) {
    ValidationResult result;
    auto& diagnostics = result.diagnostics;
    struct LocalizedOperationIdentity {
        std::string operationId;
        std::string sourceId;
        std::string kind;
    };
    struct LocalizedProgram {
        std::string locale;
        std::string documentId;
        std::vector<LocalizedOperationIdentity> operations;
    };
    std::vector<LocalizedProgram> localizedPrograms;
    std::optional<std::size_t> equivalentPrimaryLocale;
    if (!IsRequestId(request.requestId)) {
        AddDiagnostic(diagnostics, "PXPKG1201", "requestId contains unsupported characters");
    }
    if (!IsRequestId(request.gameId)) {
        AddDiagnostic(diagnostics, "PXPKG1226", "gameId is invalid");
    }
    if (!request.projectRoot.is_absolute() || !request.outputDir.is_absolute() ||
        !request.playerExecutable.is_absolute() || !request.cancelFile.is_absolute()) {
        AddDiagnostic(
            diagnostics,
            "PXPKG1202",
            "projectRoot, outputDir, playerExecutable, and cancelFile "
            "must be absolute"
        );
    }
    if (!request.cacheSourceDir.empty() &&
        (!request.cacheSourceDir.is_absolute() ||
         request.cacheSourceDir == request.cacheSourceDir.root_path() ||
         request.cacheSourceDir != request.cacheSourceDir.lexically_normal())) {
        AddDiagnostic(diagnostics, "PXPKG1240",
                      "cacheSourceDir must be a normalized absolute directory path");
    }
    if (request.title.empty() || request.title.size() > 512) {
        AddDiagnostic(diagnostics, "PXPKG1203", "title is invalid");
    }
    if (request.width < 320 || request.width > 16384 || request.height < 180 || request.height > 16384) {
        AddDiagnostic(diagnostics, "PXPKG1204", "width and height are outside the supported range");
    }
    if (!IsSafeUri(request.startScript) || !request.startScript.ends_with(".pxir")) {
        AddDiagnostic(diagnostics, "PXPKG1205", "startScript must be a project-relative .pxir runtime URI");
    }
    if (!IsSafeUri(request.sourceMap) || !request.sourceMap.ends_with(".pxmap")) {
        AddDiagnostic(diagnostics, "PXPKG1237",
                      "sourceMap must be a project-relative .pxmap URI");
    }
    if (request.contentVersion.empty() || request.contentVersion.size() > 128) {
        AddDiagnostic(diagnostics, "PXPKG1206", "contentVersion is invalid");
    }
    if (request.saveVersion == 0 || request.saveVersion > 1'000'000) {
        AddDiagnostic(diagnostics, "PXPKG1227", "saveVersion is invalid");
    }
    if (request.inputs.empty() || request.inputs.size() > kMaxInputs) {
        AddDiagnostic(diagnostics, "PXPKG1207", "inputs count is invalid");
    }
    if (request.archiveShards < 1 || request.archiveShards > 64) {
        AddDiagnostic(diagnostics, "PXPKG1241",
                      "archiveShards must be an integer from 1 to 64");
    }
    if (request.looseContent && request.encryption)
        AddDiagnostic(diagnostics, "PXPKG1292",
                      "a looseContent package cannot be encrypted: it has no archives");
    if (!request.publisherPublicKey.empty() &&
        !ValidPublisherPublicKey(request.publisherPublicKey))
        AddDiagnostic(diagnostics, "PXPKG1243",
                      "publisherPublicKey must be a valid lowercase SEC1 P-256 point");

    std::error_code error;
    const auto projectRoot = WeakCanonical(request.projectRoot, error);
    if (error || !std::filesystem::is_directory(projectRoot, error)) {
        AddDiagnostic(diagnostics, "PXPKG1208", "projectRoot is not a readable directory", true);
    }
    error.clear();
    const auto player = WeakCanonical(request.playerExecutable, error);
    if (error || !std::filesystem::is_regular_file(player, error)) {
        AddDiagnostic(diagnostics, "PXPKG1209", "playerExecutable is not a readable file", true);
    } else if (!request.targetPlatform.empty()) {
        // A Player for another platform is easy to pick by mistake; its
        // executable format says which platform it runs on.
        std::ifstream input(player, std::ios::binary);
        Bytes head(64 * 1024);
        input.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<std::size_t>(input.gcount()));
        if (const auto mismatch = branding::ExecutableTargetMismatch(head, request.targetPlatform))
            AddDiagnostic(diagnostics, "PXPKG1278", "playerExecutable does not match targetPlatform: " + *mismatch);
    }
    if (!request.icon.empty()) {
        std::error_code iconError;
        std::string extension = px::PathToUtf8(request.icon.extension());
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool readable = request.icon.is_absolute() && (extension == ".ico" || extension == ".png") &&
            std::filesystem::is_regular_file(request.icon, iconError);
        const auto size = readable ? std::filesystem::file_size(request.icon, iconError) : 0;
        if (!readable || iconError || size > 4 * 1024 * 1024)
            AddDiagnostic(diagnostics, "PXPKG1270",
                          "icon must be an absolute path to a readable .ico or .png file of at most 4 MiB", true);
    }
    if (request.outputDir == request.outputDir.root_path() || request.outputDir.filename().empty() ||
        request.outputDir != request.outputDir.lexically_normal()) {
        AddDiagnostic(diagnostics, "PXPKG1210", "outputDir cannot be a filesystem root");
    }
    error.clear();
    const auto outputDir = WeakCanonical(request.outputDir, error);
    if (error || IsWithin(projectRoot, outputDir) || IsWithin(player.parent_path(), outputDir)) {
        AddDiagnostic(diagnostics, "PXPKG1225", "outputDir cannot equal or contain projectRoot or the Player directory");
    }

    std::set<std::string> uris;
    std::set<std::string> uriKeys;
    std::vector<std::size_t> pendingFingerprints;
    result.inputs.reserve(request.inputs.size());
    for (std::size_t index = 0; index < request.inputs.size(); ++index) {
        if (index > 0 && index % 256 == 0) {
            EmitProgress(request, eventSink, "validate", index,
                         request.inputs.size(), "Checking package inputs");
        }
        if (Cancelled(request)) {
            result.cancelled = true;
            return result;
        }
        const auto& input = request.inputs[index];
        if (!IsSafeUri(input.uri)) {
            AddDiagnostic(diagnostics, "PXPKG1211", "input URI is not a normalized project-relative path: " + input.uri);
            continue;
        }
        const std::string uriKey =
#ifdef _WIN32
            Lower(input.uri);
#else
            input.uri;
#endif
        if (!uriKeys.insert(uriKey).second) {
            AddDiagnostic(diagnostics, "PXPKG1212", "input URI is duplicated: " + input.uri);
            continue;
        }
        uris.insert(input.uri);
        if (!IsFingerprint(input.fingerprint)) {
            AddDiagnostic(diagnostics, "PXPKG1213", "input fingerprint must be SHA-256: " + input.uri);
            continue;
        }
        error.clear();
        // A loose package's inputs are the CLI's own fresh artifact, which
        // holds no links: join them instead of resolving every one.
        const auto source = request.looseContent
                                ? (projectRoot / Utf8Path(input.uri)).lexically_normal()
                                : WeakCanonical(projectRoot / Utf8Path(input.uri), error);
        if (error || !IsWithin(source, projectRoot) || !std::filesystem::is_regular_file(source, error)) {
            AddDiagnostic(diagnostics, "PXPKG1214", "input is missing or escapes projectRoot: " + input.uri, true);
            continue;
        }
        error.clear();
        const auto actualSize = std::filesystem::file_size(source, error);
        if (error || actualSize != input.size) {
            AddDiagnostic(diagnostics, "PXPKG1215", "input size changed: " + input.uri, true);
            continue;
        }
        const bool deferredMedia =
            depth == PackageValidationDepth::Structural &&
            CanDeferInputFingerprint(input.uri);
        if (deferredMedia) ++result.deferredMediaCount;
        // A publishing run checks parsed document bytes at each read and
        // checks every file again while writing or reusing the archive.
        // Keep .ts eager: it may be an authored module, not video media.
        const bool deferForWrite = deferFingerprintsUntilArchive &&
            Lower(px::PathToUtf8(Utf8Path(input.uri).extension())) != ".ts";
        if (!deferredMedia && !deferForWrite) {
            if (depth == PackageValidationDepth::AllInputs)
                pendingFingerprints.push_back(result.inputs.size());
            else {
                const std::string actualFingerprint = ComputePackageFingerprint(source);
                if (actualFingerprint.empty() || actualFingerprint != Lower(input.fingerprint)) {
                    AddDiagnostic(diagnostics, "PXPKG1216", "input fingerprint changed: " + input.uri, true);
                    continue;
                }
            }
        }
        result.inputs.push_back({ input, source });
    }
    // Present for the reference checks below; never read or archived.
    for (const auto& uri : request.externalInputs) {
        const std::string uriKey =
#ifdef _WIN32
            Lower(uri);
#else
            uri;
#endif
        if (!IsSafeUri(uri) || !uriKeys.insert(uriKey).second) {
            AddDiagnostic(diagnostics, "PXPKG1291", "external input is unsafe or duplicates an input: " + uri);
            continue;
        }
        uris.insert(uri);
    }
    if (!pendingFingerprints.empty()) {
        unsigned workers = std::min<unsigned>(4, std::thread::hardware_concurrency());
        if (workers == 0) workers = 1;
#ifdef _WIN32
        char* configuredStorage = nullptr;
        std::size_t configuredSize = 0;
        _dupenv_s(&configuredStorage, &configuredSize,
                  "PRISMATIX_PACKAGE_HASH_WORKERS");
        const char* configured = configuredStorage;
#else
        const char* configured = std::getenv("PRISMATIX_PACKAGE_HASH_WORKERS");
#endif
        if (configured) {
            unsigned requested = 0;
            const auto end = configured + std::strlen(configured);
            const auto parsed = std::from_chars(configured, end, requested);
            if (parsed.ec == std::errc{} && parsed.ptr == end &&
                requested >= 1 && requested <= 8)
                workers = requested;
        }
#ifdef _WIN32
        std::free(configuredStorage);
#endif
        workers = static_cast<unsigned>(
            std::min<std::size_t>(workers, pendingFingerprints.size()));
        std::vector<std::uint8_t> mismatched(result.inputs.size(), 0);
        std::atomic<std::size_t> next{0};
        std::atomic<std::size_t> completed{0};
        std::atomic<bool> cancelled{false};
        const auto work = [&] {
            while (!cancelled.load(std::memory_order_relaxed)) {
                if (Cancelled(request)) {
                    cancelled.store(true, std::memory_order_relaxed);
                    break;
                }
                const auto pending = next.fetch_add(1, std::memory_order_relaxed);
                if (pending >= pendingFingerprints.size()) break;
                const auto inputIndex = pendingFingerprints[pending];
                const auto& candidate = result.inputs[inputIndex];
                const auto actual = ComputePackageFingerprint(candidate.source);
                if (actual.empty() || actual != Lower(candidate.input.fingerprint))
                    mismatched[inputIndex] = 1;
                completed.fetch_add(1, std::memory_order_relaxed);
            }
        };
        EmitProgress(request, eventSink, "validate-hash", 0,
                     pendingFingerprints.size(), "Hashing current package input bytes");
        {
            std::vector<std::jthread> threads;
            threads.reserve(workers);
            for (unsigned index = 0; index < workers; ++index)
                threads.emplace_back(work);
            std::size_t lastReport = 0;
            auto lastTime = std::chrono::steady_clock::now();
            while (!cancelled.load(std::memory_order_relaxed) &&
                   completed.load(std::memory_order_relaxed) < pendingFingerprints.size()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                const auto count = completed.load(std::memory_order_relaxed);
                const auto now = std::chrono::steady_clock::now();
                if (count - lastReport >= 256 ||
                    now - lastTime >= std::chrono::seconds(2)) {
                    EmitProgress(request, eventSink, "validate-hash", count,
                                 pendingFingerprints.size(),
                                 "Hashing current package input bytes");
                    lastReport = count;
                    lastTime = now;
                }
            }
        }
        if (cancelled.load(std::memory_order_relaxed) || Cancelled(request)) {
            result.cancelled = true;
            return result;
        }
        EmitProgress(request, eventSink, "validate-hash",
                     pendingFingerprints.size(), pendingFingerprints.size(),
                     "Checked current package input bytes");
        for (const auto inputIndex : pendingFingerprints) {
            if (mismatched[inputIndex])
                AddDiagnostic(diagnostics, "PXPKG1216",
                              "input fingerprint changed: " + result.inputs[inputIndex].input.uri,
                              true);
        }
    }
    EmitProgress(request, eventSink, "validate", request.inputs.size(),
                 request.inputs.size(),
                 deferFingerprintsUntilArchive
                     ? "Checked package inputs; source bytes will be verified while reading or writing"
                     : "Checked package inputs; " +
                           std::to_string(result.deferredMediaCount) +
                           " media fingerprint(s) will be verified during archive writing or reuse");
    if (Cancelled(request)) {
        result.cancelled = true;
        return result;
    }
    // The CLI compiled and checked this content moments before; a loose
    // development package only needs its inputs to exist.
    if (request.looseContent) return result;
    EmitProgress(request, eventSink, "validate-structure", 0, 1,
                 "Validating project, Story, UI, and resource contracts");
    std::set<std::string> migrationIds;
    std::unordered_map<std::string, const PackageSaveMigration*>
        migrationBySource;
    const auto migrationKey = [](const std::string_view content,
                                 const std::uint32_t version) {
        return std::string(content) + "\n" + std::to_string(version);
    };
    for (const auto& migration : request.saveMigrations) {
        const bool identityValid =
            IsRequestId(migration.id) &&
            !migration.fromContentVersion.empty() &&
            migration.fromContentVersion.size() <= 128 &&
            !migration.toContentVersion.empty() &&
            migration.toContentVersion.size() <= 128 &&
            migration.fromSaveVersion > 0 &&
            migration.fromSaveVersion <= 1'000'000 &&
            migration.toSaveVersion > 0 &&
            migration.toSaveVersion <= 1'000'000 &&
            IsSafeUri(migration.asset) &&
            migration.asset.ends_with(".pxsave-migration") &&
            migrationIds.insert(migration.id).second;
        const std::string sourceKey =
            migrationKey(migration.fromContentVersion,
                         migration.fromSaveVersion);
        if (!identityValid ||
            !migrationBySource.emplace(sourceKey, &migration).second) {
            AddDiagnostic(diagnostics, "PXPKG1232",
                          "save migration identity, endpoints, or asset is invalid or ambiguous");
            continue;
        }
        if (!uris.contains(migration.asset)) {
            AddDiagnostic(diagnostics, "PXPKG1233",
                          "save migration asset must be present in inputs: " +
                              migration.asset);
            continue;
        }
        const auto input = std::find_if(
            result.inputs.begin(), result.inputs.end(),
            [&](const auto& value) {
                return value.input.uri == migration.asset;
            });
        const auto text = input == result.inputs.end()
                               ? std::optional<std::string>{}
                               : ReadVerifiedTextFile(*input, diagnostics);
        const Json document = text
                                  ? Json::parse(*text, nullptr, false)
                                  : Json(Json::value_t::discarded);
        if (!text || document.is_discarded() || !document.is_object() ||
            document.value("format", std::string{}) !=
                "PrismatiXSaveMigration" ||
            document.value("schemaRevision", 0) != 1 ||
            document.value("id", std::string{}) != migration.id ||
            !document.contains("from") || !document["from"].is_object() ||
            !document.contains("to") || !document["to"].is_object() ||
            !document.contains("anchor") ||
            !document["anchor"].is_object() ||
            !document.contains("operations") ||
            !document["operations"].is_array() ||
            document["operations"].size() > 100'000 ||
            document["from"].value("contentVersion", std::string{}) !=
                migration.fromContentVersion ||
            document["from"].value("saveVersion", std::uint32_t{0}) !=
                migration.fromSaveVersion ||
            document["to"].value("contentVersion", std::string{}) !=
                migration.toContentVersion ||
            document["to"].value("saveVersion", std::uint32_t{0}) !=
                migration.toSaveVersion) {
            AddDiagnostic(diagnostics, "PXPKG1234",
                          "save migration asset does not match its manifest descriptor: " +
                              migration.asset);
        }
    }
    const std::string targetMigrationKey =
        migrationKey(request.contentVersion, request.saveVersion);
    for (const auto& migration : request.saveMigrations) {
        std::unordered_set<std::string> visited;
        std::string current = migrationKey(migration.fromContentVersion,
                                           migration.fromSaveVersion);
        for (std::size_t step = 0; current != targetMigrationKey; ++step) {
            if (step >= 64 || !visited.insert(current).second) {
                AddDiagnostic(diagnostics, "PXPKG1235",
                              "save migration chain contains a cycle or exceeds 64 steps");
                break;
            }
            const auto next = migrationBySource.find(current);
            if (next == migrationBySource.end()) {
                AddDiagnostic(diagnostics, "PXPKG1236",
                              "save migration chain does not reach the package content/save version");
                break;
            }
            current = migrationKey(next->second->toContentVersion,
                                   next->second->toSaveVersion);
        }
    }
    ValidateFontFiles(result.inputs, diagnostics);
    const auto projectInput = std::find_if(
        result.inputs.begin(), result.inputs.end(), [](const auto& input) {
            return input.input.uri == "project.pxproject";
        });
    if (projectInput == result.inputs.end()) {
        AddDiagnostic(diagnostics, "PXPKG1226",
                      "project.pxproject must be present in inputs");
    } else {
        const auto projectText =
            ReadVerifiedTextFile(*projectInput, diagnostics);
        std::unordered_map<std::string, const ValidatedInput*> packagedInputs;
        for (const auto& input : result.inputs)
            packagedInputs.emplace(input.input.uri, &input);
        const auto readPackaged =
            [&packagedInputs, &diagnostics](const std::string_view uri)
                -> std::optional<std::string> {
            const auto found = packagedInputs.find(std::string(uri));
            if (found == packagedInputs.end()) return std::nullopt;
            return ReadVerifiedTextFile(*found->second, diagnostics);
        };
        // Media a development run serves from the project folder exists too.
        const auto packagedExists =
            [&packagedInputs, &uris](const std::string_view uri) {
                return packagedInputs.contains(std::string(uri)) || uris.contains(std::string(uri));
            };
        if (!projectText) {
            AddDiagnostic(diagnostics, "PXPKG1227",
                          "project.pxproject could not be read", true);
        } else {
            const Json canonicalProject =
                Json::parse(*projectText, nullptr, false);
            bool projectValid = canonicalProject.is_object();
            static const std::set<std::string> projectFields{
                "format", "schemaRevision", "id", "name", "version",
                "contentVersion", "saveVersion", "graphicsTier",
                "effects",
                "saveMigrations", "engineCompatibility", "resolution",
                "entry", "defaultLocale", "supportedLocales", "storyIndex",
                "gameCatalog", "extensions", "uiEntryPoints", "assets",
                "characters", "uiComponents", "settings"};
            if (projectValid) {
                for (auto item = canonicalProject.begin();
                     item != canonicalProject.end(); ++item) {
                    if (!projectFields.contains(item.key())) projectValid = false;
                }
            }
            const auto requiredObject = [&canonicalProject](const char* name) {
                return canonicalProject.contains(name) &&
                       canonicalProject[name].is_object();
            };
            const auto requiredArray = [&canonicalProject](const char* name) {
                return canonicalProject.contains(name) &&
                       canonicalProject[name].is_array();
            };
            projectValid = projectValid &&
                canonicalProject.value("format", std::string{}) ==
                    "PrismatiXProject" &&
                canonicalProject.value("schemaRevision", 0) == 1 &&
                canonicalProject.value("id", std::string{}) == request.gameId &&
                !canonicalProject.value("name", std::string{}).empty() &&
                !canonicalProject.value("version", std::string{}).empty() &&
                canonicalProject.value("contentVersion", std::string{}) ==
                    request.contentVersion &&
                canonicalProject.value("saveVersion", std::uint32_t{0}) ==
                    request.saveVersion &&
                canonicalProject.value("graphicsTier", std::string("basic")) ==
                    request.graphicsTier &&
                requiredObject("resolution") && requiredObject("entry") &&
                requiredArray("supportedLocales") &&
                requiredArray("extensions") &&
                requiredObject("uiEntryPoints") &&
                canonicalProject.contains("storyIndex") &&
                canonicalProject["storyIndex"].is_string() &&
                canonicalProject.contains("gameCatalog") &&
                canonicalProject["gameCatalog"].is_string() &&
                canonicalProject.contains("defaultLocale") &&
                canonicalProject["defaultLocale"].is_string();
            if (projectValid) {
                const auto& resolution = canonicalProject["resolution"];
                const auto& entry = canonicalProject["entry"];
                projectValid = resolution.value("width", 0) == request.width &&
                    resolution.value("height", 0) == request.height &&
                    !entry.value("story", std::string{}).empty() &&
                    !entry.value("ui", std::string{}).empty();
            }
            if (!projectValid) {
                AddDiagnostic(
                    diagnostics, "PXPKG1240",
                    "project.pxproject is not a canonical revision-1 project contract or disagrees with the package request");
            } else {
                const std::string storyIndex =
                    canonicalProject["storyIndex"].get<std::string>();
                if (!IsSafeUri(storyIndex) ||
                    !storyIndex.ends_with(".pxindex") ||
                    !packagedInputs.contains(storyIndex)) {
                    AddDiagnostic(diagnostics, "PXPKG1241",
                                  "canonical project storyIndex is missing from package inputs");
                }
                const std::string defaultLocale =
                    canonicalProject["defaultLocale"].get<std::string>();
                bool defaultDeclared = false;
                std::set<std::string> localeIds;
                const auto localeCount = canonicalProject["supportedLocales"].size();
                std::size_t localeIndex = 0;
                for (const auto& locale : canonicalProject["supportedLocales"]) {
                    EmitProgress(request, eventSink, "validate-locales",
                                 localeIndex++, localeCount,
                                 locale.is_string()
                                     ? "Validating locale " + locale.get<std::string>()
                                     : "Validating locale descriptor");
                    if (!locale.is_string() ||
                        !IsLocaleId(locale.get<std::string>()) ||
                        !localeIds.insert(locale.get<std::string>()).second) {
                        AddDiagnostic(diagnostics, "PXPKG1242",
                                      "supportedLocales contains an invalid or duplicate locale");
                        continue;
                    }
                    const std::string id = locale.get<std::string>();
                    if (id == defaultLocale) defaultDeclared = true;
                    const std::string localePath =
                        "Content/Localization/" + id + ".json";
                    const auto localeText = readPackaged(localePath);
                    const Json localeDocument =
                        localeText ? Json::parse(*localeText, nullptr, false)
                                   : Json(Json::value_t::discarded);
                    if (!localeText || localeDocument.is_discarded() ||
                        !localeDocument.is_object() ||
                        localeDocument.value("format", std::string{}) !=
                            "PrismatiXLocale" ||
                        localeDocument.value("schemaRevision", 0) != 1 ||
                        localeDocument.value("locale", std::string{}) != id ||
                        !localeDocument.contains("strings") ||
                        !localeDocument["strings"].is_object()) {
                        AddDiagnostic(diagnostics, "PXPKG1243",
                                      "canonical locale is missing or has mismatched identity: " + id);
                    }
                    const std::string runtimePath =
                        "Runtime/Locales/" + id + "/main.pxir";
                    const std::string sourceMapPath =
                        "Runtime/Locales/" + id + "/main.pxmap";
                    const auto runtimeText = readPackaged(runtimePath);
                    const auto mapText = readPackaged(sourceMapPath);
                    const auto runtime = runtimeText
                                             ? ParseRuntimeIr(*runtimeText)
                                             : RuntimeIrParseResult{};
                    const auto map = mapText ? ParseSourceMap(*mapText)
                                             : SourceMapParseResult{};
                    if (!runtimeText || !mapText || !runtime.Valid() ||
                        !map.Valid() ||
                        runtime.document.documentId != map.document.documentId ||
                        runtime.document.operations.size() !=
                            map.document.mappings.size()) {
                        AddDiagnostic(
                            diagnostics, "PXPKG1260",
                            "locale RuntimeIR/source-map pair is missing or invalid: " +
                                id);
                    } else {
                        bool identitiesValid = true;
                        for (const auto& operation : runtime.document.operations) {
                            const auto* mapping =
                                map.document.Find(operation.operationId);
                            if (!mapping ||
                                mapping->sourceId != operation.sourceId ||
                                mapping->startLine != operation.sourceLine ||
                                !packagedInputs.contains(mapping->sourceUri)) {
                                identitiesValid = false;
                                break;
                            }
                        }
                        if (!identitiesValid) {
                            AddDiagnostic(
                                diagnostics, "PXPKG1261",
                                "locale RuntimeIR source identities are not fully packaged: " +
                                    id);
                        } else {
                            ValidateLocaleFontCoverage(
                                localeDocument, id, &runtime.document,
                                packagedInputs, diagnostics);
                            LocalizedProgram topology{id, runtime.document.documentId, {}};
                            topology.operations.reserve(runtime.document.operations.size());
                            for (const auto& operation : runtime.document.operations) {
                                topology.operations.push_back({operation.operationId,
                                                             operation.sourceId, operation.kind});
                            }
                            localizedPrograms.push_back(std::move(topology));
                            const auto primaryRuntime = packagedInputs.find(request.startScript);
                            const auto primaryMap = packagedInputs.find(request.sourceMap);
                            const auto localeRuntime = packagedInputs.find(runtimePath);
                            const auto localeMap = packagedInputs.find(sourceMapPath);
                            // Runtime IR and source maps are not deferred media:
                            // each has passed raw SHA-256 verification. Reuse only when
                            // the locale pair also covered every primary
                            // Runtime IR/source-map identity check, including sourceLine.
                            const auto sameValidatedInput = [](const ValidatedInput* left,
                                                               const ValidatedInput* right) {
                                return left->input.size == right->input.size &&
                                       Lower(left->input.fingerprint) == Lower(right->input.fingerprint);
                            };
                            if (!equivalentPrimaryLocale &&
                                primaryRuntime != packagedInputs.end() &&
                                primaryMap != packagedInputs.end() &&
                                localeRuntime != packagedInputs.end() &&
                                localeMap != packagedInputs.end() &&
                                sameValidatedInput(primaryRuntime->second, localeRuntime->second) &&
                                sameValidatedInput(primaryMap->second, localeMap->second)) {
                                equivalentPrimaryLocale = localizedPrograms.size() - 1;
                            }
                        }
                    }
                }
                if (localeCount != 0) {
                    EmitProgress(request, eventSink, "validate-locales",
                                 localeCount, localeCount,
                                 "Validated locale Runtime IR and source maps");
                }
                if (!defaultDeclared) {
                    AddDiagnostic(diagnostics, "PXPKG1244",
                                  "defaultLocale is not present in supportedLocales");
                }
                std::vector<std::string> projectExtensions;
                for (const auto& extension : canonicalProject["extensions"]) {
                    if (!extension.is_string() ||
                        !IsSafeUri(extension.get<std::string>()) ||
                        !extension.get<std::string>().ends_with(".pxextension") ||
                        !packagedInputs.contains(extension.get<std::string>())) {
                        AddDiagnostic(diagnostics, "PXPKG1245",
                                      "project extension is invalid or missing from package inputs");
                        continue;
                    }
                    const std::string manifestPath = extension.get<std::string>();
                    projectExtensions.push_back(manifestPath);
                    const auto manifestText = readPackaged(manifestPath);
                    const Json extensionManifest = manifestText
                        ? Json::parse(*manifestText, nullptr, false)
                        : Json(Json::value_t::discarded);
                    if (!manifestText || extensionManifest.is_discarded() ||
                        !extensionManifest.is_object() ||
                        extensionManifest.value("format", std::string{}) !=
                            "PrismatiXExtension" ||
                        extensionManifest.value("schemaRevision", 0) != 1 ||
                        extensionManifest.value("language", std::string{}) !=
                            "javascript" ||
                        !semver::Parse(extensionManifest.value(
                            "version", std::string{}))) {
                        AddDiagnostic(diagnostics, "PXPKG1247",
                                      "extension manifest is not a canonical revision-1 JavaScript extension: " + manifestPath);
                        continue;
                    }
                    const auto compatible = semver::Satisfies(
                        semver::Version{::px::sdk::kEngineVersionMajor,
                                        ::px::sdk::kEngineVersionMinor,
                                        ::px::sdk::kEngineVersionPatch},
                        extensionManifest.value("requiredEngineVersion",
                                                std::string{}));
                    if (!compatible || !*compatible) {
                        AddDiagnostic(diagnostics, "PXPKG1248",
                                      "extension requiredEngineVersion is invalid or incompatible: " + manifestPath);
                    }
                    const auto capabilities = extensionManifest.find("capabilities");
                    std::set<std::string> declaredCapabilities;
                    if (capabilities == extensionManifest.end() ||
                        !capabilities->is_array()) {
                        AddDiagnostic(diagnostics, "PXPKG1249",
                                      "extension capabilities must be an array: " + manifestPath);
                    } else {
                        for (const auto& capability : *capabilities) {
                            if (!capability.is_string() ||
                                !std::set<std::string>{"runtime", "animation", "ui", "audio", "raw.mesh", "raw.texture", "raw.target", "native",
                                                       "video", "persistence", "input", "render", "net"}
                                     .contains(capability.get<std::string>()) ||
                                !declaredCapabilities.insert(
                                    capability.get<std::string>()).second) {
                                AddDiagnostic(diagnostics, "PXPKG1249",
                                              "extension capability is unsupported or duplicated: " + manifestPath);
                            }
                        }
                    }
                    const std::string entryPath =
                        extensionManifest.value("entry", std::string{});
                    const auto separator = manifestPath.find_last_of('/');
                    const std::string resolvedEntry =
                        separator == std::string::npos
                            ? entryPath
                            : manifestPath.substr(0, separator + 1) + entryPath;
                    if (!IsSafeUri(entryPath) || !entryPath.ends_with(".js") ||
                        !IsSafeUri(resolvedEntry) ||
                        !packagedInputs.contains(resolvedEntry)) {
                        AddDiagnostic(diagnostics, "PXPKG1250",
                                      "extension entry is unsafe or missing from package inputs: " + manifestPath);
                    }
                    const auto modules = extensionManifest.find("modules");
                    if (modules != extensionManifest.end()) {
                        if (!modules->is_array() || modules->size() > 1024) {
                            AddDiagnostic(diagnostics, "PXPKG1252",
                                          "extension modules must be a bounded array: " + manifestPath);
                        } else {
                            std::set<std::string> uniqueModules;
                            for (const auto& module : *modules) {
                                if (!module.is_string()) {
                                    AddDiagnostic(diagnostics, "PXPKG1252",
                                                  "extension module path must be a string: " + manifestPath);
                                    continue;
                                }
                                const std::string modulePath = module.get<std::string>();
                                const std::string resolvedModule =
                                    separator == std::string::npos
                                        ? modulePath
                                        : manifestPath.substr(0, separator + 1) + modulePath;
                                if (!IsSafeUri(modulePath) ||
                                    !modulePath.ends_with(".js") ||
                                    !IsSafeUri(resolvedModule) ||
                                    !uniqueModules.insert(resolvedModule).second ||
                                    !packagedInputs.contains(resolvedModule)) {
                                    AddDiagnostic(diagnostics, "PXPKG1252",
                                                  "extension module is unsafe, duplicated, or missing from package inputs: " +
                                                      manifestPath + " -> " + modulePath);
                                }
                            }
                        }
                    }
                }
                if (projectExtensions != request.extensions) {
                    AddDiagnostic(diagnostics, "PXPKG1251",
                                  "package request extensions do not exactly match project.pxproject");
                }
                for (auto ui = canonicalProject["uiEntryPoints"].begin();
                     ui != canonicalProject["uiEntryPoints"].end(); ++ui) {
                    if (!ui.value().is_string() ||
                        !IsSafeUri(ui.value().get<std::string>()) ||
                        !packagedInputs.contains(ui.value().get<std::string>())) {
                        AddDiagnostic(diagnostics, "PXPKG1246",
                                      "project UI entry point is invalid or missing from package inputs");
                    }
                }
                if (const auto components = canonicalProject.find("uiComponents");
                    components != canonicalProject.end()) {
                    if (!components->is_array() || components->size() > 100'000) {
                        AddDiagnostic(diagnostics, "PXPKG1257",
                                      "project uiComponents must be a bounded array");
                    } else {
                        std::set<std::string> componentIds;
                        for (const auto& descriptor : *components) {
                            if (!descriptor.is_object() ||
                                !descriptor.contains("id") ||
                                !descriptor["id"].is_string() ||
                                !descriptor.contains("source") ||
                                !descriptor["source"].is_string()) {
                                AddDiagnostic(diagnostics, "PXPKG1258",
                                              "UI component descriptor is malformed");
                                continue;
                            }
                            const std::string id = descriptor["id"].get<std::string>();
                            const std::string path = descriptor["source"].get<std::string>();
                            const auto source = packagedInputs.find(path);
                            if (!componentIds.insert(id).second ||
                                !IsSafeUri(path) || source == packagedInputs.end()) {
                                AddDiagnostic(diagnostics, "PXPKG1259",
                                              "UI component identity is duplicated or its source is missing");
                                continue;
                            }
                            const auto componentText = ReadVerifiedTextFile(
                                *source->second, diagnostics);
                            const auto component = componentText
                                ? ParseUiComponent(*componentText)
                                : UiComponentParseResult{};
                            if (!componentText) {
                                AddDiagnostic(diagnostics, "PXPKG1260",
                                              "UI component document could not be read: " + path,
                                              true);
                            } else if (!component.Valid()) {
                                for (const auto& issue : component.diagnostics)
                                    AddDiagnostic(diagnostics, issue.code,
                                                  issue.message, false, path);
                            } else if (component.document.content.id != id) {
                                AddDiagnostic(diagnostics, "PXPKG1260",
                                              "UI component document identity disagrees with its descriptor: " + path);
                            }
                        }
                    }
                }
            }
            EmitProgress(request, eventSink, "validate-characters", 0, 1,
                         "Validating character and expression resources");
            const auto characters = LoadCharacterResources(
                *projectText, readPackaged, packagedExists);
            EmitProgress(request, eventSink, "validate-characters", 1, 1,
                         "Validated character and expression resources");
            for (const auto& diagnostic : characters.diagnostics) {
                AddDiagnostic(
                    diagnostics, diagnostic.code,
                    diagnostic.message +
                        (diagnostic.path.empty()
                             ? std::string{}
                             : std::string(" [") + diagnostic.path + "]"));
            }
            if (characters.diagnostics.empty()) {
                const Json projectDocument = Json::parse(*projectText, nullptr, false);
                const std::string canonicalCatalog =
                    projectDocument.is_object()
                        ? projectDocument.value("gameCatalog", std::string{})
                        : std::string{};
                if (!canonicalCatalog.empty()) {
                    const auto catalog = packagedInputs.find(canonicalCatalog);
                    if (!IsSafeUri(canonicalCatalog) ||
                        !canonicalCatalog.ends_with(".pxgame") ||
                        catalog == packagedInputs.end()) {
                        AddDiagnostic(diagnostics, "PXPKG1230",
                                      "canonical project gameCatalog must identify a packaged .pxgame document");
                    } else {
                        const auto catalogText = ReadVerifiedTextFile(
                            *catalog->second, diagnostics);
                        if (!catalogText) {
                            AddDiagnostic(diagnostics, "PXPKG1231",
                                          "canonical gameCatalog could not be read", true);
                        } else {
                            auto runtimeCatalog = LoadCanonicalGameCatalogResources(
                                *catalogText, canonicalCatalog);
                            if (runtimeCatalog.Valid() &&
                                !runtimeCatalog.document.gallery.empty()) {
                                runtimeCatalog = ResolveGameCatalogGalleryResources(
                                    std::move(runtimeCatalog.document), *projectText,
                                    packagedExists, canonicalCatalog);
                            }
                            for (const auto& diagnostic : runtimeCatalog.diagnostics)
                                AddDiagnostic(diagnostics, diagnostic.code,
                                              diagnostic.message);
                        }
                    }
                } else {
                    AddDiagnostic(
                        diagnostics, "PXPKG1228",
                        "project must declare a canonical gameCatalog .pxgame document");
                }
            }
        }
    }
    std::optional<RuntimeIrDocument> packagedRuntimeIr;
    std::optional<SourceMapDocument> packagedSourceMap;
    if (!uris.contains(request.startScript)) {
        AddDiagnostic(diagnostics, "PXPKG1217", "startScript must be present in inputs");
    } else if (!equivalentPrimaryLocale) {
        const auto script = std::find_if(result.inputs.begin(), result.inputs.end(), [&](const auto& input) { return input.input.uri == request.startScript; });
        if (script != result.inputs.end()) {
            const auto text = ReadVerifiedTextFile(*script, diagnostics);
            const auto parsed = text ? ParseRuntimeIr(*text)
                                     : RuntimeIrParseResult{};
            if (!text || !parsed.Valid()) {
                AddDiagnostic(diagnostics, "PXPKG1223", "startScript is not valid compiled Runtime IR");
            } else {
                packagedRuntimeIr = parsed.document;
            }
        }
    }
    if (!uris.contains(request.sourceMap)) {
        AddDiagnostic(diagnostics, "PXPKG1238",
                      "sourceMap must be present in inputs");
    } else if (!equivalentPrimaryLocale) {
        const auto sourceMap = std::find_if(
            result.inputs.begin(), result.inputs.end(), [&](const auto& input) {
                return input.input.uri == request.sourceMap;
            });
        const auto text = sourceMap == result.inputs.end()
                               ? std::optional<std::string>{}
                               : ReadVerifiedTextFile(*sourceMap, diagnostics);
        const auto parsed = text ? ParseSourceMap(*text)
                                 : SourceMapParseResult{};
        if (!text || !parsed.Valid()) {
            AddDiagnostic(diagnostics, "PXPKG1239",
                          "sourceMap is not a valid canonical source map");
            for (const auto& issue : parsed.diagnostics) {
                AddDiagnostic(diagnostics, issue.code, issue.message);
            }
        } else {
            packagedSourceMap = parsed.document;
        }
    }
    if (packagedRuntimeIr && packagedSourceMap) {
        if (packagedRuntimeIr->documentId != packagedSourceMap->documentId) {
            AddDiagnostic(diagnostics, "PXPKG1252",
                          "sourceMap documentId does not match startScript Runtime IR");
        }
        if (packagedRuntimeIr->operations.size() !=
            packagedSourceMap->mappings.size()) {
            AddDiagnostic(diagnostics, "PXPKG1253",
                          "sourceMap must contain exactly one mapping per Runtime IR operation");
        }
        for (const auto& operation : packagedRuntimeIr->operations) {
            const auto* mapping = packagedSourceMap->Find(operation.operationId);
            if (!mapping) {
                AddDiagnostic(diagnostics, "PXPKG1254",
                              "sourceMap is missing operationId: " + operation.operationId);
                continue;
            }
            if (mapping->sourceId != operation.sourceId ||
                mapping->startLine != operation.sourceLine) {
                AddDiagnostic(diagnostics, "PXPKG1255",
                              "sourceMap identity or source line disagrees with Runtime IR: " +
                                  operation.operationId);
            }
            if (!uris.contains(mapping->sourceUri)) {
                AddDiagnostic(diagnostics, "PXPKG1256",
                              "sourceMap sourceUri is not packaged: " +
                                  mapping->sourceUri);
            }
        }
    }
    const auto validateLocalizedTopology =
        [&](const std::string_view documentId, const auto& canonicalOperations) {
        for (const auto& localized : localizedPrograms) {
            if (localized.documentId != documentId ||
                localized.operations.size() != canonicalOperations.size()) {
                AddDiagnostic(diagnostics, "PXPKG1262",
                              "locale Story topology differs from package entry: " +
                                  localized.locale);
                continue;
            }
            for (std::size_t index = 0;
                 index < canonicalOperations.size(); ++index) {
                const auto& canonical = canonicalOperations[index];
                const auto& translated = localized.operations[index];
                if (canonical.operationId != translated.operationId ||
                    canonical.sourceId != translated.sourceId ||
                    canonical.kind != translated.kind) {
                    AddDiagnostic(
                        diagnostics, "PXPKG1263",
                        "locale Story stable identity differs at operation " +
                            std::to_string(index) + ": " + localized.locale);
                    break;
                }
            }
        }
    };
    if (equivalentPrimaryLocale) {
        const auto& canonical = localizedPrograms[*equivalentPrimaryLocale];
        validateLocalizedTopology(canonical.documentId, canonical.operations);
        EmitProgress(request, eventSink, "validate-primary-reuse", 1, 1,
                     "Reused verified locale Runtime IR and source map for package entry");
    } else if (packagedRuntimeIr && packagedSourceMap) {
        validateLocalizedTopology(packagedRuntimeIr->documentId,
                                  packagedRuntimeIr->operations);
    }
    std::set<std::string> routeIds;
    for (const auto& route : request.routes) {
        if (route.id.empty() || route.id.size() > 128 ||
            !std::all_of(route.id.begin(), route.id.end(), [](const unsigned char c) {
                return std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.';
            })) {
            AddDiagnostic(diagnostics, "PXPKG1218", "route id is invalid");
        } else if (!routeIds.insert(route.id).second) {
            AddDiagnostic(diagnostics, "PXPKG1219", "route id is duplicated: " + route.id);
        }
        if (!IsSafeUri(route.scene) ||
            (!route.scene.ends_with(".pxscene") &&
             !route.scene.ends_with(".pxui"))) {
            AddDiagnostic(diagnostics, "PXPKG1220", "route scene must be a project-relative .pxscene or .pxui URI: " + route.scene);
            continue;
        }
        if (!uris.contains(route.scene)) {
            AddDiagnostic(diagnostics, "PXPKG1221", "route scene must be present in inputs: " + route.scene);
        }
        else {
            const auto scene = std::find_if(result.inputs.begin(), result.inputs.end(), [&](const auto& input) { return input.input.uri == route.scene; });
            if (scene != result.inputs.end()) {
                const auto text = ReadVerifiedTextFile(*scene, diagnostics);
                if (!text) {
                    AddDiagnostic(diagnostics, "PXPKG1224", "route scene is neither a typed UIScene nor UI document: " + route.scene);
                } else if (route.scene.ends_with(".pxui")) {
                    const auto parsed = ParseUi(*text);
                    if (!parsed.Valid()) {
                        for (const auto& issue : parsed.diagnostics)
                            AddDiagnostic(diagnostics, issue.code,
                                          issue.message, false, route.scene);
                    }
                } else if (!PlayerUiSceneId(*text)) {
                    AddDiagnostic(diagnostics, "PXPKG1224",
                                  "route scene is not a typed UIScene: " +
                                      route.scene);
                }
            }
        }
    }
    if (!request.startRoute.empty() && !routeIds.contains(request.startRoute)) {
        AddDiagnostic(diagnostics, "PXPKG1222", "startRoute must identify one of the packaged routes");
    }
    EmitProgress(request, eventSink, "validate-structure", 1, 1,
                 "Validated project, Story, UI, and resource contracts");
    return result;
}

}  // namespace px::sdk::packager
