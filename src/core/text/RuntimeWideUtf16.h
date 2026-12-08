#pragma once

// Conversion between UTF-16 code units and native wide strings.
// On Windows wchar_t is a UTF-16 code unit: conversion is the original
// element-by-element copy. On platforms where wchar_t holds a code point
// (macOS, Linux), surrogate pairs are combined/split; unpaired surrogates are
// preserved as their code-unit value so no input is dropped.

#include <string>
#include <string_view>

namespace concord::text {

inline std::wstring wideFromUtf16(std::u16string_view units) {
    if constexpr (sizeof(wchar_t) == sizeof(char16_t)) {
        return std::wstring(units.begin(), units.end());
    } else {
        std::wstring result;
        result.reserve(units.size());
        for (std::size_t i = 0; i < units.size(); ++i) {
            const char32_t unit = units[i];
            if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < units.size()) {
                const char32_t low = units[i + 1];
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    result.push_back(static_cast<wchar_t>(0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00)));
                    ++i;
                    continue;
                }
            }
            result.push_back(static_cast<wchar_t>(unit));
        }
        return result;
    }
}

inline std::u16string utf16FromWide(std::wstring_view text) {
    if constexpr (sizeof(wchar_t) == sizeof(char16_t)) {
        std::u16string result;
        result.reserve(text.size());
        for (wchar_t unit : text) result.push_back(static_cast<char16_t>(unit));
        return result;
    } else {
        std::u16string result;
        result.reserve(text.size());
        for (wchar_t character : text) {
            const auto value = static_cast<char32_t>(character);
            if (value >= 0x10000 && value <= 0x10FFFF) {
                const char32_t offset = value - 0x10000;
                result.push_back(static_cast<char16_t>(0xD800 + (offset >> 10)));
                result.push_back(static_cast<char16_t>(0xDC00 + (offset & 0x3FF)));
            } else {
                result.push_back(static_cast<char16_t>(value));
            }
        }
        return result;
    }
}

} // namespace concord::text
