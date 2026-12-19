#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace px::script {

// The origin of a ctx.net.fetch URL or of a manifest's net.origins entry:
// "https://Api.Example.com:443/v1?q" is "https://api.example.com". Nothing
// for another scheme, http:// beyond localhost and 127.0.0.1 (for testing
// against a local server), user info, or a bad host or port.
inline std::optional<std::string> NetOrigin(std::string_view url) {
    std::string scheme;
    if (url.starts_with("https://")) scheme = "https";
    else if (url.starts_with("http://")) scheme = "http";
    else return std::nullopt;
    url.remove_prefix(scheme.size() + 3);
    const std::string_view authority = url.substr(0, url.find_first_of("/?#"));
    if (authority.empty() || authority.find('@') != std::string_view::npos) return std::nullopt;
    std::string_view host = authority;
    std::string_view port;
    if (const auto colon = authority.rfind(':'); colon != std::string_view::npos) {
        host = authority.substr(0, colon);
        port = authority.substr(colon + 1);
    }
    if (host.empty() || host.size() > 253 || host.front() == '.' || host.front() == '-' || host.back() == '.')
        return std::nullopt;
    std::string lowered;
    for (char character : host) {
        if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
        if (!((character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
              character == '-' || character == '.'))
            return std::nullopt;
        lowered.push_back(character);
    }
    if (authority.find(':') != std::string_view::npos) {
        if (port.empty() || port.size() > 5) return std::nullopt;
        int number = 0;
        for (const char digit : port) {
            if (digit < '0' || digit > '9') return std::nullopt;
            number = number * 10 + (digit - '0');
        }
        if (number < 1 || number > 65535) return std::nullopt;
        if ((scheme == "https" && number == 443) || (scheme == "http" && number == 80)) port = {};
    }
    if (scheme == "http" && lowered != "localhost" && lowered != "127.0.0.1") return std::nullopt;
    return scheme + "://" + lowered + (port.empty() ? std::string{} : ":" + std::string(port));
}

}  // namespace px::script
