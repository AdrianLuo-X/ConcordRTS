// ConcordRTS Win32 compatibility layer: MSVC CRT "_s" helpers used by the sources.
#pragma once
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <string>
#include <stdio.h>

using errno_t = int;

inline errno_t _dupenv_s(char** buffer, std::size_t* length, const char* name) {
    if (buffer == nullptr) return EINVAL;
    *buffer = nullptr;
    if (length != nullptr) *length = 0;
    if (name == nullptr) return EINVAL;
    const char* value = std::getenv(name);
    if (value == nullptr) return 0;
    const std::size_t size = std::strlen(value) + 1;
    *buffer = static_cast<char*>(std::malloc(size));
    if (*buffer == nullptr) return ENOMEM;
    std::memcpy(*buffer, value, size);
    if (length != nullptr) *length = size;
    return 0;
}

inline errno_t _putenv_s(const char* name, const char* value) {
    if (name == nullptr || value == nullptr) return EINVAL;
    // MSVC: an empty value removes the variable.
    if (*value == '\0') return ::unsetenv(name) == 0 ? 0 : errno;
    return ::setenv(name, value, 1) == 0 ? 0 : errno;
}

inline std::string w32compatNarrowAscii(const wchar_t* text) {
    std::string result;
    for (; text != nullptr && *text != 0; ++text) result.push_back(static_cast<char>(*text));
    return result;
}

inline errno_t getenv_s(std::size_t* required, char* buffer, std::size_t count, const char* name) {
    if (required == nullptr || name == nullptr) return EINVAL;
    const char* value = std::getenv(name);
    *required = value != nullptr ? std::strlen(value) + 1 : 0;
    if (buffer == nullptr || count == 0) return 0;
    if (value == nullptr) { buffer[0] = 0; return 0; }
    if (count < *required) { buffer[0] = 0; return ERANGE; }
    std::memcpy(buffer, value, *required);
    return 0;
}

inline errno_t _wgetenv_s(std::size_t* required, wchar_t* buffer, std::size_t count, const wchar_t* name) {
    if (required == nullptr || name == nullptr) return EINVAL;
    *required = 0;
    const char* value = std::getenv(w32compatNarrowAscii(name).c_str());
    if (value == nullptr) { if (buffer != nullptr && count > 0) buffer[0] = 0; return 0; }
    std::mbstate_t state{};
    const char* source = value;
    const std::size_t needed = std::mbsrtowcs(nullptr, &source, 0, &state);
    if (needed == static_cast<std::size_t>(-1)) return EILSEQ;
    *required = needed + 1;
    if (buffer == nullptr || count == 0) return 0;
    if (count < needed + 1) { buffer[0] = 0; return ERANGE; }
    source = value; state = {};
    std::mbsrtowcs(buffer, &source, count, &state);
    buffer[needed] = 0;
    return 0;
}

inline errno_t gmtime_s(std::tm* result, const std::time_t* time) {
    if (result == nullptr || time == nullptr) return EINVAL;
    return ::gmtime_r(time, result) != nullptr ? 0 : EINVAL;
}

inline errno_t localtime_s(std::tm* result, const std::time_t* time) {
    if (result == nullptr || time == nullptr) return EINVAL;
    return ::localtime_r(time, result) != nullptr ? 0 : EINVAL;
}

#ifndef _fileno
#define _fileno fileno
#endif
