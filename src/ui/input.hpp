#pragma once

#include <algorithm>
#include <cctype>
#include <charconv>
#include <optional>
#include <string>

namespace stocknet::ui::input {

inline std::optional<int> parse_int(const std::string& text) {
    int value = 0;
    const char* first = text.data();
    const char* last = first + text.size();
    const auto [end, error] = std::from_chars(first, last, value);
    if (text.empty() || error != std::errc{} || end != last) return std::nullopt;
    return value;
}

inline std::optional<int> parse_positive_int(const std::string& text) {
    const auto value = parse_int(text);
    if (!value || *value <= 0) return std::nullopt;
    return value;
}

inline std::string trim(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

inline std::string normalize_symbol(const std::string& text) {
    std::string symbol = trim(text);
    std::transform(symbol.begin(), symbol.end(), symbol.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return symbol;
}

// "y" or "yes" in any case, ignoring surrounding whitespace.
inline bool parse_yes(const std::string& text) {
    std::string answer = trim(text);
    std::transform(answer.begin(), answer.end(), answer.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return answer == "y" || answer == "yes";
}

} // namespace stocknet::ui::input
