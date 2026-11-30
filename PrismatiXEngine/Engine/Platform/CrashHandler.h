#pragma once

#include <filesystem>
#include <string_view>

namespace px::platform {

// Writes a crash report when the process dies of a fault, an abort or an
// uncaught C++ exception: `<directory>/crash-<UTC time>-<process id>.log`
// with the engine version, platform, what the process was doing and (where
// the platform has it) a backtrace; on Windows also a small minidump (stacks,
// threads and modules, no heap) with the same name and `.dmp` beside it.
// Call once, early, on the main thread. Everything a report needs is prepared
// here, so the handler itself only formats into fixed buffers and writes
// files.
//
// Windows, macOS and Linux only. Elsewhere it does nothing: the browser's
// console, Android's tombstones and iOS's crash logs already report crashes,
// and a handler there would get in their way.
void InstallCrashHandler(const std::filesystem::path& directory,
                         std::string_view application,
                         const std::filesystem::path& logFile = {});

// What the process is doing, named in a crash report. `activity` must have
// static storage duration (a string literal): only the pointer is kept.
void SetCrashActivity(const char* activity);

// A detail for the crash report (the Story file being played), copied into a
// fixed buffer; longer text is cut. Cheap to call every frame with the same
// text.
void SetCrashDetail(std::string_view detail);

}  // namespace px::platform
