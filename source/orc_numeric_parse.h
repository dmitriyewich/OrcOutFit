#pragma once
#include <charconv>
#include <cmath>
#include <optional>
#include <string_view>

// Locale-independent decimal values. Keep INI-style trailing comments, but
// reject malformed values, overflow and NaN/Inf before they reach RW matrices.
inline std::optional<float> OrcParseIniFloat(std::string_view text) {
    if (text.empty()) return std::nullopt;
    const char* begin = text.data();
    const char* end = begin + text.size();
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (begin != end && space(*begin)) ++begin;
    if (begin != end && *begin == '+') {
        ++begin;
        if (begin == end || *begin == '+' || *begin == '-') return std::nullopt;
    }
    float number = 0.0f;
    auto result = std::from_chars(begin, end, number);
    if (result.ec != std::errc{} || !std::isfinite(number)) return std::nullopt;
    while (result.ptr != end && space(*result.ptr)) ++result.ptr;
    if (result.ptr != end && *result.ptr != ';' && *result.ptr != '#') return std::nullopt;
    return number;
}
inline float OrcIniFiniteFloat(std::string_view text, float fallback) {
    return OrcParseIniFloat(text).value_or(fallback);
}

// A finite value may still be unsafe when used in game matrices.
inline float OrcIniBoundedFloat(std::string_view text, float fallback, float low, float high) {
    const auto value = OrcParseIniFloat(text);
    return value && *value >= low && *value <= high ? *value : fallback;
}

// Windows virtual keys: letters/digits represent physical keys, F1..F24
// are 0x70..0x87, and multi-digit numbers are exact numeric VK codes.
inline int OrcParseActivationKey(std::string_view text, int fallback) {
    if (text.empty()) return fallback;
    if (text.size() == 1) {
        char c = text.front();
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
        return fallback;
    }
    const bool function = text.front() == 'F' || text.front() == 'f';
    const char* begin = text.data() + (function ? 1 : 0);
    const char* end = text.data() + text.size();
    int value = 0;
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value < 1)
        return fallback;
    if (function) return value <= 24 ? 0x6F + value : fallback;
    return value <= 255 ? value : fallback;
}

// Custom override section names must round-trip without truncation or
// injecting a new INI section.
inline bool OrcIniSafeSectionName(std::string_view name) {
    if (name.empty() || name.size() > 255 || name.front() == ' ' || name.back() == ' ')
        return false;
    for (const unsigned char c : name) {
        if (c < 0x20 || c == 0x7F || c == '[' || c == ']') return false;
    }
    return true;
}
