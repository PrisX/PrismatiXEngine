#include "Engine/Platform/CrashHandler.h"

#include "Engine/Platform/PlatformInfo.h"
#include "Engine/SDK/ContractVersions.h"
#include "Engine/Support/Utf8Path.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <string>
#include <system_error>

#if defined(_WIN32)
#define PX_CRASH_HANDLER_WINDOWS 1
#elif !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && \
    (defined(__linux__) || (defined(__APPLE__) && !TARGET_OS_IPHONE))
#define PX_CRASH_HANDLER_POSIX 1
#endif

#if defined(PX_CRASH_HANDLER_WINDOWS)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#elif defined(PX_CRASH_HANDLER_POSIX)
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define PX_CRASH_HANDLER_BACKTRACE 1
#endif
#endif

namespace px::platform {

namespace {

constexpr std::size_t kDetailSize = 256;

std::atomic<const char*> g_activity{"starting"};
std::array<std::atomic<char>, kDetailSize> g_detail{};

#if defined(PX_CRASH_HANDLER_WINDOWS) || defined(PX_CRASH_HANDLER_POSIX)

// Appends to a fixed buffer without allocating: the crash path must not touch
// the heap, whose lock the crashing thread may hold.
class FixedText {
public:
    FixedText(char* data, const std::size_t capacity) : m_data(data), m_capacity(capacity) {
        if (m_capacity > 0) m_data[0] = '\0';
    }

    void Append(const char* text) {
        if (!text) return;
        while (*text && m_size + 1 < m_capacity) m_data[m_size++] = *text++;
        m_data[m_size] = '\0';
    }

    void Append(const std::string_view text) {
        for (const char character : text) {
            if (m_size + 1 >= m_capacity) break;
            m_data[m_size++] = character;
        }
        m_data[m_size] = '\0';
    }

    void Number(std::uint64_t value, const unsigned base = 10, const int minimumDigits = 1) {
        char digits[24];
        int count = 0;
        do {
            const auto digit = static_cast<unsigned>(value % base);
            digits[count++] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10);
            value /= base;
        } while (value != 0 && count < 24);
        while (count < minimumDigits && count < 24) digits[count++] = '0';
        while (count > 0 && m_size + 1 < m_capacity) m_data[m_size++] = digits[--count];
        m_data[m_size] = '\0';
    }

    void Hex(const std::uint64_t value) {
        Append("0x");
        Number(value, 16);
    }

    [[nodiscard]] const char* Data() const { return m_data; }
    [[nodiscard]] std::size_t Size() const { return m_size; }

private:
    char* m_data;
    std::size_t m_capacity;
    std::size_t m_size = 0;
};

// Calendar date of a Unix time, in UTC, by arithmetic alone (gmtime is not
// safe in a signal handler).
void AppendUtc(FixedText& text, const std::int64_t seconds, const bool compact) {
    const std::int64_t days = seconds >= 0 ? seconds / 86400 : (seconds - 86399) / 86400;
    const std::int64_t secondOfDay = seconds - days * 86400;
    const std::int64_t shifted = days + 719468;
    const std::int64_t era = (shifted >= 0 ? shifted : shifted - 146096) / 146097;
    const std::int64_t dayOfEra = shifted - era * 146097;
    const std::int64_t yearOfEra =
        (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const std::int64_t dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const std::int64_t monthIndex = (5 * dayOfYear + 2) / 153;
    const std::int64_t day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
    const std::int64_t month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
    const std::int64_t year = yearOfEra + era * 400 + (month <= 2 ? 1 : 0);
    const auto put = [&text](const std::int64_t value, const int digits) {
        text.Number(static_cast<std::uint64_t>(value < 0 ? 0 : value), 10, digits);
    };
    put(year, 4);
    if (!compact) text.Append("-");
    put(month, 2);
    if (!compact) text.Append("-");
    put(day, 2);
    text.Append(compact ? "-" : " ");
    put(secondOfDay / 3600, 2);
    if (!compact) text.Append(":");
    put(secondOfDay / 60 % 60, 2);
    if (!compact) text.Append(":");
    put(secondOfDay % 60, 2);
    if (!compact) text.Append(" UTC");
}

char g_header[4096];
std::size_t g_headerSize = 0;
// Why std::terminate ran, filled in outside any signal context.
char g_terminateReason[1024];
std::atomic<bool> g_hasTerminateReason{false};
std::atomic<bool> g_handling{false};

void AppendContext(FixedText& text) {
    text.Append("activity: ");
    text.Append(g_activity.load(std::memory_order_relaxed));
    text.Append("\n");
    char detail[kDetailSize];
    std::size_t length = 0;
    while (length + 1 < kDetailSize) {
        const char character = g_detail[length].load(std::memory_order_relaxed);
        if (character == '\0') break;
        detail[length++] = character;
    }
    if (length > 0) {
        text.Append("detail: ");
        text.Append(std::string_view(detail, length));
        text.Append("\n");
    }
    if (g_hasTerminateReason.load(std::memory_order_acquire)) {
        text.Append("terminate: ");
        text.Append(g_terminateReason);
        text.Append("\n");
    }
}

void PrepareHeader(const std::string_view application, const std::filesystem::path& logFile,
                   const std::uint64_t processId) {
    FixedText header(g_header, sizeof(g_header));
    header.Append("PrismatiX crash report\napplication: ");
    header.Append(application);
    header.Append("\nengine: ");
    header.Append(::px::sdk::kEngineVersion);
    header.Append("\nplatform: ");
    header.Append(CurrentPlatform().os);
#if defined(_M_ARM64) || defined(__aarch64__)
    header.Append(" arm64");
#elif defined(_M_X64) || defined(__x86_64__)
    header.Append(" x64");
#elif defined(_M_IX86) || defined(__i386__)
    header.Append(" x86");
#endif
    header.Append("\nprocess: ");
    header.Number(processId);
    header.Append("\nstarted: ");
    AppendUtc(header, static_cast<std::int64_t>(std::time(nullptr)), false);
    header.Append("\n");
    if (!logFile.empty()) {
        header.Append("log: ");
        header.Append(PathToUtf8(logFile));
        header.Append("\n");
    }
    g_headerSize = header.Size();
}

void CopyTerminateReason(const char* prefix, const char* message) {
    if (g_hasTerminateReason.load(std::memory_order_relaxed)) return;
    FixedText reason(g_terminateReason, sizeof(g_terminateReason));
    reason.Append(prefix);
    reason.Append(message);
    g_hasTerminateReason.store(true, std::memory_order_release);
}

// Names the uncaught exception, then ends the process the usual way; abort()
// raises SIGABRT, whose handler writes the report.
[[noreturn]] void OnTerminate() {
    if (const auto current = std::current_exception()) {
        try {
            std::rethrow_exception(current);
        } catch (const std::exception& error) {
            CopyTerminateReason("uncaught exception: ", error.what());
        } catch (...) {
            CopyTerminateReason("uncaught exception of a type not derived from std::exception", "");
        }
    } else {
        CopyTerminateReason("std::terminate was called without an exception", "");
    }
    std::abort();
}

#endif

#if defined(PX_CRASH_HANDLER_WINDOWS)

using MiniDumpWriteDumpFunction = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                                PMINIDUMP_EXCEPTION_INFORMATION,
                                                PMINIDUMP_USER_STREAM_INFORMATION,
                                                PMINIDUMP_CALLBACK_INFORMATION);

wchar_t g_directory[2048];
MiniDumpWriteDumpFunction g_writeDump = nullptr;
HANDLE g_requested = nullptr;
HANDLE g_done = nullptr;
EXCEPTION_POINTERS* g_pointers = nullptr;
DWORD g_crashedThread = 0;
const char* g_reason = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_previousFilter = nullptr;
std::atomic<EXCEPTION_POINTERS*> g_unhandled{nullptr};

void AppendWide(wchar_t* buffer, const std::size_t capacity, std::size_t& size, const wchar_t* text) {
    while (*text && size + 1 < capacity) buffer[size++] = *text++;
    buffer[size] = L'\0';
}

const char* ExceptionName(const DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "access violation";
        case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer division by zero";
        case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
        case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
        case EXCEPTION_BREAKPOINT: return "breakpoint";
        case 0xE06D7363: return "uncaught C++ exception";
        default: return "unhandled exception";
    }
}

void AppendModuleOf(FixedText& text, const void* address) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(address), &module) ||
        !module)
        return;
    wchar_t wide[MAX_PATH];
    const DWORD length = GetModuleFileNameW(module, wide, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return;
    const wchar_t* name = wide;
    for (DWORD index = 0; index < length; ++index)
        if (wide[index] == L'\\' || wide[index] == L'/') name = wide + index + 1;
    char utf8[MAX_PATH * 3];
    const int written = WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8), nullptr, nullptr);
    if (written <= 0) return;
    text.Append(" in ");
    text.Append(utf8);
    text.Append("+");
    text.Hex(reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module));
}

// Creates the report `<directory><name>.log` exclusively, naming it after the
// time and process, so a second crash in the same second never overwrites the
// first. `name` receives the chosen name without its extension.
HANDLE CreateReportLog(const SYSTEMTIME& now, char* name, const std::size_t nameSize) {
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        FixedText nameText(name, nameSize);
        nameText.Append("crash-");
        nameText.Number(now.wYear, 10, 4);
        nameText.Number(now.wMonth, 10, 2);
        nameText.Number(now.wDay, 10, 2);
        nameText.Append("-");
        nameText.Number(now.wHour, 10, 2);
        nameText.Number(now.wMinute, 10, 2);
        nameText.Number(now.wSecond, 10, 2);
        nameText.Append("-");
        nameText.Number(GetCurrentProcessId());
        if (attempt > 0) {
            nameText.Append("-");
            nameText.Number(attempt);
        }
        wchar_t path[2300];
        std::size_t size = 0;
        AppendWide(path, std::size(path), size, g_directory);
        for (const char* character = name; *character && size + 5 < std::size(path); ++character)
            path[size++] = static_cast<wchar_t>(*character);
        path[size] = L'\0';
        AppendWide(path, std::size(path), size, L".log");
        const HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) return file;
    }
    return INVALID_HANDLE_VALUE;
}

void WriteLogText(const HANDLE file, const FixedText& text) {
    DWORD written = 0;
    WriteFile(file, text.Data(), static_cast<DWORD>(text.Size()), &written, nullptr);
    FlushFileBuffers(file);
}

// The log comes first: it needs nothing but the file system, while the
// minidump depends on dbghelp, which can fail or hang in a damaged process.
void WriteReport() {
    SYSTEMTIME now{};
    GetSystemTime(&now);
    char name[96];
    const HANDLE log = CreateReportLog(now, name, sizeof(name));

    static char buffer[8192];
    FixedText text(buffer, sizeof(buffer));
    text.Append(std::string_view(g_header, g_headerSize));
    text.Append("time: ");
    text.Number(now.wYear, 10, 4);
    text.Append("-");
    text.Number(now.wMonth, 10, 2);
    text.Append("-");
    text.Number(now.wDay, 10, 2);
    text.Append(" ");
    text.Number(now.wHour, 10, 2);
    text.Append(":");
    text.Number(now.wMinute, 10, 2);
    text.Append(":");
    text.Number(now.wSecond, 10, 2);
    text.Append(" UTC\n");
    if (g_pointers && g_pointers->ExceptionRecord) {
        const EXCEPTION_RECORD& record = *g_pointers->ExceptionRecord;
        text.Append("exception: ");
        text.Hex(record.ExceptionCode);
        text.Append(" (");
        text.Append(ExceptionName(record.ExceptionCode));
        text.Append(")\naddress: ");
        text.Hex(reinterpret_cast<std::uintptr_t>(record.ExceptionAddress));
        AppendModuleOf(text, record.ExceptionAddress);
        text.Append("\n");
        if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
            text.Append(record.ExceptionInformation[0] == 0   ? "reading "
                        : record.ExceptionInformation[0] == 8 ? "executing "
                                                              : "writing ");
            text.Hex(record.ExceptionInformation[1]);
            text.Append("\n");
        }
    } else if (g_reason) {
        text.Append("exception: ");
        text.Append(g_reason);
        text.Append("\n");
    }
    text.Append("thread: ");
    text.Number(g_crashedThread);
    text.Append("\n");
    AppendContext(text);
    if (log == INVALID_HANDLE_VALUE) return;
    const bool dumpWanted = g_writeDump != nullptr;
    text.Append("minidump: ");
    if (dumpWanted) {
        text.Append(name);
        text.Append(".dmp\n");
    } else {
        text.Append("unavailable (no dbghelp)\n");
    }
    WriteLogText(log, text);
    if (!dumpWanted) {
        CloseHandle(log);
        return;
    }

    wchar_t dumpPath[2300];
    std::size_t dumpSize = 0;
    AppendWide(dumpPath, std::size(dumpPath), dumpSize, g_directory);
    for (const char* character = name; *character && dumpSize + 5 < std::size(dumpPath); ++character)
        dumpPath[dumpSize++] = static_cast<wchar_t>(*character);
    dumpPath[dumpSize] = L'\0';
    AppendWide(dumpPath, std::size(dumpPath), dumpSize, L".dmp");
    bool dumped = false;
    const HANDLE file = CreateFileW(dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION exception{};
        exception.ThreadId = g_crashedThread;
        exception.ExceptionPointers = g_pointers;
        exception.ClientPointers = FALSE;
        // Stacks, threads and modules only: no heap, which holds the game's
        // decrypted saves and settings.
        const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
        dumped = g_writeDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                             g_pointers ? &exception : nullptr, nullptr, nullptr) != FALSE;
        FlushFileBuffers(file);
        CloseHandle(file);
        if (!dumped) DeleteFileW(dumpPath);
    }
    if (!dumped) {
        static char failure[64];
        FixedText failureText(failure, sizeof(failure));
        failureText.Append("minidump failed: not written\n");
        WriteLogText(log, failureText);
    }
    CloseHandle(log);
}

// The report is written on a thread prepared at install time: the crashed
// thread may have no stack left (a stack overflow) or hold a lock the dump
// writer needs.
DWORD WINAPI ReportThread(void*) {
    WaitForSingleObject(g_requested, INFINITE);
    WriteReport();
    SetEvent(g_done);
    return 0;
}

void RequestReport(EXCEPTION_POINTERS* pointers, const char* reason) {
    if (g_handling.exchange(true)) return;
    g_pointers = pointers;
    g_crashedThread = GetCurrentThreadId();
    g_reason = reason;
    if (g_requested && g_done && SetEvent(g_requested))
        WaitForSingleObject(g_done, 10'000);
    else
        WriteReport();
}

LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* pointers) {
    g_unhandled.store(pointers);
    // The C runtime's filter sends an uncaught C++ exception on to
    // std::terminate, which names it and aborts; the report is written then
    // (OnAbort), still with this exception's context.
    constexpr DWORD kCppException = 0xE06D7363;
    if (pointers && pointers->ExceptionRecord &&
        pointers->ExceptionRecord->ExceptionCode == kCppException && g_previousFilter) {
        const LONG result = g_previousFilter(pointers);
        RequestReport(pointers, nullptr);
        return result;
    }
    RequestReport(pointers, nullptr);
    return g_previousFilter ? g_previousFilter(pointers) : EXCEPTION_CONTINUE_SEARCH;
}

void __cdecl OnAbort(int) {
    RequestReport(g_unhandled.load(), "abort() was called");
}

void Install(const std::filesystem::path& directory, const std::string_view application,
             const std::filesystem::path& logFile) {
    const std::wstring wide = directory.wstring();
    if (wide.size() + 2 >= std::size(g_directory)) return;
    std::size_t size = 0;
    AppendWide(g_directory, std::size(g_directory), size, wide.c_str());
    if (size > 0 && g_directory[size - 1] != L'\\' && g_directory[size - 1] != L'/')
        AppendWide(g_directory, std::size(g_directory), size, L"\\");
    PrepareHeader(application, logFile, GetCurrentProcessId());

    if (const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        const FARPROC function = GetProcAddress(dbghelp, "MiniDumpWriteDump");
        g_writeDump = reinterpret_cast<MiniDumpWriteDumpFunction>(reinterpret_cast<void*>(function));
    }
    g_requested = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_requested && g_done) {
        if (const HANDLE thread = CreateThread(nullptr, 256 * 1024, ReportThread, nullptr, 0, nullptr))
            CloseHandle(thread);
        else
            g_requested = nullptr;
    }
    // Leaves stack for the filter itself when the crash is a stack overflow.
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
    g_previousFilter = SetUnhandledExceptionFilter(OnUnhandledException);
    std::signal(SIGABRT, OnAbort);
    std::set_terminate(OnTerminate);
}

#elif defined(PX_CRASH_HANDLER_POSIX)

constexpr std::array<int, 5> kSignals{SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
std::array<struct sigaction, kSignals.size()> g_previous{};
char g_directory[2048];
alignas(16) char g_alternateStack[64 * 1024];

const char* SignalName(const int signal) {
    switch (signal) {
        case SIGSEGV: return "SIGSEGV (invalid memory access)";
        case SIGBUS: return "SIGBUS (bus error)";
        case SIGILL: return "SIGILL (illegal instruction)";
        case SIGFPE: return "SIGFPE (arithmetic error)";
        case SIGABRT: return "SIGABRT (abort)";
        default: return "signal";
    }
}

void WriteAll(const int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t written = write(fd, data, size);
        if (written > 0) {
            data += written;
            size -= static_cast<std::size_t>(written);
        } else if (written < 0 && errno == EINTR) {
            continue;
        } else {
            return;
        }
    }
}

// Only async-signal-safe calls from here on: open, write, fsync, close,
// time, and backtrace (primed at install so it no longer allocates).
void WriteReport(const int signal, const siginfo_t* info) {
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    // Named after the time and process and created exclusively, so a second
    // crash in the same second never overwrites the first.
    char path[2200];
    int fd = -1;
    for (unsigned attempt = 0; attempt < 10 && fd < 0; ++attempt) {
        FixedText pathText(path, sizeof(path));
        pathText.Append(g_directory);
        pathText.Append("crash-");
        AppendUtc(pathText, now, true);
        pathText.Append("-");
        pathText.Number(static_cast<std::uint64_t>(getpid()));
        if (attempt > 0) {
            pathText.Append("-");
            pathText.Number(attempt);
        }
        pathText.Append(".log");
        fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
        if (fd < 0 && errno != EEXIST) break;
    }

    char buffer[6144];
    FixedText text(buffer, sizeof(buffer));
    text.Append(std::string_view(g_header, g_headerSize));
    text.Append("time: ");
    AppendUtc(text, now, false);
    text.Append("\nsignal: ");
    text.Append(SignalName(signal));
    text.Append("\n");
    if (info && signal != SIGABRT) {
        text.Append("address: ");
        text.Hex(reinterpret_cast<std::uintptr_t>(info->si_addr));
        text.Append("\n");
    }
    AppendContext(text);
    if (fd >= 0) {
        WriteAll(fd, text.Data(), text.Size());
#if defined(PX_CRASH_HANDLER_BACKTRACE)
        static constexpr char kBacktrace[] = "backtrace:\n";
        WriteAll(fd, kBacktrace, sizeof(kBacktrace) - 1);
        void* frames[64];
        const int count = backtrace(frames, static_cast<int>(std::size(frames)));
        backtrace_symbols_fd(frames, count, fd);
#endif
        fsync(fd);
        close(fd);
    }
    char note[2400];
    FixedText noteText(note, sizeof(note));
    noteText.Append("PrismatiX crashed; crash report: ");
    noteText.Append(fd >= 0 ? path : "could not be written");
    noteText.Append("\n");
    WriteAll(STDERR_FILENO, noteText.Data(), noteText.Size());
}

void OnSignal(const int signal, siginfo_t* info, void*) {
    if (!g_handling.exchange(true)) WriteReport(signal, info);
    for (std::size_t index = 0; index < kSignals.size(); ++index)
        if (kSignals[index] == signal) sigaction(signal, &g_previous[index], nullptr);
    // A fault repeats when the handler returns and then reaches the previous
    // handler (or the default action: a core dump, the system crash report);
    // a signal that was sent has to be sent again.
    bool sent = !info || info->si_code <= 0 || signal == SIGABRT;
#if defined(SI_USER)
    sent = sent || info->si_code == SI_USER;
#endif
    if (sent) raise(signal);
}

void Install(const std::filesystem::path& directory, const std::string_view application,
             const std::filesystem::path& logFile) {
    const std::string native = directory.native();
    if (native.size() + 2 >= sizeof(g_directory)) return;
    FixedText directoryText(g_directory, sizeof(g_directory));
    directoryText.Append(native);
    if (!native.empty() && native.back() != '/') directoryText.Append("/");
    PrepareHeader(application, logFile, static_cast<std::uint64_t>(getpid()));
#if defined(PX_CRASH_HANDLER_BACKTRACE)
    // The first backtrace() loads the unwinder, which allocates.
    void* frames[1];
    (void)backtrace(frames, 1);
#endif
    stack_t alternate{};
    alternate.ss_sp = g_alternateStack;
    alternate.ss_size = sizeof(g_alternateStack);
    alternate.ss_flags = 0;
    sigaltstack(&alternate, nullptr);
    for (std::size_t index = 0; index < kSignals.size(); ++index) {
        struct sigaction action{};
        action.sa_sigaction = OnSignal;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigaction(kSignals[index], &action, &g_previous[index]);
    }
    std::set_terminate(OnTerminate);
}

#endif

}  // namespace

void InstallCrashHandler(const std::filesystem::path& directory,
                         const std::string_view application,
                         const std::filesystem::path& logFile) {
#if defined(PX_CRASH_HANDLER_WINDOWS) || defined(PX_CRASH_HANDLER_POSIX)
    static std::atomic<bool> installed{false};
    if (installed.exchange(true)) return;
    std::error_code error;
    const std::filesystem::path absolute = std::filesystem::absolute(directory, error);
    if (error) return;
    std::filesystem::create_directories(absolute, error);
    Install(absolute, application, logFile.empty() ? logFile
                                                   : std::filesystem::absolute(logFile, error));
#else
    (void)directory;
    (void)application;
    (void)logFile;
#endif
}

void SetCrashActivity(const char* activity) {
    g_activity.store(activity, std::memory_order_relaxed);
}

void SetCrashDetail(const std::string_view detail) {
    const std::size_t length = detail.size() < kDetailSize - 1 ? detail.size() : kDetailSize - 1;
    bool same = g_detail[length].load(std::memory_order_relaxed) == '\0';
    for (std::size_t index = 0; same && index < length; ++index)
        same = g_detail[index].load(std::memory_order_relaxed) == detail[index];
    if (same) return;
    // Cleared first so a report taken meanwhile reads a shorter detail, never
    // a mix of two.
    g_detail[0].store('\0', std::memory_order_relaxed);
    for (std::size_t index = length; index > 0; --index)
        g_detail[index].store(index == length ? '\0' : detail[index], std::memory_order_relaxed);
    g_detail[0].store(length > 0 ? detail[0] : '\0', std::memory_order_relaxed);
}

}  // namespace px::platform
