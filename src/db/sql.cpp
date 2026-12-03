#include "db/sql.hpp"

#include <cctype>
#include <cstdlib>
#include <iostream>
#include <stack>

namespace stocknet::db::sql_detail {

namespace {

bool is_word_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

std::string word_at(const std::string& s, std::size_t i) {
    std::size_t end = i;
    while (end < s.size() && is_word_char(s[end])) ++end;
    return s.substr(i, end - i);
}

std::string word_before(const std::string& s, std::size_t i) {
    std::size_t start = i;
    while (start > 0 && is_word_char(s[start - 1])) --start;
    return s.substr(start, i - start);
}

bool starts_statement(const std::string& word) {
    return word == "SELECT" || word == "INSERT" || word == "UPDATE"
        || word == "DELETE" || word == "WITH";
}

// Collapses whitespace runs (outside string literals) to one space and drops
// the space just inside parentheses.
std::string normalize(std::string_view sql) {
    std::string out;
    bool in_quote = false;
    for (char c : sql) {
        if (in_quote) {
            out += c;
            if (c == '\'') in_quote = false;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!out.empty() && out.back() != ' ' && out.back() != '(') out += ' ';
            continue;
        }
        if (c == ')' && !out.empty() && out.back() == ' ') out.pop_back();
        if (c == '\'') in_quote = true;
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// For each '(' that opens a long subquery (or CTE body), true: its contents
// get their own indented lines. Short ones such as EXISTS (SELECT 1 ...) stay
// inline.
std::vector<bool> expanded_parens(const std::string& s) {
    constexpr std::size_t kLongSubquery = 60;
    std::vector<bool> expanded(s.size(), false);
    std::stack<std::size_t> open;
    bool in_quote = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\'') in_quote = !in_quote;
        if (in_quote) continue;
        if (s[i] == '(') open.push(i);
        if (s[i] == ')' && !open.empty()) {
            const std::size_t start = open.top();
            open.pop();
            const bool is_long = i - start - 1 > kLongSubquery;
            expanded[start] = is_long && starts_statement(word_at(s, start + 1));
        }
    }
    return expanded;
}

// Length of the SELECT list that starts at s[start]: up to the next clause
// (FROM, WHERE, ...) at the same depth, or the end of the enclosing parentheses.
std::size_t select_list_length(const std::string& s, std::size_t start) {
    int depth = 0;
    bool in_quote = false;
    for (std::size_t i = start; i < s.size(); ++i) {
        if (s[i] == '\'') in_quote = !in_quote;
        if (in_quote) continue;
        if (s[i] == '(') ++depth;
        if (s[i] == ')' && --depth < 0) return i - start;
        if (depth == 0 && s[i] == ' ') {
            const std::string next = word_at(s, i + 1);
            if (next == "FROM" || next == "WHERE" || next == "GROUP" || next == "ORDER"
                || next == "LIMIT" || next == "UNION" || next == "RETURNING") {
                return i - start;
            }
        }
    }
    return s.size() - start;
}

} // namespace

bool show_sql() {
    static const bool enabled = [] {
        const char* value = std::getenv("STOCKNET_SHOW_SQL");
        return value != nullptr && *value != '\0' && std::string_view{value} != "0";
    }();
    return enabled;
}

std::string format_sql(std::string_view sql) {
    const std::string s = normalize(sql);
    const std::vector<bool> expanded = expanded_parens(s);

    std::string out;
    std::stack<bool> groups;  // one entry per open '(': is it expanded?
    int indent = 0;           // number of expanded groups we are inside
    int case_depth = 0;       // AND inside CASE ... END stays inline
    bool between = false;     // the AND of BETWEEN x AND y stays inline
    bool in_quote = false;
    // Group depths whose long SELECT list gets one column per line.
    std::vector<std::size_t> wrapped_selects;
    const auto wrapping_here = [&] {
        return !wrapped_selects.empty() && wrapped_selects.back() == groups.size();
    };

    const auto new_line = [&](int extra) {
        out += '\n';
        out.append(static_cast<std::size_t>(2 * indent + extra), ' ');
    };

    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (in_quote || c == '\'') {
            if (c == '\'') in_quote = !in_quote;
            out += c;
            continue;
        }
        if (c == '(') {
            groups.push(expanded[i]);
            out += c;
            if (expanded[i]) {
                ++indent;
                new_line(0);
            }
            continue;
        }
        if (c == ')') {
            if (wrapping_here()) wrapped_selects.pop_back();
            const bool was_expanded = !groups.empty() && groups.top();
            if (!groups.empty()) groups.pop();
            if (was_expanded) {
                --indent;
                new_line(0);
            }
            out += c;
            continue;
        }
        if (c == ',' && wrapping_here() && i + 1 < s.size() && s[i + 1] == ' ') {
            out += c;
            new_line(7);  // under the first column, past "SELECT "
            ++i;
            continue;
        }
        if (c == ' ') {
            const bool breakable = groups.empty() || groups.top();
            const std::string next = word_at(s, i + 1);
            const std::size_t gap = s.find(' ', i + 1);
            const std::string after = gap == std::string::npos ? std::string{} : word_at(s, gap + 1);
            const std::string prev = word_before(s, i);
            const char prev_char = s[i - 1];

            bool clause = false;
            int extra = 0;
            if (breakable) {
                if (next == "FROM") clause = prev != "DELETE";
                else if (next == "WHERE" || next == "GROUP" || next == "ORDER" || next == "HAVING"
                         || next == "LIMIT" || next == "RETURNING" || next == "VALUES"
                         || next == "UNION" || next == "LEFT" || next == "CROSS") clause = true;
                else if (next == "SET") clause = !(prev == "UPDATE" && word_before(s, i - 7) == "DO");
                else if (next == "JOIN") clause = prev != "LEFT" && prev != "CROSS" && prev != "INNER";
                else if (next == "ON") clause = after == "CONFLICT";
                else if (next == "DO") clause = prev != "CONFLICT" && (after == "UPDATE" || after == "NOTHING");
                else if (next == "USING") clause = prev_char != ')';  // DELETE ... USING, not JOIN ... USING
                else if (next == "FOR") clause = after == "UPDATE" || after == "SHARE";
                else if (starts_statement(next)) clause = prev_char == ')' || prev == "UNION" || prev == "ALL";
                else if (next == "AND" && !between && case_depth == 0) {
                    clause = true;
                    extra = 2;
                }
            }
            if (clause) {
                // A clause ends the SELECT list it follows.
                if (wrapping_here() && !starts_statement(next) && next != "AND") wrapped_selects.pop_back();
                new_line(extra);
            } else {
                out += ' ';
            }
            continue;
        }
        if (is_word_char(c) && (i == 0 || !is_word_char(s[i - 1]))) {
            const std::string word = word_at(s, i);
            const bool breakable = groups.empty() || groups.top();
            if (word == "SELECT" && breakable && select_list_length(s, i) > 70) {
                wrapped_selects.push_back(groups.size());
            }
            if (word == "BETWEEN") between = true;
            else if (word == "AND") between = false;
            else if (word == "CASE") ++case_depth;
            else if (word == "END" && case_depth > 0) --case_depth;
        }
        out += c;
    }
    return out;
}

std::string quote(std::string_view text) {
    constexpr std::size_t kMaxShown = 60;
    std::string out{"'"};
    for (std::size_t i = 0; i < text.size() && i < kMaxShown; ++i) {
        if (text[i] == '\'') out += '\'';
        out += text[i];
    }
    if (text.size() > kMaxShown) out += "...";
    out += '\'';
    return out;
}

void print_query(std::string_view sql, const std::vector<std::string>& params) {
    std::cerr << "\n-- SQL -------------------------------------------------\n"
              << format_sql(sql) << ";\n";
    if (!params.empty()) {
        std::cerr << "--";
        for (std::size_t i = 0; i < params.size(); ++i) {
            std::cerr << "  $" << i + 1 << " = " << params[i];
        }
        std::cerr << '\n';
    }
}

void print_outcome(const pqxx::result& result) {
    if (result.columns() > 0) {
        std::cerr << "-- returned " << result.size() << (result.size() == 1 ? " row\n" : " rows\n");
    } else {
        std::cerr << "-- affected " << result.affected_rows()
                  << (result.affected_rows() == 1 ? " row\n" : " rows\n");
    }
    std::cerr << '\n';
}

void print_error(const std::exception& error) {
    std::string message = error.what();
    while (!message.empty() && std::isspace(static_cast<unsigned char>(message.back()))) message.pop_back();
    std::string::size_type line = 0;
    while ((line = message.find('\n', line)) != std::string::npos) {
        message.replace(line, 1, "\n--   ");
        line += 6;
    }
    std::cerr << "-- failed: " << message << "\n\n";
}

} // namespace stocknet::db::sql_detail
