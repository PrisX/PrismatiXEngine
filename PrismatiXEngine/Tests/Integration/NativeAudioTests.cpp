// A native library hands sound to an engine bus (ABI 1.2 play_audio): the
// test library's "test.speak" gives PCM to the voice bus; the script host
// plays it on the next frame. Without the "audio" capability, or on a bus
// that does not exist, play_audio refuses it. Skipped where the Player loads
// no native libraries.
#include "Engine/Audio/AudioEngine.h"
#include "Engine/IO/Crypto.h"
#include "Engine/IO/OverlaySignature.h"
#include "Engine/IO/VFS.h"
#include "Engine/Native/NativePluginHost.h"
#include "Engine/Native/PxPluginAbi.h"
#include "Engine/Script/ScriptHost.h"
#include "Engine/VN/Runtime/VariableStore.h"
#include "Tests/TestSupport/TestHarness.h"

#include <fstream>
#include <iterator>
#include <string>

namespace {

std::string Text(const px::vn::VariableStore& variables, const std::string& name) {
    const auto* value = variables.GetValue(name);
    if (!value) return "<unset>";
    if (const auto* integer = value->TryGet<std::int64_t>()) return std::to_string(*integer);
    if (const auto* number = value->TryGet<double>()) return std::to_string(static_cast<int>(*number));
    if (const auto* text = value->TryGet<std::string>()) return *text;
    return "<value>";
}

}  // namespace

int main() {
    px::test::Suite suite("NativeAudio");

    suite.Run("PCM becomes a WAV file", [&] {
        const std::uint8_t pcm[] = {1, 0, 2, 0, 3, 0, 4, 0};
        const auto wav = px::native::PcmWav(pcm, sizeof pcm, 2, 22050);
        const auto read = [&wav](const std::size_t at, const int bytes) {
            std::uint32_t value = 0;
            for (int index = 0; index < bytes; ++index) value |= std::uint32_t{wav[at + index]} << (8 * index);
            return value;
        };
        suite.Expect(wav.size() == 44 + sizeof pcm && std::string(wav.begin(), wav.begin() + 4) == "RIFF" &&
                         std::string(wav.begin() + 8, wav.begin() + 16) == "WAVEfmt " && read(20, 2) == 1 &&
                         read(22, 2) == 2 && read(24, 4) == 22050 && read(28, 4) == 22050 * 4 && read(32, 2) == 4 &&
                         read(34, 2) == 16 && std::string(wav.begin() + 36, wav.begin() + 40) == "data" &&
                         read(40, 4) == sizeof pcm && wav[44] == 1,
                     "a 16-bit PCM header, then the samples", std::to_string(wav.size()));
    });

    const auto platform = std::string(px::native::CurrentPlatform());
    if (platform.empty()) return suite.Finish();

    px::test::TempDirectory temp("native-audio");
    const auto extensions = temp.path / "Content" / "Extensions";
    std::filesystem::create_directories(extensions);
    const std::filesystem::path library(PRISMATIX_TEST_NATIVE_PLUGIN);
    const auto name = library.filename().string();
    const auto plugins = temp.path / "Plugins" / "speaker";
    std::filesystem::create_directories(plugins);
    std::filesystem::copy_file(library, plugins / name);
    std::ifstream stream(plugins / name, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    const auto key = px::io::GenerateOverlaySigningKeyPair();
    suite.Require(key.has_value(), "a P-256 key");
    px::native::NativeLibrarySpec spec;
    spec.extensionId = "speaker";
    spec.version = "1.0.0";
    spec.platform = platform;
    spec.abi = 1;
    spec.services = {"test.echo", "test.explain", "test.fail", "test.speak", "test.where"};
    spec.files = {{"native/" + platform + "/" + name, px::crypto::Sha256Hex(bytes)}};
    const auto signature = px::io::SignEcdsaP256(px::native::SignatureMessage(spec), key->privateKeyHex);
    suite.Require(signature.has_value(), "the library is signed");
    const auto manifest = [&](const std::string& id, const std::string& capabilities) {
        return R"({"format":"PrismatiXExtension","schemaRevision":1,"language":"javascript","id":")" + id +
               R"(","version":"1.0.0","requiredEngineVersion":"^0.1.0","entry":")" + id +
               R"(.js","capabilities":[)" + capabilities +
               R"(],"safety":{"previewSafe":true,"deterministic":true,"seekSafe":true,"rollbackSafe":true},)"
               R"("native":{"abi":1,"services":["test.echo","test.explain","test.fail","test.speak","test.where"],)"
               R"("publicKey":")" + key->publicKeyHex + R"(","libraries":{")" + platform + R"(":{"path":")" +
               spec.files[0].path + R"(","sha256":")" + spec.files[0].sha256 + R"(","signature":")" + *signature +
               R"("}}},"commands":[],"actions":[]})";
    };
    const std::string script = R"js(
        const speak = (bad) => EngineNative.Request("test.speak", new Uint8Array([bad ? 1 : 0]))[0];
        Engine.SetVariable("speak.voice", speak(false), "session");
        Engine.SetVariable("speak.badBus", speak(true), "session");
    )js";
    std::ofstream(extensions / "speaker.js") << script;
    std::ofstream(extensions / "speaker.pxextension") << manifest("speaker", R"("runtime","native","audio")");
    px::io::VFS vfs;
    vfs.MountDirectory(temp.path.string());

    suite.Run("with the audio capability the sound plays on the voice bus from the next frame", [&] {
        px::audio::AudioEngine audio(vfs);
        px::vn::VariableStore variables;
        px::script::ScriptServices services;
        services.vfs = &vfs;
        services.audio = &audio;
        services.variables = &variables;
        services.nativePluginDirectories = {(temp.path / "Plugins").string()};
        px::script::ScriptHost host(services);
        suite.Require(host.LoadExtensionManifest("Content/Extensions/speaker.pxextension"), "the extension loads");
        suite.Expect(Text(variables, "speak.voice") == std::to_string(PX_OK), "play_audio takes it",
                     Text(variables, "speak.voice"));
        suite.Expect(Text(variables, "speak.badBus") == std::to_string(PX_ERROR_INVALID_ARGUMENT),
                     "a bus that does not exist is refused", Text(variables, "speak.badBus"));
        const px::audio::AudioEngine::AudioHandle first{1};
        suite.Expect(audio.Status(first) == px::audio::AudioEngine::PlaybackStatus::Invalid,
                     "nothing plays before the frame", "");
        host.Update(0.016f);
        suite.Expect(audio.Status(first) != px::audio::AudioEngine::PlaybackStatus::Invalid,
                     "the next frame plays it", "");
    });

    suite.Run("without the audio capability play_audio refuses", [&] {
        std::filesystem::rename(extensions / "speaker.pxextension", extensions / "speaker.with-audio");
        std::ofstream(extensions / "speaker.pxextension") << manifest("speaker", R"("runtime","native")");
        px::audio::AudioEngine audio(vfs);
        px::vn::VariableStore variables;
        px::script::ScriptServices services;
        services.vfs = &vfs;
        services.audio = &audio;
        services.variables = &variables;
        services.nativePluginDirectories = {(temp.path / "Plugins").string()};
        px::script::ScriptHost host(services);
        suite.Require(host.LoadExtensionManifest("Content/Extensions/speaker.pxextension"), "the extension loads");
        suite.Expect(Text(variables, "speak.voice") == std::to_string(PX_ERROR_NOT_DECLARED), "not declared",
                     Text(variables, "speak.voice"));
        host.Update(0.016f);
        suite.Expect(audio.Status({1}) == px::audio::AudioEngine::PlaybackStatus::Invalid, "and nothing plays", "");
    });

    suite.Run("the Preview loads no native library, even a signed one, and says so", [&] {
        std::ofstream(extensions / "speaker.js", std::ios::trunc) << R"js(
            Engine.SetVariable("preview.has", String(EngineNative.Has("test.speak")), "session");
            try { EngineNative.Request("test.speak", new Uint8Array(1)); Engine.SetVariable("preview.request", "ok", "session"); }
            catch (error) { Engine.SetVariable("preview.request", error.code + " " + error.message, "session"); }
        )js";
        px::audio::AudioEngine audio(vfs);
        px::vn::VariableStore variables;
        px::script::ScriptServices services;
        services.vfs = &vfs;
        services.audio = &audio;
        services.variables = &variables;
        services.nativePluginDirectories = {(temp.path / "Plugins").string()};
        services.loadNativeLibraries = false;
        px::script::ScriptHost host(services);
        suite.Require(host.LoadExtensionManifest("Content/Extensions/speaker.pxextension"), "the script loads");
        const auto request = Text(variables, "preview.request");
        suite.Expect(Text(variables, "preview.has") == "false" && request.starts_with("PXJS7901 ") &&
                         request.find("the Preview does not load native libraries") != std::string::npos,
                     "the service is missing and a request throws PXJS7901 naming the Preview", request);
    });
    return suite.Finish();
}
