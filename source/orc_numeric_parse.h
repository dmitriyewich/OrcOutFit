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
