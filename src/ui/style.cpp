#include "ui/style.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace stocknet::ui::style {

namespace {

bool detect_fancy() {
    if (const char* mode = std::getenv("STOCKNET_UI")) {
        const std::string_view choice{mode};
        if (choice == "plain") return false;
        if (choice == "fancy") return true;
    }
    if (std::getenv("NO_COLOR")) return false;
    if (const char* term = std::getenv("TERM"); term && std::string_view{term} == "dumb") return false;
    return isatty(STDOUT_FILENO) == 1;
}

std::string repeat(std::string_view piece, std::size_t count) {
    std::string out;
    out.reserve(piece.size() * count);
    for (std::size_t i = 0; i < count; ++i) out += piece;
    return out;
}

} // namespace

bool fancy() {
    static const bool on = detect_fancy();
    return on;
}

bool interactive() {
    static const bool on = fancy() && isatty(STDIN_FILENO) == 1;
    return on;
}

std::string paint(std::string_view codes, std::string_view text) {
    if (!fancy()) return std::string{text};
    std::string out = "\033[";
    out += codes;
    out += 'm';
    out += text;
    out += "\033[0m";
    return out;
}

void ok(std::ostream& screen, std::string_view message) {
    if (fancy()) screen << green("✔") << ' ';
    screen << message << '\n';
}

void fail(std::ostream& screen, std::string_view message) {
    if (fancy()) screen << red("✖") << ' ';
    screen << message << '\n';
}

void info(std::ostream& screen, std::string_view message) {
    if (fancy()) screen << cyan("›") << ' ';
    screen << message << '\n';
}

void heading(std::ostream& screen, std::string_view title, std::string_view detail) {
    screen << '\n' << paint("1;36", "▌ " + std::string{title});
    if (!detail.empty()) screen << "  " << dim(detail);
    screen << '\n';
}

std::string money(std::string_view amount) {
    if (amount.empty()) return "n/a";
    const bool negative = amount.front() == '-';
    if (negative || amount.front() == '+') amount.remove_prefix(1);
    const auto dot = amount.find('.');
    const std::string_view whole = amount.substr(0, dot);
    const std::string_view fraction = dot == std::string_view::npos ? std::string_view{} : amount.substr(dot);

    std::string out = negative ? "-$" : "$";
    for (std::size_t i = 0; i < whole.size(); ++i) {
        if (i > 0 && (whole.size() - i) % 3 == 0) out += ',';
        out += whole[i];
    }
    out += fraction;
    return out;
}

std::string price(std::string_view amount) {
    if (amount.empty()) return "n/a";
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", std::stod(std::string{amount}));
    return money(text);
}

std::string signed_money(std::string_view amount) {
    if (!amount.empty() && amount.front() == '-') return red(money(amount));
    return green("+" + money(amount));
}

std::string percent_change(double fraction) {
    char text[32];
    std::snprintf(text, sizeof text, "%+.2f%%", fraction * 100.0);
    return fraction < 0 ? red(text) : green(text);
}

std::string bar(double fraction, int width) {
    static const char* const kPartial[] = {"", "▏", "▎", "▍", "▌", "▋", "▊", "▉"};
    fraction = std::clamp(fraction, 0.0, 1.0);
    const int eighths = static_cast<int>(std::lround(fraction * width * 8));
    std::string out = repeat("█", static_cast<std::size_t>(eighths / 8));
    out += kPartial[eighths % 8];
    const int used = eighths / 8 + (eighths % 8 ? 1 : 0);
    out += std::string(static_cast<std::size_t>(std::max(0, width - used)), ' ');
    return out;
}

std::size_t width_of(std::string_view text) {
    std::size_t columns = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\033') {
            while (i < text.size() && text[i] != 'm') ++i;
            continue;
        }
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++columns;
    }
    return columns;
}

std::string pad(std::string_view text, std::size_t width, bool right_align) {
    const std::size_t used = width_of(text);
    const std::string gap(used < width ? width - used : 0, ' ');
    return right_align ? gap + std::string{text} : std::string{text} + gap;
}

void Table::print(std::ostream& screen) const {
    std::vector<std::size_t> widths(headers.size(), 0);
    auto measure = [&](const std::vector<std::string>& row) {
        for (std::size_t c = 0; c < row.size() && c < widths.size(); ++c) {
            widths[c] = std::max(widths[c], width_of(row[c]));
        }
    };
    measure(headers);
    for (const auto& row : rows) measure(row);
    for (const auto& row : footer) measure(row);

    auto rule = [&](const char* left, const char* middle, const char* right_end) {
        std::string line = left;
        for (std::size_t c = 0; c < widths.size(); ++c) {
            if (c > 0) line += middle;
            line += repeat("─", widths[c] + 2);
        }
        line += right_end;
        screen << dim(line) << '\n';
    };
    auto line = [&](const std::vector<std::string>& row, bool header) {
        screen << dim("│");
        for (std::size_t c = 0; c < widths.size(); ++c) {
            const std::string cell = c < row.size() ? row[c] : std::string{};
            const bool align_right = c < right.size() && right[c];
            screen << ' ' << pad(header ? bold(cell) : cell, widths[c], align_right) << ' ' << dim("│");
        }
        screen << '\n';
    };

    rule("┌", "┬", "┐");
    line(headers, true);
    rule("├", "┼", "┤");
    for (const auto& row : rows) line(row, false);
    if (!footer.empty()) {
        rule("├", "┼", "┤");
        for (const auto& row : footer) line(row, false);
    }
    rule("└", "┴", "┘");
}

void area_chart(std::ostream& screen, const std::vector<ChartPoint>& points, std::size_t split) {
    if (points.empty()) return;
    constexpr int kHeight = 12;
    constexpr std::size_t kWidth = 64;
    static const char* const kRise[] = {" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};

    // Each column shows one point: the last of its bucket, or a stretched point.
    const std::size_t n = points.size();
    std::vector<std::size_t> columns;
    if (n >= kWidth) {
        for (std::size_t c = 0; c < kWidth; ++c) columns.push_back((c + 1) * n / kWidth - 1);
    } else {
        const std::size_t stretch = std::max<std::size_t>(1, kWidth / n);
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t k = 0; k < stretch; ++k) columns.push_back(i);
        }
    }

    const auto [low_it, high_it] = std::minmax_element(
        points.begin(), points.end(), [](const ChartPoint& a, const ChartPoint& b) { return a.value < b.value; });
    double low = low_it->value, high = high_it->value;
    if (high - low <= 0) {
        low -= 1;
        high += 1;
    } else {
        const double span = high - low;
        low -= span * 0.08;
        high += span * 0.04;
    }
    const double range = high - low;

    std::vector<int> levels;
    for (const std::size_t index : columns) {
        const int level = static_cast<int>(std::lround((points[index].value - low) / range * kHeight * 8));
        levels.push_back(std::clamp(level, 1, kHeight * 8));
    }

    auto label = [&](int row) {
        char text[32];
        std::snprintf(text, sizeof text, "%.2f", low + (kHeight - row - 0.5) / kHeight * range);
        return std::string{text};
    };
    std::size_t label_width = 0;
    for (int row = 0; row < kHeight; ++row) label_width = std::max(label_width, label(row).size());

    for (int row = 0; row < kHeight; ++row) {
        const bool labelled = row == 0 || row == kHeight / 2 || row == kHeight - 1;
        screen << pad(labelled ? label(row) : "", label_width, true) << dim(labelled ? " ┤" : " │");

        const int base = (kHeight - 1 - row) * 8;
        std::string run;
        bool run_forecast = false;
        for (std::size_t c = 0; c < columns.size(); ++c) {
            const bool forecast = columns[c] >= split;
            if (c > 0 && forecast != run_forecast) {
                screen << paint(run_forecast ? "33" : "36", run);
                run.clear();
            }
            run_forecast = forecast;
            run += kRise[std::clamp(levels[c] - base, 0, 8)];
        }
        screen << paint(run_forecast ? "33" : "36", run) << '\n';
    }
    screen << std::string(label_width, ' ') << dim(" └" + repeat("─", columns.size())) << '\n';

    // Dates under the axis: first, last, and where the forecast starts.
    const std::size_t offset = label_width + 2;
    std::string dates(offset + columns.size(), ' ');
    auto place = [&](const std::string& text, std::size_t at) {
        if (at + text.size() > dates.size()) at = dates.size() - std::min(dates.size(), text.size());
        const std::size_t from = at > 0 ? at - 1 : 0, to = std::min(dates.size(), at + text.size() + 1);
        for (std::size_t i = from; i < to; ++i) {
            if (dates[i] != ' ') return false;
        }
        dates.replace(at, text.size(), text);
        return true;
    };
    place(points.front().date, offset);
    place(points.back().date, dates.size() - points.back().date.size());
    if (split > 0 && split < n) {
        const auto at = std::find_if(columns.begin(), columns.end(), [&](std::size_t i) { return i >= split; });
        place(points[split].date, offset + static_cast<std::size_t>(at - columns.begin()));
    }
    screen << dim(dates) << '\n';
    if (split < n) {
        screen << std::string(offset, ' ') << cyan("█") << " history   " << yellow("█") << " forecast\n";
    }
}

} // namespace stocknet::ui::style
