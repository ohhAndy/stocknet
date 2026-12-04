#pragma once

// Terminal presentation. Everything here falls back to the plain output when
// stdout is not a terminal, so scripted runs (tests, seed_demo.sh) see the
// same text as before. STOCKNET_UI=plain|fancy overrides the detection.

#include <cstddef>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace stocknet::ui::style {

bool fancy();        // colours, tables and charts on stdout
bool interactive();  // fancy, and a person is typing (stdin is a terminal)

std::string paint(std::string_view codes, std::string_view text);
inline std::string bold(std::string_view text) { return paint("1", text); }
inline std::string dim(std::string_view text) { return paint("2", text); }
inline std::string red(std::string_view text) { return paint("31", text); }
inline std::string green(std::string_view text) { return paint("32", text); }
inline std::string yellow(std::string_view text) { return paint("33", text); }
inline std::string cyan(std::string_view text) { return paint("36", text); }

// One result line. Plain mode prints the message and a newline, unchanged.
void ok(std::ostream& screen, std::string_view message);
void fail(std::ostream& screen, std::string_view message);
void info(std::ostream& screen, std::string_view message);

void heading(std::ostream& screen, std::string_view title, std::string_view detail = {});

std::string money(std::string_view amount);          // "12345.6" -> "$12,345.6"
std::string price(std::string_view amount);           // rounded to cents: "$1,234.57"
std::string signed_money(std::string_view amount);   // green +$1.00 / red -$1.00
std::string percent_change(double fraction);         // green +1.23% / red -1.23%
std::string bar(double fraction, int width);         // partial-block bar, 0..1

std::size_t width_of(std::string_view text);  // terminal columns, ignoring colour codes
std::string pad(std::string_view text, std::size_t width, bool right_align);

struct Table {
    std::vector<std::string> headers;
    std::vector<bool> right;  // right-align this column
    std::vector<std::vector<std::string>> rows;
    std::vector<std::vector<std::string>> footer;  // drawn under a rule

    void print(std::ostream& screen) const;
};

// Filled line chart. Points before `split` are history, the rest a forecast.
struct ChartPoint {
    std::string date;
    double value;
};
void area_chart(std::ostream& screen, const std::vector<ChartPoint>& points, std::size_t split);

} // namespace stocknet::ui::style
