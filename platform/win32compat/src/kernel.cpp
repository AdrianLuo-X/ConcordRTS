// ConcordRTS Win32 compatibility layer: kernel32 subset on POSIX/macOS.
#include "internal.h"
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <execinfo.h>
#include <fcntl.h>
#include <filesystem>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <shared_mutex>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace w32 {

// ------------------------------------------------------------------ strings
static void appendUtf8(std::string& out, char32_t c) {
    if (c < 0x80) out.push_back(static_cast<char>(c));
    else if (c < 0x800) { out.push_back(static_cast<char>(0xC0 | (c >> 6))); out.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
    else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12))); out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18))); out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}
std::string toUtf8(std::wstring_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        char32_t c = static_cast<char32_t>(text[i]);
        // Tolerate UTF-16 surrogate pairs stored in 32-bit units.
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < text.size()) {
            const char32_t low = static_cast<char32_t>(text[i + 1]);
            if (low >= 0xDC00 && low <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00); ++i; }
        }
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) c = 0xFFFD;
        appendUtf8(out, c);
    }
    return out;
}
std::string toUtf8(const wchar_t* text, int count) {
    if (!text) return {};
    return toUtf8(count < 0 ? std::wstring_view(text) : std::wstring_view(text, static_cast<std::size_t>(count)));
}
static bool decodeUtf8(std::string_view text, std::wstring& out, bool strict) {
    out.clear();
    out.reserve(text.size());
    std::size_t i = 0;
    bool ok = true;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        char32_t cp = 0; int extra = 0;
        if (c < 0x80) { cp = c; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { ok = false; out.push_back(0xFFFD); ++i; continue; }
        bool bad = i + static_cast<std::size_t>(extra) >= text.size();
        for (int k = 1; !bad && k <= extra; ++k) {
            const unsigned char d = static_cast<unsigned char>(text[i + k]);
            if ((d & 0xC0) != 0x80) bad = true; else cp = (cp << 6) | (d & 0x3F);
        }
        if (!bad && ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000)
                || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))) bad = true;
        if (bad) { ok = false; out.push_back(0xFFFD); ++i; continue; }
        out.push_back(static_cast<wchar_t>(cp));
        i += static_cast<std::size_t>(extra) + 1;
    }
    return ok || !strict;
}
std::wstring fromUtf8(std::string_view text) { std::wstring out; decodeUtf8(text, out, false); return out; }
std::wstring fromAnsi(const char* text, int count) {
    if (!text) return {};
    return fromUtf8(count < 0 ? std::string_view(text) : std::string_view(text, static_cast<std::size_t>(count)));
}
bool equalsIgnoreCase(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    return true;
}

// ------------------------------------------------------------------ handle registry
namespace {
// Never destroyed: GDI objects are released from static destructors at exit.
std::shared_mutex& registryLock() { static auto* lock = new std::shared_mutex; return *lock; }
std::unordered_set<const void*>& registry() { static auto* live = new std::unordered_set<const void*>; return *live; }
}
void registerHandle(Header* object) { std::unique_lock guard(registryLock()); registry().insert(object); }
void unregisterHandle(Header* object) { std::unique_lock guard(registryLock()); registry().erase(object); }
bool isLive(const void* handle) {
    if (!handle) return false;
    std::shared_lock guard(registryLock());
    return registry().count(handle) != 0;
}
std::size_t liveCount(Kind kind) {
    std::shared_lock guard(registryLock());
    std::size_t n = 0;
    for (const void* h : registry()) if (static_cast<const Header*>(h)->kind == kind) ++n;
    return n;
}

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// ------------------------------------------------------------------ kernel objects
struct Event final : Header {
    Event() : Header(Kind::Event) {}
    std::mutex lock;
    std::condition_variable cv;
    bool manualReset = false;
    bool signaled = false;
};
struct File final : Header {
    File() : Header(Kind::File) {}
    int fd = -1;
};
struct Mapping final : Header {
    Mapping() : Header(Kind::Mapping) {}
    int fd = -1;
    std::uint64_t size = 0;
    bool writable = false;
};
std::mutex& mappedLock() { static auto* m = new std::mutex; return *m; }
std::unordered_map<const void*, std::size_t>& mappedViews() { static auto* v = new std::unordered_map<const void*, std::size_t>; return *v; }

bool eventWaitReady(void* handle) {
    auto* e = lookup<Event>(handle, Kind::Event);
    if (!e) return false;
    std::lock_guard guard(e->lock);
    if (!e->signaled) return false;
    if (!e->manualReset) e->signaled = false;
    return true;
}
} // namespace w32

using namespace w32;

namespace {
thread_local DWORD lastError = 0;
DWORD errnoToWin32(int error) {
    switch (error) {
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_FILE_EXISTS;
    case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
    case EINVAL: return ERROR_INVALID_PARAMETER;
    case EBADF: return ERROR_INVALID_HANDLE;
    default: return 0x1F; // ERROR_GEN_FAILURE
    }
}
std::string pathFromWide(LPCWSTR name) { return toUtf8(name); }
}

DWORD GetLastError() { return lastError; }
void SetLastError(DWORD error) { lastError = error; }
UINT SetErrorMode(UINT) { return 0; }

void Sleep(DWORD milliseconds) {
    if (milliseconds == 0) { std::this_thread::yield(); return; }
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}
DWORD GetTickCount() { return static_cast<DWORD>(nowMs()); }
ULONGLONG GetTickCount64() { return nowMs(); }
BOOL QueryPerformanceCounter(LARGE_INTEGER* counter) {
    if (!counter) return FALSE;
    counter->QuadPart = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count() / 100; // 10 MHz, like Windows
    return TRUE;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency) {
    if (!frequency) return FALSE;
    frequency->QuadPart = 10000000;
    return TRUE;
}
static void fillSystemTime(SYSTEMTIME* out, bool local) {
    if (!out) return;
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm parts{};
    if (local) localtime_r(&seconds, &parts); else gmtime_r(&seconds, &parts);
    out->wYear = static_cast<WORD>(parts.tm_year + 1900); out->wMonth = static_cast<WORD>(parts.tm_mon + 1);
    out->wDayOfWeek = static_cast<WORD>(parts.tm_wday); out->wDay = static_cast<WORD>(parts.tm_mday);
    out->wHour = static_cast<WORD>(parts.tm_hour); out->wMinute = static_cast<WORD>(parts.tm_min);
    out->wSecond = static_cast<WORD>(parts.tm_sec); out->wMilliseconds = static_cast<WORD>(millis);
}
void GetSystemTime(SYSTEMTIME* time) { fillSystemTime(time, false); }
void GetLocalTime(SYSTEMTIME* time) { fillSystemTime(time, true); }
void GetSystemTimeAsFileTime(FILETIME* time) {
    if (!time) return;
    const auto ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() / 100 + 116444736000000000LL;
    time->dwLowDateTime = static_cast<DWORD>(ticks); time->dwHighDateTime = static_cast<DWORD>(ticks >> 32);
}

DWORD GetCurrentProcessId() { return static_cast<DWORD>(getpid()); }
DWORD GetCurrentThreadId() {
    std::uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return static_cast<DWORD>(id);
}
HANDLE GetCurrentProcess() { return reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-1)); }
HANDLE GetCurrentThread() { return reinterpret_cast<HANDLE>(static_cast<LONG_PTR>(-2)); }
BOOL TerminateProcess(HANDLE process, UINT exitCode) {
    if (process == GetCurrentProcess()) { std::fflush(nullptr); _exit(static_cast<int>(exitCode)); }
    SetLastError(ERROR_ACCESS_DENIED);
    return FALSE;
}
BOOL CloseHandle(HANDLE handle) {
    if (!handle || handle == INVALID_HANDLE_VALUE || !isLive(handle)) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    auto* header = static_cast<Header*>(handle);
    switch (header->kind) {
    case Kind::Event: case Kind::Mapping: break;
    case Kind::File: { auto* f = static_cast<File*>(header); if (f->fd >= 0) ::close(f->fd); break; }
    default: SetLastError(ERROR_INVALID_HANDLE); return FALSE;
    }
    if (header->kind == Kind::Mapping) { auto* m = static_cast<Mapping*>(header); if (m->fd >= 0) ::close(m->fd); }
    unregisterHandle(header);
    delete header;
    return TRUE;
}
HANDLE CreateEventW(LPSECURITY_ATTRIBUTES, BOOL manualReset, BOOL initialState, LPCWSTR) {
    auto* e = new Event;
    e->manualReset = manualReset != FALSE;
    e->signaled = initialState != FALSE;
    registerHandle(e);
    return e;
}
BOOL SetEvent(HANDLE event) {
    auto* e = lookup<Event>(event, Kind::Event);
    if (!e) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    { std::lock_guard guard(e->lock); e->signaled = true; }
    e->cv.notify_all();
    SDL_Event wake{}; wake.type = SDL_EVENT_USER; // wake MsgWaitForMultipleObjects
    if (SDL_WasInit(SDL_INIT_EVENTS)) SDL_PushEvent(&wake);
    return TRUE;
}
BOOL ResetEvent(HANDLE event) {
    auto* e = lookup<Event>(event, Kind::Event);
    if (!e) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    std::lock_guard guard(e->lock); e->signaled = false;
    return TRUE;
}
DWORD WaitForSingleObject(HANDLE handle, DWORD milliseconds) {
    auto* e = lookup<Event>(handle, Kind::Event);
    if (!e) { SetLastError(ERROR_INVALID_HANDLE); return WAIT_FAILED; }
    std::unique_lock guard(e->lock);
    const auto ready = [&] { return e->signaled; };
    if (milliseconds == INFINITE) e->cv.wait(guard, ready);
    else if (!e->cv.wait_for(guard, std::chrono::milliseconds(milliseconds), ready)) return WAIT_TIMEOUT;
    if (!e->manualReset) e->signaled = false;
    return WAIT_OBJECT_0;
}
DWORD WaitForMultipleObjects(DWORD count, const HANDLE* handles, BOOL waitAll, DWORD milliseconds) {
    if (!handles || count == 0) { SetLastError(ERROR_INVALID_PARAMETER); return WAIT_FAILED; }
    const std::uint64_t deadline = milliseconds == INFINITE ? UINT64_MAX : nowMs() + milliseconds;
    for (;;) {
        if (waitAll) {
            bool all = true;
            for (DWORD i = 0; i < count; ++i) {
                auto* e = lookup<Event>(handles[i], Kind::Event);
                if (!e) return WAIT_FAILED;
                std::lock_guard guard(e->lock); all = all && e->signaled;
            }
            if (all) { for (DWORD i = 0; i < count; ++i) eventWaitReady(handles[i]); return WAIT_OBJECT_0; }
        } else {
            for (DWORD i = 0; i < count; ++i) if (eventWaitReady(handles[i])) return WAIT_OBJECT_0 + i;
        }
        if (nowMs() >= deadline) return WAIT_TIMEOUT;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

namespace {
HINSTANCE processModule() { static int marker = 0; return reinterpret_cast<HINSTANCE>(&marker); }
HINSTANCE user32Module() { static int marker = 0; return reinterpret_cast<HINSTANCE>(&marker); }
}
HMODULE GetModuleHandleW(LPCWSTR moduleName) {
    if (!moduleName) return processModule();
    if (equalsIgnoreCase(moduleName, L"user32.dll") || equalsIgnoreCase(moduleName, L"user32")) return user32Module();
    SetLastError(ERROR_FILE_NOT_FOUND ? 126 : 126);
    return nullptr;
}
DWORD GetModuleFileNameW(HMODULE, LPWSTR buffer, DWORD size) {
    if (!buffer || size == 0) return 0;
    std::uint32_t length = 0;
    _NSGetExecutablePath(nullptr, &length);
    std::string path(length, '\0');
    if (_NSGetExecutablePath(path.data(), &length) != 0) return 0;
    path.resize(std::strlen(path.c_str()));
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(path, error);
    const std::wstring wide = fromUtf8(error ? path : canonical.string());
    const DWORD copy = static_cast<DWORD>(std::min<std::size_t>(wide.size(), size - 1));
    std::wmemcpy(buffer, wide.data(), copy);
    buffer[copy] = 0;
    if (wide.size() >= size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return size; }
    return copy;
}
HMODULE LoadLibraryW(LPCWSTR) { SetLastError(126); return nullptr; }
HMODULE LoadLibraryExW(LPCWSTR, HANDLE, DWORD) { SetLastError(126); return nullptr; }
BOOL FreeLibrary(HMODULE) { return TRUE; }
FARPROC GetProcAddress(HMODULE, LPCSTR) { SetLastError(127); return nullptr; }

DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buffer, DWORD size) {
    const char* value = name ? std::getenv(name) : nullptr;
    if (!value) { SetLastError(203); return 0; } // ERROR_ENVVAR_NOT_FOUND
    const DWORD length = static_cast<DWORD>(std::strlen(value));
    if (!buffer || size <= length) return length + 1;
    std::memcpy(buffer, value, length + 1);
    return length;
}
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buffer, DWORD size) {
    const std::string key = toUtf8(name);
    const char* value = std::getenv(key.c_str());
    if (!value) { SetLastError(203); return 0; }
    const std::wstring wide = fromUtf8(value);
    const DWORD length = static_cast<DWORD>(wide.size());
    if (!buffer || size <= length) return length + 1;
    std::wmemcpy(buffer, wide.c_str(), length + 1);
    return length;
}
BOOL SetEnvironmentVariableW(LPCWSTR name, LPCWSTR value) {
    const std::string key = toUtf8(name);
    if (!value) return ::unsetenv(key.c_str()) == 0;
    return ::setenv(key.c_str(), toUtf8(value).c_str(), 1) == 0;
}

int MultiByteToWideChar(UINT, DWORD flags, LPCSTR source, int sourceCount, LPWSTR destination, int destinationCount) {
    if (!source || sourceCount == 0 || destinationCount < 0) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    const bool terminated = sourceCount < 0;
    std::string_view text = terminated ? std::string_view(source, std::strlen(source) + 1)
                                       : std::string_view(source, static_cast<std::size_t>(sourceCount));
    std::wstring wide;
    if (!decodeUtf8(text, wide, (flags & MB_ERR_INVALID_CHARS) != 0)) { SetLastError(ERROR_NO_UNICODE_TRANSLATION); return 0; }
    const int needed = static_cast<int>(wide.size());
    if (destinationCount == 0) return needed;
    if (needed > destinationCount) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    std::wmemcpy(destination, wide.data(), wide.size());
    return needed;
}
int WideCharToMultiByte(UINT, DWORD flags, LPCWSTR source, int sourceCount, LPSTR destination, int destinationCount,
    LPCSTR, LPBOOL usedDefaultChar) {
    if (!source || sourceCount == 0 || destinationCount < 0) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (usedDefaultChar) *usedDefaultChar = FALSE;
    const bool terminated = sourceCount < 0;
    std::wstring_view text = terminated ? std::wstring_view(source, std::wcslen(source) + 1)
                                        : std::wstring_view(source, static_cast<std::size_t>(sourceCount));
    if (flags & WC_ERR_INVALID_CHARS) {
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char32_t c = static_cast<char32_t>(text[i]);
            if (c > 0x10FFFF) { SetLastError(ERROR_NO_UNICODE_TRANSLATION); return 0; }
            if (c >= 0xD800 && c <= 0xDBFF) {
                if (i + 1 >= text.size() || text[i + 1] < 0xDC00 || text[i + 1] > 0xDFFF) { SetLastError(ERROR_NO_UNICODE_TRANSLATION); return 0; }
                ++i;
            } else if (c >= 0xDC00 && c <= 0xDFFF) { SetLastError(ERROR_NO_UNICODE_TRANSLATION); return 0; }
        }
    }
    const std::string utf8 = toUtf8(text);
    const int needed = static_cast<int>(utf8.size());
    if (destinationCount == 0) return needed;
    if (needed > destinationCount) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    std::memcpy(destination, utf8.data(), utf8.size());
    return needed;
}
int MulDiv(int number, int numerator, int denominator) {
    if (denominator == 0) return -1;
    const long long product = static_cast<long long>(number) * numerator;
    long long result = product / denominator;
    const long long remainder = product % denominator;
    // Round half away from zero, like Windows.
    if (2 * std::llabs(remainder) >= std::llabs(static_cast<long long>(denominator)))
        result += ((product < 0) != (denominator < 0)) ? -1 : 1;
    if (result > INT32_MAX || result < INT32_MIN) return -1;
    return static_cast<int>(result);
}

// ------------------------------------------------------------------ files
static HANDLE openFile(const std::string& path, DWORD access, DWORD creation) {
    int flags = 0;
    const bool read = (access & GENERIC_READ) != 0, write = (access & GENERIC_WRITE) != 0;
    flags = read && write ? O_RDWR : write ? O_WRONLY : O_RDONLY;
    switch (creation) {
    case CREATE_NEW: flags |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS: flags |= O_CREAT | O_TRUNC; break;
    case OPEN_ALWAYS: flags |= O_CREAT; break;
    case TRUNCATE_EXISTING: flags |= O_TRUNC; break;
    default: break;
    }
    if ((flags & (O_CREAT | O_TRUNC)) && !(read || write)) flags |= O_WRONLY;
    const bool existed = ::access(path.c_str(), F_OK) == 0;
    const int fd = ::open(path.c_str(), flags | O_CLOEXEC, 0644);
    if (fd < 0) { SetLastError(errnoToWin32(errno)); return INVALID_HANDLE_VALUE; }
    struct stat facts{};
    if (::fstat(fd, &facts) == 0 && S_ISDIR(facts.st_mode) && (read || write)) {
        ::close(fd); SetLastError(ERROR_ACCESS_DENIED); return INVALID_HANDLE_VALUE;
    }
    auto* file = new File;
    file->fd = fd;
    registerHandle(file);
    SetLastError((creation == OPEN_ALWAYS || creation == CREATE_ALWAYS) && existed ? ERROR_ALREADY_EXISTS : 0);
    return file;
}
HANDLE CreateFileW(LPCWSTR fileName, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD creation, DWORD, HANDLE) {
    if (!fileName) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    return openFile(pathFromWide(fileName), access, creation);
}
HANDLE CreateFileW(const char* utf8FileName, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD creation, DWORD, HANDLE) {
    if (!utf8FileName) { SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE; }
    return openFile(utf8FileName, access, creation);
}
BOOL ReadFile(HANDLE handle, LPVOID buffer, DWORD toRead, LPDWORD read, LPOVERLAPPED) {
    auto* f = lookup<File>(handle, Kind::File);
    if (read) *read = 0;
    if (!f) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    DWORD total = 0;
    while (total < toRead) {
        const ssize_t n = ::read(f->fd, static_cast<char*>(buffer) + total, toRead - total);
        if (n < 0) { if (errno == EINTR) continue; SetLastError(errnoToWin32(errno)); if (read) *read = total; return FALSE; }
        if (n == 0) break;
        total += static_cast<DWORD>(n);
    }
    if (read) *read = total;
    return TRUE;
}
BOOL WriteFile(HANDLE handle, LPCVOID buffer, DWORD toWrite, LPDWORD written, LPOVERLAPPED) {
    auto* f = lookup<File>(handle, Kind::File);
    if (written) *written = 0;
    if (!f) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    DWORD total = 0;
    while (total < toWrite) {
        const ssize_t n = ::write(f->fd, static_cast<const char*>(buffer) + total, toWrite - total);
        if (n < 0) { if (errno == EINTR) continue; SetLastError(errnoToWin32(errno)); if (written) *written = total; return FALSE; }
        total += static_cast<DWORD>(n);
    }
    if (written) *written = total;
    return TRUE;
}
BOOL FlushFileBuffers(HANDLE handle) {
    auto* f = lookup<File>(handle, Kind::File);
    if (!f) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    return ::fcntl(f->fd, F_FULLFSYNC) == 0 || ::fsync(f->fd) == 0;
}
BOOL GetFileSizeEx(HANDLE handle, LARGE_INTEGER* size) {
    auto* f = lookup<File>(handle, Kind::File);
    struct stat facts{};
    if (!f || !size || ::fstat(f->fd, &facts) != 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    size->QuadPart = facts.st_size;
    return TRUE;
}
static DWORD attributesOf(const std::string& path) {
    struct stat facts{};
    if (::stat(path.c_str(), &facts) != 0) { SetLastError(errnoToWin32(errno)); return INVALID_FILE_ATTRIBUTES; }
    DWORD attributes = S_ISDIR(facts.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
    if (::access(path.c_str(), W_OK) != 0) attributes |= FILE_ATTRIBUTE_READONLY;
    return attributes ? attributes : FILE_ATTRIBUTE_NORMAL;
}
DWORD GetFileAttributesW(LPCWSTR fileName) { return fileName ? attributesOf(pathFromWide(fileName)) : INVALID_FILE_ATTRIBUTES; }
DWORD GetFileAttributesW(const char* fileName) { return fileName ? attributesOf(fileName) : INVALID_FILE_ATTRIBUTES; }
static BOOL removeFile(const std::string& path) {
    if (::unlink(path.c_str()) == 0) return TRUE;
    SetLastError(errnoToWin32(errno));
    return FALSE;
}
BOOL DeleteFileW(LPCWSTR fileName) { return fileName ? removeFile(pathFromWide(fileName)) : FALSE; }
BOOL DeleteFileW(const char* fileName) { return fileName ? removeFile(fileName) : FALSE; }
static BOOL moveFile(const std::string& from, const std::string& to, DWORD flags) {
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && ::access(to.c_str(), F_OK) == 0) { SetLastError(ERROR_ALREADY_EXISTS); return FALSE; }
    if (::rename(from.c_str(), to.c_str()) != 0) { SetLastError(errnoToWin32(errno)); return FALSE; }
    if (flags & MOVEFILE_WRITE_THROUGH) {
        const auto parent = std::filesystem::path(to).parent_path();
        const int fd = ::open(parent.empty() ? "." : parent.c_str(), O_RDONLY);
        if (fd >= 0) { ::fsync(fd); ::close(fd); }
    }
    return TRUE;
}
BOOL MoveFileExW(LPCWSTR existing, LPCWSTR replacement, DWORD flags) {
    return existing && replacement ? moveFile(pathFromWide(existing), pathFromWide(replacement), flags) : FALSE;
}
BOOL MoveFileExW(const char* existing, const char* replacement, DWORD flags) {
    return existing && replacement ? moveFile(existing, replacement, flags) : FALSE;
}
HANDLE CreateFileMappingW(HANDLE file, LPSECURITY_ATTRIBUTES, DWORD protect, DWORD maxSizeHigh, DWORD maxSizeLow, LPCWSTR) {
    auto* f = lookup<File>(file, Kind::File);
    if (!f) { SetLastError(ERROR_INVALID_HANDLE); return nullptr; }
    struct stat facts{};
    if (::fstat(f->fd, &facts) != 0) { SetLastError(errnoToWin32(errno)); return nullptr; }
    auto* m = new Mapping;
    m->fd = ::dup(f->fd);
    m->writable = protect == PAGE_READWRITE;
    const std::uint64_t requested = (static_cast<std::uint64_t>(maxSizeHigh) << 32) | maxSizeLow;
    m->size = requested ? requested : static_cast<std::uint64_t>(facts.st_size);
    registerHandle(m);
    return m;
}
LPVOID MapViewOfFile(HANDLE mapping, DWORD access, DWORD offsetHigh, DWORD offsetLow, SIZE_T bytes) {
    auto* m = lookup<Mapping>(mapping, Kind::Mapping);
    if (!m) { SetLastError(ERROR_INVALID_HANDLE); return nullptr; }
    const std::uint64_t offset = (static_cast<std::uint64_t>(offsetHigh) << 32) | offsetLow;
    const std::size_t length = bytes ? bytes : static_cast<std::size_t>(m->size - offset);
    if (length == 0) { SetLastError(ERROR_INVALID_PARAMETER); return nullptr; }
    const int protection = (access & FILE_MAP_WRITE) ? (PROT_READ | PROT_WRITE) : PROT_READ;
    void* view = ::mmap(nullptr, length, protection, MAP_SHARED, m->fd, static_cast<off_t>(offset));
    if (view == MAP_FAILED) { SetLastError(errnoToWin32(errno)); return nullptr; }
    std::lock_guard guard(mappedLock());
    mappedViews()[view] = length;
    return view;
}
BOOL UnmapViewOfFile(LPCVOID address) {
    std::lock_guard guard(mappedLock());
    const auto found = mappedViews().find(address);
    if (found == mappedViews().end()) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ::munmap(const_cast<void*>(address), found->second);
    mappedViews().erase(found);
    return TRUE;
}
HANDLE FindFirstChangeNotificationW(LPCWSTR, BOOL, DWORD) { SetLastError(ERROR_NOT_SUPPORTED); return INVALID_HANDLE_VALUE; }
BOOL FindNextChangeNotification(HANDLE) { return FALSE; }
BOOL FindCloseChangeNotification(HANDLE) { return TRUE; }

BOOL AttachConsole(DWORD) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
BOOL SetConsoleCtrlHandler(BOOL (*)(DWORD), BOOL) { return TRUE; }
BOOL GetSystemPowerStatus(SYSTEM_POWER_STATUS* status) {
    if (!status) return FALSE;
    *status = {};
    int seconds = -1, percent = -1;
    const SDL_PowerState state = SDL_GetPowerInfo(&seconds, &percent);
    status->ACLineStatus = (state == SDL_POWERSTATE_ON_BATTERY) ? 0 : 1;
    status->BatteryFlag = state == SDL_POWERSTATE_NO_BATTERY ? 128 : 0;
    status->BatteryLifePercent = percent < 0 ? 255 : static_cast<BYTE>(percent);
    status->BatteryLifeTime = seconds < 0 ? 0xFFFFFFFFu : static_cast<DWORD>(seconds);
    status->BatteryFullLifeTime = 0xFFFFFFFFu;
    return TRUE;
}
BOOL SetProcessInformation(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD) { return TRUE; }
DWORD GetVersion() { return 0x0A00; }
BOOL GetProcessHandleCount(HANDLE, PDWORD count) {
    if (!count) return FALSE;
    *count = static_cast<DWORD>(liveCount(Kind::Event) + liveCount(Kind::File) + liveCount(Kind::Mapping));
    return TRUE;
}
void OutputDebugStringW(LPCWSTR text) { if (text && std::getenv("CONCORD_DEBUG_OUTPUT")) std::fputs(toUtf8(text).c_str(), stderr); }
void OutputDebugStringA(LPCSTR text) { if (text && std::getenv("CONCORD_DEBUG_OUTPUT")) std::fputs(text, stderr); }
BOOL IsDebuggerPresent() { return FALSE; }
USHORT CaptureStackBackTrace(ULONG framesToSkip, ULONG framesToCapture, PVOID* backTrace, PDWORD hash) {
    if (!backTrace || framesToCapture == 0) return 0;
    std::vector<void*> frames(framesToSkip + framesToCapture + 1);
    const int captured = ::backtrace(frames.data(), static_cast<int>(frames.size()));
    const int first = static_cast<int>(framesToSkip) + 1;
    const int count = std::max(0, std::min(captured - first, static_cast<int>(framesToCapture)));
    DWORD sum = 0;
    for (int i = 0; i < count; ++i) { backTrace[i] = frames[first + i]; sum += static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(backTrace[i])); }
    if (hash) *hash = sum;
    return static_cast<USHORT>(count);
}
