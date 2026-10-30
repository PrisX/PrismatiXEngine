// Which adapter the GPU tests draw on.
//
// CI runs the GPU-labelled tests on GitHub-hosted runners, which have no GPU:
// Linux draws with Mesa lavapipe (Vulkan on the CPU) under Xvfb, Windows with
// the Microsoft Basic Render Driver (Direct3D 12 on WARP), macOS on the VM's
// paravirtual Metal device (.github/actions/native-tests pins each). This
// creates the device the Player creates (GraphicsDevice, GPU effects tier, a
// hidden window) and the default 2D renderer, prints what was picked and
// writes it to $PRISMATIX_VISUAL_OUTPUT_DIR/gpu-adapter.json beside the
// visual matrix. With PRISMATIX_EXPECT_GPU_ADAPTER (a case-insensitive
// regular expression for the device name) and PRISMATIX_EXPECT_GPU_DRIVER
// (the SDL_GPU backend name) it fails when anything else was picked, so a
// runner that silently starts using another adapter, or none, is noticed
// before the pixel checks that depend on it.
#include "Engine/Graphics/GraphicsDevice.h"
#include "Engine/Support/Utf8Path.h"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <string>

namespace {

std::string Property(const SDL_PropertiesID properties, const char* name) {
    const char* value = SDL_GetStringProperty(properties, name, nullptr);
    return value ? value : "";
}

std::string Environment(const char* name) {
    const char* value = SDL_getenv(name);
    return value ? value : "";
}

}  // namespace

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "FAIL: SDL video: " << SDL_GetError() << '\n';
        return 1;
    }
    nlohmann::json report{{"videoDriver", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : ""},
                          {"requestedGpuDriver", Environment("SDL_GPU_DRIVER")},
                          {"vulkanDriverFiles", Environment("VK_DRIVER_FILES")}};
    int result = 0;
    SDL_Window* window = SDL_CreateWindow("PrismatiX GPU adapter probe", 320, 180, SDL_WINDOW_HIDDEN);
    if (!window) {
        std::cerr << "FAIL: probe window: " << SDL_GetError() << '\n';
        SDL_Quit();
        return 1;
    }
    {
        px::graphics::GraphicsDevice device;
        if (!device.Create(window, px::graphics::GraphicsTier::GpuEffects) || !device.GPU()) {
            std::cerr << "FAIL: no SDL_GPU device (D3D12, Metal or Vulkan): " << SDL_GetError() << '\n';
            result = 1;
        } else {
            const SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device.GPU());
            report["gpuDriver"] = device.Driver();
            report["deviceName"] = Property(properties, SDL_PROP_GPU_DEVICE_NAME_STRING);
            report["driverName"] = Property(properties, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING);
            report["driverVersion"] = Property(properties, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING);
            report["driverInfo"] = Property(properties, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING);
            report["shaderFormats"] = device.ShaderFormats();
            report["gpuRenderer"] = SDL_GetRendererName(device.Renderer()) ? SDL_GetRendererName(device.Renderer()) : "";
        }
    }
    // The renderer a basic-tier game (and AssetPreload) gets by default.
    if (SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr)) {
        report["defaultRenderer"] = SDL_GetRendererName(renderer) ? SDL_GetRendererName(renderer) : "";
        SDL_DestroyRenderer(renderer);
    } else {
        std::cerr << "FAIL: no default SDL renderer: " << SDL_GetError() << '\n';
        result = 1;
    }
    SDL_DestroyWindow(window);
    SDL_Quit();

    std::cout << "GPU adapter: " << report.dump() << '\n';
    if (const std::string output = Environment("PRISMATIX_VISUAL_OUTPUT_DIR"); !output.empty()) {
        std::error_code error;
        const std::filesystem::path directory = px::PathFromUtf8(output);
        std::filesystem::create_directories(directory, error);
        std::ofstream(directory / "gpu-adapter.json") << report.dump(2) << '\n';
    }

    if (const std::string expected = Environment("PRISMATIX_EXPECT_GPU_DRIVER"); !expected.empty()) {
        if (report.value("gpuDriver", std::string{}) != expected) {
            std::cerr << "FAIL: SDL_GPU backend is '" << report.value("gpuDriver", std::string{})
                      << "', expected '" << expected << "'\n";
            result = 1;
        }
    }
    if (const std::string expected = Environment("PRISMATIX_EXPECT_GPU_ADAPTER"); !expected.empty()) {
        const std::string name = report.value("deviceName", std::string{});
        if (!std::regex_search(name, std::regex(expected, std::regex::icase))) {
            std::cerr << "FAIL: GPU adapter is '" << name << "', expected one matching '" << expected
                      << "'. The GPU tests' pixel tolerances are set for the runner's software "
                         "adapter; update .github/actions/native-tests if the runner changed.\n";
            result = 1;
        }
    }
    if (result == 0) std::cout << "PASS: GPU adapter probe\n";
    return result;
}
