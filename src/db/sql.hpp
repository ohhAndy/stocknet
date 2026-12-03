#pragma once

// Internal to src/db/: every query in the DB layer runs through run_sql().
//
// With STOCKNET_SHOW_SQL set (to anything but "0"), each query is printed to
// stderr before it runs: the SQL laid out one clause per line, the parameter
// values, and how many rows came back. This is what the demo uses to show
// "the SQL queries used to implement each function". With the variable unset,
// run_sql() is exactly exec_params().

#include <pqxx/pqxx>

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace stocknet::db {

namespace sql_detail {

bool show_sql();

// Lays out a one-line query as readable SQL (one clause per line, long
// subqueries indented). Only whitespace changes.
std::string format_sql(std::string_view sql);

void print_query(std::string_view sql, const std::vector<std::string>& params);
void print_outcome(const pqxx::result& result);
void print_error(const std::exception& error);

template <typename T>
struct is_optional : std::false_type {};
template <typename T>
struct is_optional<std::optional<T>> : std::true_type {};

std::string quote(std::string_view text);

// How a parameter value is shown: strings quoted, empty optionals as NULL.
template <typename T>
std::string param_text(const T& value) {
    using V = std::remove_cvref_t<T>;
    if constexpr (is_optional<V>::value) {
        return value ? param_text(*value) : std::string{"NULL"};
    } else if constexpr (std::is_same_v<V, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_arithmetic_v<V>) {
        return std::to_string(value);
    } else {
        return quote(std::string_view{value});
    }
}

} // namespace sql_detail

// Runs sql with $1, $2, ... bound to args (never spliced into the text).
template <typename... Args>
pqxx::result run_sql(pqxx::transaction_base& action, pqxx::zview sql, Args&&... args) {
    if (!sql_detail::show_sql()) {
        return action.exec_params(sql, std::forward<Args>(args)...);
    }
    sql_detail::print_query(sql, {sql_detail::param_text(args)...});
    try {
        pqxx::result result = action.exec_params(sql, std::forward<Args>(args)...);
        sql_detail::print_outcome(result);
        return result;
    } catch (const std::exception& error) {
        sql_detail::print_error(error);
        throw;
    }
}

} // namespace stocknet::db
