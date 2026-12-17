#include "Journal.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <ctime>

#if JUCE_WINDOWS
 #include <windows.h>
#endif

namespace mbaawka::journal {

namespace {
std::atomic<bool> started { false };

#if JUCE_WINDOWS
wchar_t path[MAX_PATH * 2] {};
SRWLOCK lock = SRWLOCK_INIT;
PVOID watcher = nullptr;
std::atomic<int> crashesLogged { 0 };
std::uintptr_t moduleBase = 0, moduleEnd = 0;

void writeRaw(const char* text, int len) {
    if (path[0] == 0 || len <= 0) return;
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, text, (DWORD) len, &written, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
}

// tiny formatting helpers usable inside the crash watcher (no heap, no locks, no CRT)
struct Line {
    char buf[1024]; int n = 0;
    void add(const char* s) { while (*s != 0 && n < (int) sizeof(buf) - 2) buf[n++] = *s++; }
    void hex(std::uintptr_t v) {
        char t[20]; int k = 0;
        do { const int d = (int) (v & 15); t[k++] = (char) (d < 10 ? '0' + d : 'A' + d - 10); v >>= 4; } while (v != 0 && k < 16);
        add("0x");
        while (k > 0 && n < (int) sizeof(buf) - 2) buf[n++] = t[--k];
    }
    void wide(const wchar_t* s) { while (*s != 0 && n < (int) sizeof(buf) - 2) { buf[n++] = (*s < 128) ? (char) *s : '?'; ++s; } }
    void end() { buf[n++] = '\r'; buf[n++] = '\n'; }
};

const wchar_t* baseName(const wchar_t* p) {
    const wchar_t* b = p;
    for (const wchar_t* q = p; *q != 0; ++q) if (*q == L'\\' || *q == L'/') b = q + 1;
    return b;
}

LONG CALLBACK onException(EXCEPTION_POINTERS* ep) {
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_STACK_OVERFLOW: case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_PRIV_INSTRUCTION: case EXCEPTION_FLT_DIVIDE_BY_ZERO:
        case EXCEPTION_FLT_INVALID_OPERATION: case EXCEPTION_FLT_OVERFLOW: case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case EXCEPTION_DATATYPE_MISALIGNMENT: case EXCEPTION_IN_PAGE_ERROR: case 0xC0000374 /* heap corruption */:
            break;
        default:
            return EXCEPTION_CONTINUE_SEARCH;
    }
    if (crashesLogged.fetch_add(1) >= 8) return EXCEPTION_CONTINUE_SEARCH;

    Line l;
    SYSTEMTIME st; GetLocalTime(&st);
    char ts[32];
    wsprintfA(ts, "%02d:%02d:%02d ", st.wHour, st.wMinute, st.wSecond);
    l.add(ts);
    l.add("CRASH code "); l.hex(code);
    const auto addr = (std::uintptr_t) ep->ExceptionRecord->ExceptionAddress;
    l.add(" at "); l.hex(addr);
    HMODULE m = nullptr;
    wchar_t name[MAX_PATH] {};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) addr, &m) && m != nullptr
        && GetModuleFileNameW(m, name, MAX_PATH) > 0) {
        l.add(" in "); l.wide(baseName(name)); l.add("+"); l.hex(addr - (std::uintptr_t) m);
    }
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        l.add(ep->ExceptionRecord->ExceptionInformation[0] == 0 ? " reading " : ep->ExceptionRecord->ExceptionInformation[0] == 1 ? " writing " : " executing ");
        l.hex((std::uintptr_t) ep->ExceptionRecord->ExceptionInformation[1]);
    }
    l.add(" thread "); l.hex(GetCurrentThreadId());
    l.end();
    // MBAAWKA code addresses on this thread's stack (newest first): read with the linker map
    l.add("   MBAAWKA stack:");
   #if defined(_WIN64)
    auto* sp = (const std::uintptr_t*) ep->ContextRecord->Rsp;
   #else
    auto* sp = (const std::uintptr_t*) ep->ContextRecord->Esp;
   #endif
    auto* tib = (NT_TIB*) NtCurrentTeb();
    auto* top = (const std::uintptr_t*) tib->StackBase;
    int found = 0;
    for (auto* p = sp; p != nullptr && p < top && p < sp + 16384 && found < 40; ++p) {
        const std::uintptr_t v = *p;
        if (v > moduleBase && v < moduleEnd) { l.add(" "); l.hex(v - moduleBase); ++found; }
    }
    l.end();
    writeRaw(l.buf, l.n);
    return EXCEPTION_CONTINUE_SEARCH;
}

struct Watcher {
    ~Watcher() {   // the plugin is being unloaded: the host must not call into code that is gone
        if (watcher != nullptr) { RemoveVectoredExceptionHandler(watcher); watcher = nullptr; }
    }
} watcherGuard;
#else
char path[2048] {};
std::atomic_flag busy = ATOMIC_FLAG_INIT;
#endif
} // namespace

void note(const char* format, ...) {
    if (! started.load()) return;
    char text[600];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    char line[700];
   #if JUCE_WINDOWS
    SYSTEMTIME st; GetLocalTime(&st);
    const int len = std::snprintf(line, sizeof(line), "%02d:%02d:%02d.%03d %s\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, text);
    AcquireSRWLockExclusive(&lock);
    writeRaw(line, juce::jmin(len, (int) sizeof(line) - 1));
    ReleaseSRWLockExclusive(&lock);
   #else
    const std::time_t now = std::time(nullptr);
    char ts[16];
    std::strftime(ts, sizeof(ts), "%H:%M:%S", std::localtime(&now));
    std::snprintf(line, sizeof(line), "%s %s\n", ts, text);
    while (busy.test_and_set()) {}
    if (auto* f = std::fopen(path, "a")) { std::fputs(line, f); std::fclose(f); }
    busy.clear();
   #endif
}

void start() {
    if (started.exchange(true)) return;
    const auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                         .getChildFile("Diagnostic Music").getChildFile("MBAAWKA");
    dir.createDirectory();
    const auto file = dir.getChildFile("journal.txt");
    if (file.getSize() > 256 * 1024) file.replaceWithText({});
   #if JUCE_WINDOWS
    file.getFullPathName().copyToUTF16((juce::CharPointer_UTF16::CharType*) path, sizeof(path));
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) &onException, &self) && self != nullptr) {
        const auto* dos = (const IMAGE_DOS_HEADER*) self;
        const auto* nt = (const IMAGE_NT_HEADERS*) ((const char*) self + dos->e_lfanew);
        moduleBase = (std::uintptr_t) self;
        moduleEnd = moduleBase + nt->OptionalHeader.SizeOfImage;
    }
    watcher = AddVectoredExceptionHandler(0, onException);
   #else
    file.getFullPathName().copyToUTF8(path, sizeof(path));
   #endif
    note("---- MBAAWKA %s %s, host: %s", JucePlugin_VersionString, sizeof(void*) == 8 ? "64 bits" : "32 bits",
         juce::File::getSpecialLocation(juce::File::hostApplicationPath).getFileName().toRawUTF8());
}

} // namespace mbaawka::journal
