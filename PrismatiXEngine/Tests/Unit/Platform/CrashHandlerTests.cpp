#include "Engine/Platform/CrashHandler.h"
#include "Engine/Support/Utf8Path.h"
#include "Tests/TestSupport/TestHarness.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define PX_TEST_CRASH_REPORTS 1
#else
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if (defined(__linux__) && !defined(__ANDROID__)) || (defined(__APPLE__) && !TARGET_OS_IPHONE)
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
// The environment the crashing child starts with (unistd.h declares it on
// glibc only).
extern char** environ;
#define PX_TEST_CRASH_REPORTS 1
#endif
#endif

namespace {

#if defined(PX_TEST_CRASH_REPORTS)
// Runs this test program again as `<program> CrashHandler --crash <directory>`
// and waits for it; true when it ended abnormally.
bool RunCrashingChild(const char* program, const std::filesystem::path& directory) {
#if defined(_WIN32)
    (void)program;
    wchar_t self[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, self, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    std::wstring command = L"\"" + std::wstring(self) + L"\" CrashHandler --crash \"" +
                           directory.wstring() + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // No Windows Error Reporting dialog for the expected crash.
    const UINT previousMode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    const BOOL started = CreateProcessW(self, buffer.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                        nullptr, &startup, &process);
    SetErrorMode(previousMode);
    if (!started) return false;
    const bool finished = WaitForSingleObject(process.hProcess, 60'000) == WAIT_OBJECT_0;
    DWORD exitCode = 0;
    GetExitCodeProcess(process.hProcess, &exitCode);
    if (!finished) TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return finished && exitCode != 0;
#else
    const std::string directoryText = directory.string();
    // Under AddressSanitizer the crash handler hands the signal on to the
    // sanitizer's own handler, which ends the process with an exit code
    // instead of the signal. The child leaves SIGSEGV to the crash handler
    // and the default action, as in a shipped Player. Built before fork():
    // the child only calls async-signal-safe functions.
    std::vector<std::string> environment;
    std::string sanitizerOptions = "handle_segv=0";
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string_view text(*entry);
        if (text.starts_with("ASAN_OPTIONS="))
            sanitizerOptions = std::string(text.substr(13)) + ":handle_segv=0";
        else
            environment.emplace_back(text);
    }
    environment.push_back("ASAN_OPTIONS=" + sanitizerOptions);
    std::vector<char*> envp;
    for (auto& entry : environment) envp.push_back(entry.data());
    envp.push_back(nullptr);
    const pid_t child = fork();
    if (child < 0) return false;
    if (child == 0) {
        // The expected crash leaves no core file behind.
        rlimit noCore{0, 0};
        setrlimit(RLIMIT_CORE, &noCore);
        const char* arguments[] = {program, "CrashHandler", "--crash", directoryText.c_str(), nullptr};
        execve(program, const_cast<char* const*>(arguments), envp.data());
        _exit(127);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child) return false;
    return WIFSIGNALED(status);
#endif
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
}
#endif

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--crash") {
        px::platform::InstallCrashHandler(px::PathFromUtf8(argv[2]), "CrashHandlerTests");
        px::platform::SetCrashActivity("crashing on purpose");
        px::platform::SetCrashDetail("Story/crash.pxstory");
        volatile int* nowhere = nullptr;
        *nowhere = 1;
        return 0;
    }

    px::test::Suite suite("CrashHandler");
#if defined(PX_TEST_CRASH_REPORTS)
    suite.Run("CrashLeavesAReport", [&] {
        px::test::TempDirectory temp("crash-handler");
        const auto reports = temp.path / "logs";
        suite.Require(RunCrashingChild(argv[0], reports), "the child process crashes");
        std::vector<std::filesystem::path> logs;
        std::vector<std::filesystem::path> dumps;
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(reports, error)) {
            const auto name = entry.path().filename().string();
            if (!name.starts_with("crash-")) continue;
            if (entry.path().extension() == ".log") logs.push_back(entry.path());
            if (entry.path().extension() == ".dmp") dumps.push_back(entry.path());
        }
        suite.Require(logs.size() == 1, "one crash report is written");
        const std::string report = ReadText(logs.front());
        suite.Expect(report.find("application: CrashHandlerTests") != std::string::npos &&
                         report.find("engine: ") != std::string::npos &&
                         report.find("activity: crashing on purpose") != std::string::npos &&
                         report.find("detail: Story/crash.pxstory") != std::string::npos,
                     "the report names the program, engine and what it was doing", report);
#if defined(_WIN32)
        suite.Expect(report.find("access violation") != std::string::npos,
                     "the report names the exception", report);
        suite.Expect(dumps.size() == 1 && std::filesystem::file_size(dumps.front()) > 0,
                     "a minidump is written beside it");
#else
        suite.Expect(report.find("SIGSEGV") != std::string::npos, "the report names the signal", report);
#endif
    });
#endif
    return suite.Finish();
}
