#include "ui/ui.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <vector>

#include "db/db.hpp"
#include "ui/input.hpp"

namespace stocknet::ui::stocks {

namespace {

constexpr std::size_t kChartRows = 40;
constexpr int kBarWidth = 50;

struct ChartPoint {
    std::string label;
    double value;
};

void print_chart(const std::vector<ChartPoint>& points, std::ostream& screen) {
    if (points.empty()) return;

    std::vector<ChartPoint> rows;
    if (points.size() <= kChartRows) {
        rows = points;
    } else {
        for (std::size_t bucket = 0; bucket < kChartRows; ++bucket) {
            const std::size_t last = (bucket + 1) * points.size() / kChartRows - 1;
            rows.push_back(points[last]);
        }
    }

    const auto [low_it, high_it] = std::minmax_element(
        rows.begin(), rows.end(), [](const ChartPoint& a, const ChartPoint& b) { return a.value < b.value; });
    const double low = low_it->value;
    const double span = high_it->value - low;

    for (const auto& row : rows) {
        const int length = span > 0 ? 1 + static_cast<int>((row.value - low) / span * (kBarWidth - 1)) : kBarWidth / 2;
        screen << row.label << ' ' << std::right << std::setw(11) << std::fixed << std::setprecision(2)
               << row.value << " |" << std::string(static_cast<std::size_t>(length), '#') << '\n';
    }
    screen.unsetf(std::ios::floatfield);
}

// Negative precision: scientific notation.
std::string format_stat(const std::optional<double>& value, int precision) {
    if (!value) return "n/a";
    std::ostringstream text;
    if (precision < 0) {
        text << std::scientific << std::setprecision(-precision) << *value;
    } else {
        text << std::fixed << std::setprecision(precision) << *value;
    }
    return text.str();
}

std::optional<db::DateRange> prompt_range(pqxx::connection& database, std::istream& input, std::ostream& screen) {
    const std::string start = input::trim(prompt_line("Start date YYYY-MM-DD (blank = earliest): ", input, screen));
    const std::string end = input::trim(prompt_line("End date YYYY-MM-DD (blank = latest): ", input, screen));
    auto range = db::resolve_date_range(database, start, end);
    if (!range) screen << "Invalid date range.\n";
    return range;
}

void print_report(const db::StatsReport& report, std::ostream& screen) {
    screen << "Stats for " << report.range.start << " to " << report.range.end << ":\n";
    if (report.stocks.empty()) {
        screen << "No stocks to analyse.\n";
        return;
    }

    std::size_t cached = 0;
    screen << std::left << std::setw(8) << "Symbol" << std::right << std::setw(10) << "Shares"
           << std::setw(12) << "CoV" << std::setw(12) << "Beta" << '\n';
    for (const auto& row : report.stocks) {
        if (row.from_cache) ++cached;
        screen << std::left << std::setw(8) << row.symbol << std::right << std::setw(10) << row.shares
               << std::setw(12) << format_stat(row.cov, 4) << std::setw(12) << format_stat(row.beta, 4) << '\n';
    }

    std::vector<std::string> symbols;
    for (const auto& row : report.stocks) symbols.push_back(row.symbol);
    const std::size_t n = symbols.size();
    auto index_of = [&](const std::string& symbol) {
        return static_cast<std::size_t>(std::find(symbols.begin(), symbols.end(), symbol) - symbols.begin());
    };
    std::vector<std::optional<double>> covariance(n * n), correlation(n * n);
    std::size_t pair_count = 0, pairs_cached = 0;
    for (const auto& pair : report.pairs) {
        const std::size_t a = index_of(pair.symbol_a), b = index_of(pair.symbol_b);
        if (a >= n || b >= n) continue;
        covariance[a * n + b] = covariance[b * n + a] = pair.covariance;
        correlation[a * n + b] = correlation[b * n + a] = pair.correlation;
        if (a != b) {
            ++pair_count;
            if (pair.from_cache) ++pairs_cached;
        }
    }

    auto print_matrix = [&](const char* title, const std::vector<std::optional<double>>& cells, int precision) {
        screen << title << ":\n" << std::setw(8) << "";
        for (const auto& symbol : symbols) screen << std::setw(12) << symbol;
        screen << '\n';
        for (std::size_t i = 0; i < n; ++i) {
            screen << std::left << std::setw(8) << symbols[i] << std::right;
            for (std::size_t j = 0; j < n; ++j) screen << std::setw(12) << format_stat(cells[i * n + j], precision);
            screen << '\n';
        }
    };
    print_matrix("Covariance of daily returns", covariance, -3);
    print_matrix("Correlation of daily returns", correlation, 4);

    screen << "Cache: " << cached << '/' << n << " stock stats and " << pairs_cached << '/' << pair_count
           << " pair stats were already cached.\n";
}

} // namespace

void record_price(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const std::string date = input::trim(prompt_line("Date YYYY-MM-DD: ", input, screen));
    const std::string open = input::trim(prompt_line("Open (blank = none): ", input, screen));
    const std::string high = input::trim(prompt_line("High (blank = none): ", input, screen));
    const std::string low = input::trim(prompt_line("Low (blank = none): ", input, screen));
    const std::string close = input::trim(prompt_line("Close: ", input, screen));
    const std::string volume = input::trim(prompt_line("Volume (blank = none): ", input, screen));

    switch (db::record_daily_price(database, symbol, date, open, high, low, close, volume)) {
    case db::PriceWriteStatus::Inserted: screen << "Price recorded.\n"; break;
    case db::PriceWriteStatus::Updated: screen << "Price updated.\n"; break;
    case db::PriceWriteStatus::HistoricalReadOnly: screen << "Historical data for that date is read-only.\n"; break;
    case db::PriceWriteStatus::Invalid: screen << "Invalid price data.\n"; break;
    }
}

void show_history(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const std::string period = input::trim(prompt_line("Period (week/month/quarter/year/5years): ", input, screen));
    const auto points = db::price_history(database, symbol, period);
    if (points.empty()) {
        screen << "No price data (check the symbol and period).\n";
        return;
    }

    std::vector<ChartPoint> chart;
    chart.reserve(points.size());
    for (const auto& point : points) chart.push_back({point.trade_date, std::stod(point.close)});

    const double first = chart.front().value, last = chart.back().value;
    const auto [low, high] = std::minmax_element(
        chart.begin(), chart.end(), [](const ChartPoint& a, const ChartPoint& b) { return a.value < b.value; });
    screen << symbol << " closes, " << points.front().trade_date << " to " << points.back().trade_date
           << " (" << points.size() << " trading days)\n";
    print_chart(chart, screen);
    screen << std::fixed << std::setprecision(2)
           << "First " << first << ", last " << last << ", low " << low->value << ", high " << high->value
           << ", change " << (last - first) / first * 100.0 << "%\n";
    screen.unsetf(std::ios::floatfield);
}

void predict(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const auto days = input::parse_positive_int(input::trim(prompt_line("Trading days ahead (1-365): ", input, screen)));
    if (!days || *days > 365) {
        screen << "Days must be between 1 and 365.\n";
        return;
    }

    const auto predictions = db::predict_prices(database, symbol, *days);
    if (predictions.empty()) {
        screen << "Not enough price data to predict " << symbol << ".\n";
        return;
    }

    std::vector<ChartPoint> chart;
    chart.reserve(predictions.size());
    for (const auto& row : predictions) chart.push_back({row.trade_date, std::stod(row.predicted_close)});
    screen << "Predicted " << symbol << " closes (linear trend over the last year of data):\n";
    print_chart(chart, screen);
}

void portfolio_stats(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = input::parse_int(input::trim(prompt_line("Portfolio ID: ", input, screen)));
    if (!number) {
        screen << "Invalid portfolio ID.\n";
        return;
    }
    const auto range = prompt_range(database, input, screen);
    if (!range) return;

    const auto report = db::portfolio_stats(database, *login.username, *number, *range);
    if (!report) {
        screen << "Portfolio not found or not owned by you.\n";
        return;
    }
    print_report(*report, screen);
}

void list_stats(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = input::parse_int(input::trim(prompt_line("List ID: ", input, screen)));
    if (!number) {
        screen << "Invalid list ID.\n";
        return;
    }
    const auto range = prompt_range(database, input, screen);
    if (!range) return;

    const auto report = db::list_stats(database, *login.username, *number, *range);
    if (!report) {
        screen << "List not found or not accessible to you.\n";
        return;
    }
    print_report(*report, screen);
}

} // namespace stocknet::ui::stocks
