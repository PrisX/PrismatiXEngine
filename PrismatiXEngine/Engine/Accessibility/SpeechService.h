#pragma once

#include <string>

namespace px::accessibility {

class SpeechService {
public:
    SpeechService();
    ~SpeechService();
    SpeechService(const SpeechService&) = delete;
    SpeechService& operator=(const SpeechService&) = delete;

    // On Windows the voice is created at the first Speak; until then this
    // is false.
    [[nodiscard]] bool Available() const { return m_voice != nullptr; }
    void Speak(const std::string& utf8Text, bool interrupt = true);
    void Stop();

private:
    void* m_voice = nullptr;
#if defined(_WIN32)
    bool m_comInitialized = false;
    bool m_voiceTried = false;
#endif
};

}  // namespace px::accessibility
