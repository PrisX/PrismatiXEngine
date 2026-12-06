#include "Engine/Preview/PreviewProtocol.h"
#include "Engine/SDK/ContractBinary.h"
#include "Engine/SDK/ContractVersions.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace {

void Check(const bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    std::exit(1);
}

}  // namespace

int main() {
    Check(px::preview::kSchemaRevision == px::sdk::kPreviewSchemaRevision &&
              px::preview::kProtocolVersion ==
                  px::sdk::kPreviewProtocolVersion,
          "Preview protocol constants must use the authoritative revisions");

    std::ifstream runtimeStream(PRISMATIX_RUNTIME_MANIFEST_PATH,
                                std::ios::binary);
    Check(runtimeStream.good(), "configured Runtime manifest must exist");
    const auto runtimeManifest =
        nlohmann::json::parse(runtimeStream, nullptr, false);
    Check(!runtimeManifest.is_discarded() &&
              runtimeManifest.at("format") == "PrismatiXRuntimeManifest" &&
              runtimeManifest.at("schemaRevision") == 1 &&
              runtimeManifest.at("version") == std::string(px::sdk::kEngineVersion) &&
              runtimeManifest.at("contentFormat") == px::sdk::binary::kFormatRevision,
          "Runtime bundle must publish its versioned discovery contract");
    Check(runtimeManifest.at("binDir") == "../../bin" &&
              runtimeManifest.at("tools").at("previewHost") ==
                  "PrismatiXPreviewHost" PRISMATIX_EXECUTABLE_SUFFIX &&
              runtimeManifest.at("tools").at("packager") ==
                  "PrismatiXPackager" PRISMATIX_EXECUTABLE_SUFFIX &&
              runtimeManifest.at("tools").at("player") ==
                  "PrismatiXPlayer" PRISMATIX_EXECUTABLE_SUFFIX,
          "Runtime bundle must identify every author-facing native tool");
    return 0;
}
