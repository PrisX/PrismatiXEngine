#include "Engine/SDK/PackagerInternal.h"

// Compiling custom effects to every GPU backend's shader formats.

namespace px::sdk::packager {

namespace {

bool ShaderCrossReady() {
    static std::once_flag once;
    static bool ready = false;
#if PRISMATIX_OFFLINE_SHADER_COMPILER
    std::call_once(once, [] { ready = SDL_ShaderCross_Init(); });
#else
    std::call_once(once, [] {
        SDL_SetError("the offline shader compiler exists only in host builds");
    });
#endif
    return ready;
}

std::optional<std::array<float, 4>> EffectDefault(
    const Json& value, const std::string_view type) {
    std::array<float, 4> result{};
    const auto finite = [](const Json& item, float& output) {
        if (!item.is_number()) return false;
        const double number = item.get<double>();
        if (!std::isfinite(number) ||
            number < -(std::numeric_limits<float>::max)() ||
            number > (std::numeric_limits<float>::max)())
            return false;
        output = static_cast<float>(number);
        return true;
    };
    if (type == "number") {
        return finite(value, result[0])
                   ? std::optional<std::array<float, 4>>(result)
                   : std::nullopt;
    }
    const std::size_t required = type == "vec2" ? 2 : type == "color" ? 4 : 0;
    if (required == 0 || !value.is_array() || value.size() != required)
        return std::nullopt;
    for (std::size_t index = 0; index < required; ++index) {
        if (!finite(value[index], result[index])) return std::nullopt;
        if (type == "color" &&
            (result[index] < 0.0f || result[index] > 1.0f))
            return std::nullopt;
    }
    return result;
}

#if PRISMATIX_OFFLINE_SHADER_COMPILER
// The DirectX Shader Compiler executable the Packager runs to make DXIL when
// SDL_shadercross has none linked in (macOS, arm64 Linux), or when
// PRISMATIX_DXC names one explicitly: PRISMATIX_DXC, the Vulkan SDK's
// (VULKAN_SDK/bin), then PATH.
std::optional<std::filesystem::path> ExternalDxc(const bool search) {
    std::error_code error;
    const auto file = [&](const std::filesystem::path& path) {
        return !path.empty() && std::filesystem::is_regular_file(path, error);
    };
    if (const char* explicitPath = SDL_getenv("PRISMATIX_DXC"); explicitPath && *explicitPath) {
        const auto path = px::PathFromUtf8(explicitPath);
        return file(path) ? std::optional(path) : std::nullopt;
    }
    if (!search) return std::nullopt;
#ifdef _WIN32
    constexpr char separator = ';';
    const std::string name = "dxc.exe";
#else
    constexpr char separator = ':';
    const std::string name = "dxc";
#endif
    if (const char* sdk = SDL_getenv("VULKAN_SDK"); sdk && *sdk) {
        const auto path = px::PathFromUtf8(sdk) / "bin" / name;
        if (file(path)) return path;
    }
    if (const char* paths = SDL_getenv("PATH"); paths) {
        std::string_view rest(paths);
        while (!rest.empty()) {
            const auto end = rest.find(separator);
            const auto directory = rest.substr(0, end);
            if (!directory.empty()) {
                const auto path = px::PathFromUtf8(std::string(directory)) / name;
                if (file(path)) return path;
            }
            if (end == std::string_view::npos) break;
            rest.remove_prefix(end + 1);
        }
    }
    return std::nullopt;
}

// SDL's renderer hands a fragment shader the vertex colour at TEXCOORD0 and
// the texture coordinate at TEXCOORD1. A shader that reads the coordinate
// but not the colour loses the colour input on its way through SPIR-V, and
// Direct3D 12 then links the coordinate to the colour's register: the effect
// sees one texel everywhere (Vulkan and Metal match by location and are
// unaffected). Declaring the colour again keeps the registers in step.
std::string KeepVertexColorInput(std::string hlsl) {
    const auto start = hlsl.find("struct SPIRV_Cross_Input");
    if (start == std::string::npos) return hlsl;
    const auto open = hlsl.find('{', start);
    const auto close = open == std::string::npos ? open : hlsl.find("};", open);
    if (close == std::string::npos) return hlsl;
    if (std::string_view(hlsl).substr(open, close - open).find(": TEXCOORD0;") != std::string_view::npos) return hlsl;
    hlsl.insert(open + 1, "\n    float4 prismatix_vertex_color : TEXCOORD0;");
    return hlsl;
}

// SPIR-V to HLSL (SPIRV-Cross) with the vertex colour input kept.
std::optional<std::string> DxilReadyHlsl(const SDL_ShaderCross_SPIRV_Info& spirvInfo, std::string& failure) {
    void* translated = SDL_ShaderCross_TranspileHLSLFromSPIRV(&spirvInfo);
    if (!translated) {
        failure = std::string("SPIR-V to HLSL failed: ") + SDL_GetError();
        return std::nullopt;
    }
    std::string hlsl(static_cast<const char*>(translated));
    SDL_free(translated);
    return KeepVertexColorInput(std::move(hlsl));
}

// Compiles a fragment shader's SPIR-V to DXIL the way SDL_shadercross does
// with its linked DXC (HLSL shader model 6.0 from SPIRV-Cross, then
// `dxc -T ps_6_0 -E main`), with an external dxc. Rejects unsigned DXIL:
// Direct3D 12 loads only DXIL the validator signed.
std::optional<Bytes> CompileDxilWithExternalDxc(const std::filesystem::path& dxc,
                                                const SDL_ShaderCross_SPIRV_Info& spirvInfo,
                                                std::string& failure) {
    const auto ready = DxilReadyHlsl(spirvInfo, failure);
    if (!ready) return std::nullopt;
    const std::string& hlsl = *ready;
    static std::atomic<unsigned> sequence{0};
    std::error_code error;
    const auto scratch = std::filesystem::temp_directory_path(error) /
                         ("prismatix-dxc-" + std::to_string(SDL_GetCurrentThreadID()) + "-" +
                          std::to_string(sequence.fetch_add(1)) + "-" +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (error || !std::filesystem::create_directories(scratch, error) || error) {
        failure = "cannot create a temporary folder for dxc";
        return std::nullopt;
    }
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    } cleanup{scratch};
    const auto source = scratch / "effect.hlsl";
    const auto output = scratch / "effect.dxil";
    {
        std::ofstream stream(source, std::ios::binary);
        stream.write(hlsl.data(), static_cast<std::streamsize>(hlsl.size()));
        if (!stream) {
            failure = "cannot write the HLSL for dxc";
            return std::nullopt;
        }
    }
    const std::string dxcPath = px::PathToUtf8(dxc);
    const std::string sourcePath = px::PathToUtf8(source);
    const std::string outputPath = px::PathToUtf8(output);
    const char* arguments[] = {dxcPath.c_str(), "-T", "ps_6_0", "-E", "main", "-Fo", outputPath.c_str(),
                               sourcePath.c_str(), nullptr};
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments);
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process* process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (!process) {
        failure = "cannot run " + dxcPath + ": " + SDL_GetError();
        return std::nullopt;
    }
    std::size_t outputSize = 0;
    int exitCode = -1;
    void* printed = SDL_ReadProcess(process, &outputSize, &exitCode);
    const std::string messages = printed ? std::string(static_cast<const char*>(printed), outputSize) : std::string{};
    SDL_free(printed);
    SDL_DestroyProcess(process);
    if (exitCode != 0) {
        failure = dxcPath + " exited with " + std::to_string(exitCode) + ": " + messages.substr(0, 2048);
        return std::nullopt;
    }
    const auto size = std::filesystem::file_size(output, error);
    if (error || size < 32 || size > 4 * 1024 * 1024) {
        failure = dxcPath + " wrote no bounded DXIL";
        return std::nullopt;
    }
    Bytes dxil(static_cast<std::size_t>(size));
    std::ifstream input(output, std::ios::binary);
    input.read(reinterpret_cast<char*>(dxil.data()), static_cast<std::streamsize>(dxil.size()));
    if (!input || std::memcmp(dxil.data(), "DXBC", 4) != 0) {
        failure = dxcPath + " wrote something other than a DXIL container";
        return std::nullopt;
    }
    // The container's digest stays zero when dxc ran without its validator.
    if (std::all_of(dxil.begin() + 4, dxil.begin() + 20, [](const std::uint8_t byte) { return byte == 0; })) {
        failure = dxcPath + " wrote unsigned DXIL, which Direct3D 12 refuses: it needs the DXIL validator "
                  "(dxil.dll, libdxil.so or libdxil.dylib) beside it";
        return std::nullopt;
    }
    return dxil;
}
#endif

}  // namespace

CompiledEffects CompileCustomEffects(const std::vector<ArchiveEntry>& entries,
                                     const branding::LayoutPlatform target) {
    CompiledEffects result;
    const ArchiveEntry* projectEntry = FindArchiveEntry(entries, "project.pxproject");
    if (!projectEntry) return result;
    const auto projectBytes = ReadArchiveEntry(*projectEntry);
    if (!projectBytes) {
        AddDiagnostic(result.diagnostics, "PXPKG1500",
                      "Project manifest is unavailable or over 16 MiB");
        return result;
    }
    const Json project = Json::parse(
        std::string(projectBytes->begin(), projectBytes->end()),
        nullptr, false);
    const auto effects = project.find("effects");
    if (effects == project.end()) return result;
    if (!effects->is_array() || effects->size() > 64) {
        AddDiagnostic(result.diagnostics, "PXPKG1500",
                      "Project effects must be a bounded array");
        return result;
    }
    if (!effects->empty() &&
        project.value("graphicsTier", std::string("basic")) != "gpu-effects") {
        AddDiagnostic(result.diagnostics, "PXPKG1501",
                      "Custom effects require graphicsTier gpu-effects");
        return result;
    }
    // Windows Players fall back to Direct3D 12, which needs DXIL. A Packager
    // without a linked DirectX Shader Compiler (macOS, arm64 Linux) runs an
    // external dxc for Windows distributions; PRISMATIX_DXC also replaces the
    // linked one.
#if PRISMATIX_OFFLINE_SHADER_COMPILER
    const bool windowsTarget = target == branding::LayoutPlatform::Windows;
    const std::optional<std::filesystem::path> externalDxc =
        effects->empty() ? std::nullopt : ExternalDxc(!PRISMATIX_PACKAGER_LINKED_DXC && windowsTarget);
    const bool compileDxil = PRISMATIX_PACKAGER_LINKED_DXC || (windowsTarget && externalDxc.has_value());
    if (!effects->empty() && windowsTarget && !compileDxil) {
        AddDiagnostic(result.diagnostics, "PXPKG1511",
                      "Custom effects for Windows need DXIL shaders, and this Packager has no DirectX Shader "
                      "Compiler: install dxc (the Vulkan SDK includes it) and name it in PRISMATIX_DXC or put "
                      "it on PATH, or pack the Windows distribution on Windows or x64 Linux");
        return result;
    }
#else
    (void)target;
#endif
    if (!effects->empty() && !ShaderCrossReady()) {
        AddDiagnostic(result.diagnostics, "PXPKG1502",
                      std::string("Offline shader compiler failed to initialize: ") +
                          SDL_GetError());
        return result;
    }

    std::set<std::string> ids;
    for (const Json& descriptor : *effects) {
        if (!descriptor.is_object() || descriptor.size() != 2 ||
            !descriptor.contains("id") || !descriptor["id"].is_string() ||
            !descriptor.contains("source") || !descriptor["source"].is_string()) {
            AddDiagnostic(result.diagnostics, "PXPKG1503",
                          "Custom effect descriptor is invalid");
            continue;
        }
        const std::string id = descriptor["id"].get<std::string>();
        const std::string manifestPath = descriptor["source"].get<std::string>();
        if (!IsRequestId(id) || !IsSafeUri(manifestPath) ||
            !manifestPath.ends_with(".pxeffect") || !ids.insert(id).second) {
            AddDiagnostic(result.diagnostics, "PXPKG1503",
                          "Custom effect identity/path is invalid or duplicated: " + id);
            continue;
        }
        const ArchiveEntry* manifestEntry = FindArchiveEntry(entries, manifestPath);
        const auto manifestBytes = manifestEntry
                                       ? ReadArchiveEntry(*manifestEntry)
                                       : std::optional<Bytes>{};
        const Json effect = manifestBytes
                                ? Json::parse(std::string(manifestBytes->begin(),
                                                         manifestBytes->end()),
                                              nullptr, false)
                                : Json(Json::value_t::discarded);
        const int schemaRevision =
            effect.is_object() ? effect.value("schemaRevision", 0) : 0;
        const std::string targetLayer =
            effect.is_object()
                ? effect.value("targetLayer", std::string{})
                : std::string{};
        if (!manifestEntry || effect.is_discarded() || !effect.is_object() ||
            effect.size() != 6 ||
            effect.value("format", std::string{}) != "PrismatiXEffect" ||
            schemaRevision != 1 ||
            effect.value("id", std::string{}) != id ||
            (targetLayer != "stage" && targetLayer != "node" &&
             targetLayer != "transition") ||
            !effect.contains("shader") || !effect["shader"].is_string() ||
            !effect.contains("uniforms") || !effect["uniforms"].is_array() ||
            effect["uniforms"].size() > 8) {
            AddDiagnostic(result.diagnostics, "PXPKG1504",
                          "Custom effect manifest is missing or invalid: " + manifestPath);
            continue;
        }
        const std::string shaderPath = effect["shader"].get<std::string>();
        const ArchiveEntry* shaderEntry = FindArchiveEntry(entries, shaderPath);
        const auto shaderBytes = shaderEntry
                                     ? ReadArchiveEntry(*shaderEntry, 1024 * 1024)
                                     : std::optional<Bytes>{};
        if (!IsSafeUri(shaderPath) || !shaderPath.ends_with(".hlsl") ||
            !shaderBytes || shaderBytes->empty()) {
            AddDiagnostic(result.diagnostics, "PXPKG1505",
                          "Custom effect HLSL is missing, unsafe, or over 1 MiB: " +
                              shaderPath);
            continue;
        }
        std::string hlsl(shaderBytes->begin(), shaderBytes->end());
        const std::uint32_t expectedSamplers =
            targetLayer == "transition" ? 2u : 1u;
        if (hlsl.find('\0') != std::string::npos ||
            hlsl.find("cbuffer PrismatiXEffectContext") == std::string::npos ||
            hlsl.find("register(b0, space3)") == std::string::npos ||
            hlsl.find("float4 parameters[8]") == std::string::npos ||
            hlsl.find("float4 viewport") == std::string::npos ||
            hlsl.find("register(t0, space2)") == std::string::npos ||
            hlsl.find("register(s0, space2)") == std::string::npos ||
            (expectedSamplers == 2u &&
             (hlsl.find("register(t1, space2)") == std::string::npos ||
              hlsl.find("register(s1, space2)") == std::string::npos))) {
            AddDiagnostic(result.diagnostics, "PXPKG1506",
                          "Custom effect must use the fixed PrismatiXEffectContext, texture, and sampler bindings: " +
                              shaderPath);
            continue;
        }

        detail::PackageCustomEffect compiled;
        compiled.id = id;
        compiled.schemaRevision = static_cast<std::uint32_t>(schemaRevision);
        compiled.targetLayer = targetLayer;
        std::set<std::string> uniformNames;
        std::set<std::uint32_t> uniformSlots;
        bool uniformsValid = true;
        for (const Json& value : effect["uniforms"]) {
            if (!value.is_object() || value.size() < 4 || value.size() > 6 ||
                !value.contains("name") || !value["name"].is_string() ||
                !value.contains("type") || !value["type"].is_string() ||
                !value.contains("slot") || !value["slot"].is_number_unsigned() ||
                !value.contains("default")) {
                uniformsValid = false;
                break;
            }
            detail::PackageEffectUniform uniform;
            uniform.name = value["name"].get<std::string>();
            uniform.type = value["type"].get<std::string>();
            uniform.slot = value["slot"].get<std::uint32_t>();
            const auto defaultValue = EffectDefault(value["default"], uniform.type);
            const double minimum = value.value("minimum", 0.0);
            const double maximum = value.value("maximum", 1.0);
            const double floatLimit =
                static_cast<double>((std::numeric_limits<float>::max)());
            const std::size_t components = uniform.type == "number" ? 1u
                                         : uniform.type == "vec2" ? 2u
                                         : uniform.type == "color" ? 4u : 0u;
            bool defaultInRange = defaultValue && components > 0;
            if (defaultInRange) {
                for (std::size_t component = 0; component < components;
                     ++component) {
                    const double number = (*defaultValue)[component];
                    defaultInRange = defaultInRange && number >= minimum &&
                                     number <= maximum;
                }
            }
            if (!IsRequestId(uniform.name) || uniform.slot > 7 || !defaultValue ||
                !std::isfinite(minimum) || !std::isfinite(maximum) ||
                std::abs(minimum) > floatLimit ||
                std::abs(maximum) > floatLimit || minimum > maximum ||
                !defaultInRange || !uniformNames.insert(uniform.name).second ||
                !uniformSlots.insert(uniform.slot).second) {
                uniformsValid = false;
                break;
            }
            uniform.defaultValue = *defaultValue;
            uniform.minimum = static_cast<float>(minimum);
            uniform.maximum = static_cast<float>(maximum);
            compiled.uniforms.push_back(std::move(uniform));
        }
        if (!uniformsValid) {
            AddDiagnostic(result.diagnostics, "PXPKG1507",
                          "Custom effect uniform schema is invalid: " + manifestPath);
            continue;
        }

#if PRISMATIX_OFFLINE_SHADER_COMPILER
        SDL_ShaderCross_HLSL_Info hlslInfo{};
        hlslInfo.source = hlsl.c_str();
        hlslInfo.entrypoint = "main";
        hlslInfo.shader_stage = SDL_SHADERCROSS_SHADERSTAGE_FRAGMENT;
        std::size_t spirvSize = 0;
        void* spirv = SDL_ShaderCross_CompileSPIRVFromHLSL(&hlslInfo, &spirvSize);
        if (!spirv || spirvSize == 0 || spirvSize > 4 * 1024 * 1024) {
            AddDiagnostic(result.diagnostics, "PXPKG1508",
                          "Custom effect did not compile to bounded SPIR-V: " +
                              shaderPath + " (" + SDL_GetError() + ")");
            if (spirv) SDL_free(spirv);
            continue;
        }
        SDL_ShaderCross_GraphicsShaderMetadata* metadata =
            SDL_ShaderCross_ReflectGraphicsSPIRV(
                static_cast<const Uint8*>(spirv), spirvSize, 0);
        if (!metadata ||
            metadata->resource_info.num_samplers != expectedSamplers ||
            metadata->resource_info.num_storage_textures != 0 ||
            metadata->resource_info.num_storage_buffers != 0 ||
            metadata->resource_info.num_uniform_buffers != 1 ||
            metadata->num_outputs != 1) {
            AddDiagnostic(result.diagnostics, "PXPKG1509",
                          "Custom effect reflection exceeds the fixed resource schema: " +
                              shaderPath);
            if (metadata) SDL_free(metadata);
            SDL_free(spirv);
            continue;
        }
        compiled.samplerCount = metadata->resource_info.num_samplers;
        compiled.uniformBufferCount = metadata->resource_info.num_uniform_buffers;
        SDL_free(metadata);

        SDL_ShaderCross_SPIRV_Info spirvInfo{};
        spirvInfo.bytecode = static_cast<const Uint8*>(spirv);
        spirvInfo.bytecode_size = spirvSize;
        spirvInfo.entrypoint = "main";
        spirvInfo.shader_stage = SDL_SHADERCROSS_SHADERSTAGE_FRAGMENT;
        void* msl = SDL_ShaderCross_TranspileMSLFromSPIRV(&spirvInfo);
        const std::size_t mslSize =
            msl ? std::strlen(static_cast<const char*>(msl)) + 1 : 0;
        if (!msl || mslSize <= 1 || mslSize > 4 * 1024 * 1024) {
            AddDiagnostic(result.diagnostics, "PXPKG1510",
                          "Custom effect did not compile to the release MSL format: " +
                              shaderPath + " (" + SDL_GetError() + ")");
            if (msl) SDL_free(msl);
            SDL_free(spirv);
            continue;
        }

        const auto appendArtifact = [&](const std::string& format,
                                        const std::string& extension,
                                        const void* bytes,
                                        const std::size_t size) {
            const std::string asset = "Shaders/" + id + "/fragment." + extension;
            Bytes data(static_cast<const std::uint8_t*>(bytes),
                       static_cast<const std::uint8_t*>(bytes) + size);
            const auto digest = Sha256Bytes(data.data(), data.size());
            compiled.artifacts.push_back(
                {format, asset, digest ? Hex(*digest) : std::string{}});
            result.artifacts.push_back(ArchiveEntry{
                .uri = asset, .data = std::move(data), .size = size});
        };
        appendArtifact("spirv", "spv", spirv, spirvSize);
        if (compileDxil && externalDxc) {
            std::string failure;
            const auto dxil = CompileDxilWithExternalDxc(*externalDxc, spirvInfo, failure);
            if (!dxil) {
                AddDiagnostic(result.diagnostics, "PXPKG1510",
                              "Custom effect did not compile to the release DXIL format: " + shaderPath + " (" +
                                  failure + ")");
                SDL_free(msl);
                SDL_free(spirv);
                continue;
            }
            appendArtifact("dxil", "dxil", dxil->data(), dxil->size());
        } else if (compileDxil) {
#if PRISMATIX_PACKAGER_LINKED_DXC
            // SPIR-V to HLSL here, then HLSL to DXIL without a second
            // round trip, which would drop the colour input again.
            std::size_t dxilSize = 0;
            std::string failure;
            void* dxil = nullptr;
            if (const auto ready = DxilReadyHlsl(spirvInfo, failure)) {
                SDL_ShaderCross_HLSL_Info dxilInfo{};
                dxilInfo.source = ready->c_str();
                dxilInfo.entrypoint = "main";
                dxilInfo.shader_stage = SDL_SHADERCROSS_SHADERSTAGE_FRAGMENT;
                dxilInfo.props = SDL_CreateProperties();
                SDL_SetBooleanProperty(dxilInfo.props, SDL_SHADERCROSS_PROP_HLSL_SKIP_SPIRV_ROUNDTRIP_BOOLEAN, true);
                dxil = SDL_ShaderCross_CompileDXILFromHLSL(&dxilInfo, &dxilSize);
                SDL_DestroyProperties(dxilInfo.props);
                if (!dxil) failure = SDL_GetError();
            }
            if (!dxil || dxilSize == 0 || dxilSize > 4 * 1024 * 1024) {
                AddDiagnostic(result.diagnostics, "PXPKG1510",
                              "Custom effect did not compile to the release DXIL format: " +
                                  shaderPath + " (" + failure + ")");
                if (dxil) SDL_free(dxil);
                SDL_free(msl);
                SDL_free(spirv);
                continue;
            }
            appendArtifact("dxil", "dxil", dxil, dxilSize);
            SDL_free(dxil);
#endif
        }
        appendArtifact("msl", "msl", msl, mslSize);
        SDL_free(msl);
        SDL_free(spirv);
#else
        // Not reached: ShaderCrossReady() fails first on these targets.
        continue;
#endif
        result.sourceAssets.insert(shaderPath);
        result.manifests.push_back(std::move(compiled));
    }
    std::ranges::sort(result.manifests, {}, &detail::PackageCustomEffect::id);
    std::ranges::sort(result.artifacts, {}, &ArchiveEntry::uri);
    return result;
}

}  // namespace px::sdk::packager
