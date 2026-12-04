#include "ui/ui.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <vector>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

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
    if (!range) style::fail(screen, "Invalid date range.");
    return range;
}

// Background colour for a correlation: greens for moving together, reds for opposite.
const char* heat(double value) {
    if (value >= 0.7) return "97;48;5;22";
    if (value >= 0.4) return "97;48;5;28";
    if (value >= 0.1) return "30;48;5;114";
    if (value > -0.1) return "30;48;5;250";
    if (value > -0.4) return "30;48;5;217";
    return "97;48;5;124";
}

std::string describe_beta(const std::optional<double>& beta) {
    if (!beta) return "";
    if (*beta > 1.1) return style::yellow("swings more than the market");
    if (*beta < 0.9) return style::cyan("steadier than the market");
    return style::dim("moves with the market");
}

void print_fancy_report(const db::StatsReport& report, std::ostream& screen) {
    style::heading(screen, "Statistics", report.range.start + " to " + report.range.end);
    if (report.stocks.empty()) {
        style::info(screen, "No stocks to analyse.");
        return;
    }

    std::size_t cached = 0;
    style::Table table{{"Symbol", "Shares", "CoV", "Beta", "", "Source"}, {false, true, true, true, false, false}, {}, {}};
    std::vector<std::string> symbols;
    for (const auto& row : report.stocks) {
        if (row.from_cache) ++cached;
        symbols.push_back(row.symbol);
        table.rows.push_back({style::bold(row.symbol), std::to_string(row.shares), format_stat(row.cov, 4),
                              format_stat(row.beta, 4), describe_beta(row.beta),
                              row.from_cache ? style::green("cached") : style::yellow("computed now")});
    }
    table.print(screen);
    screen << style::dim("  CoV  = spread of the closing price relative to its average (higher = more volatile)\n"
                         "  Beta = how strongly daily returns follow the market's (1 = in step)\n");

    const std::size_t n = symbols.size();
    std::vector<std::optional<double>> covariance(n * n), correlation(n * n);
    std::size_t pair_count = 0, pairs_cached = 0;
    for (const auto& pair : report.pairs) {
        const auto a = static_cast<std::size_t>(std::find(symbols.begin(), symbols.end(), pair.symbol_a) - symbols.begin());
        const auto b = static_cast<std::size_t>(std::find(symbols.begin(), symbols.end(), pair.symbol_b) - symbols.begin());
        if (a >= n || b >= n) continue;
        covariance[a * n + b] = covariance[b * n + a] = pair.covariance;
        correlation[a * n + b] = correlation[b * n + a] = pair.correlation;
        if (a != b) {
            ++pair_count;
            if (pair.from_cache) ++pairs_cached;
        }
    }

    constexpr std::size_t kCell = 8;
    style::heading(screen, "Correlation of daily returns", "1 = move together, 0 = unrelated, -1 = opposite");
    screen << std::string(kCell, ' ');
    for (const auto& symbol : symbols) screen << style::bold(style::pad(symbol, kCell, true));
    screen << '\n';
    for (std::size_t i = 0; i < n; ++i) {
        screen << style::bold(style::pad(symbols[i], kCell, false));
        for (std::size_t j = 0; j < n; ++j) {
            const auto& value = correlation[i * n + j];
            const std::string text = style::pad(format_stat(value, 2) + " ", kCell, true);
            screen << (!value ? style::dim(text) : i == j ? style::paint("2;48;5;238", text) : style::paint(heat(*value), text));
        }
        screen << '\n';
    }
    screen << std::string(kCell, ' ') << style::paint(heat(0.8), " strong + ") << style::paint(heat(0.5), " some + ")
           << style::paint(heat(0.2), " weak + ") << style::paint(heat(0), " none ")
           << style::paint(heat(-0.2), " weak - ") << style::paint(heat(-0.5), " strong - ") << '\n';

    style::heading(screen, "Covariance of daily returns");
    style::Table matrix;
    matrix.headers.push_back("");
    matrix.right.push_back(false);
    for (const auto& symbol : symbols) {
        matrix.headers.push_back(symbol);
        matrix.right.push_back(true);
    }
    for (std::size_t i = 0; i < n; ++i) {
        std::vector<std::string> row{style::bold(symbols[i])};
        for (std::size_t j = 0; j < n; ++j) row.push_back(format_stat(covariance[i * n + j], -3));
        matrix.rows.push_back(row);
    }
    matrix.print(screen);

    const std::string summary = std::to_string(cached) + "/" + std::to_string(n) + " stock stats and " +
                                std::to_string(pairs_cached) + "/" + std::to_string(pair_count) +
                                " pair stats were already cached.";
    if (cached == n && pairs_cached == pair_count) {
        style::ok(screen, "Cache: " + summary + " Nothing was recomputed.");
    } else {
        style::info(screen, "Cache: " + summary + " The rest were computed now and saved for next time.");
    }
}

void print_report(const db::StatsReport& report, std::ostream& screen) {
    if (style::fancy()) {
        print_fancy_report(report, screen);
        return;
    }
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

// The last year of closes with the forecast drawn after it, then a sample of values.
void print_fancy_prediction(pqxx::connection& database, const std::string& symbol,
                            const std::vector<db::Prediction>& predictions, std::ostream& screen) {
    std::vector<style::ChartPoint> chart;
    for (const auto& point : db::price_history(database, symbol, "year")) {
        chart.push_back({point.trade_date, std::stod(point.close)});
    }
    const std::size_t split = chart.size();
    for (const auto& row : predictions) chart.push_back({row.trade_date, std::stod(row.predicted_close)});

    style::heading(screen, symbol + " forecast",
                   "straight-line trend fitted to the last year, next " + std::to_string(predictions.size()) +
                       " trading days");
    style::area_chart(screen, chart, split);

    const double end = chart.back().value;
    if (split > 0) {
        const double start = chart[split - 1].value;
        screen << "  Last close " << style::bold(style::price(std::to_string(start))) << " on " << chart[split - 1].date
               << "  ->  predicted " << style::bold(style::price(std::to_string(end))) << " on " << chart.back().date
               << "  (" << style::percent_change((end - start) / start) << ")\n";
    }

    const std::size_t shown = std::min<std::size_t>(predictions.size(), 10);
    style::Table table{{"Date", "Predicted close"}, {false, true}, {}, {}};
    for (std::size_t i = 0; i < shown; ++i) {
        const auto& row = predictions[shown == predictions.size() ? i : (i + 1) * predictions.size() / shown - 1];
        table.rows.push_back({row.trade_date, style::price(row.predicted_close)});
    }
    table.print(screen);
    if (shown < predictions.size()) {
        screen << style::dim("  (" + std::to_string(shown) + " of " + std::to_string(predictions.size()) +
                             " days shown, evenly spaced)\n");
    }
    screen << style::dim("  A trend line, not a guarantee: it ignores news, earnings and volatility.\n");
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
    case db::PriceWriteStatus::Inserted: style::ok(screen, "Price recorded."); break;
    case db::PriceWriteStatus::Updated: style::ok(screen, "Price updated."); break;
    case db::PriceWriteStatus::HistoricalReadOnly: style::fail(screen, "Historical data for that date is read-only."); break;
    case db::PriceWriteStatus::Invalid: style::fail(screen, "Invalid price data."); break;
    }
}

void show_history(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const std::string period = input::trim(prompt_line("Period (week/month/quarter/year/5years): ", input, screen));
    const auto points = db::price_history(database, symbol, period);
    if (points.empty()) {
        style::fail(screen, "No price data (check the symbol and period).");
        return;
    }

    if (style::fancy()) {
        std::vector<style::ChartPoint> chart;
        for (const auto& point : points) chart.push_back({point.trade_date, std::stod(point.close)});
        const auto [low, high] = std::minmax_element(
            chart.begin(), chart.end(), [](const auto& a, const auto& b) { return a.value < b.value; });
        const double first = chart.front().value, last = chart.back().value;
        style::heading(screen, symbol + " closing prices",
                       points.front().trade_date + " to " + points.back().trade_date + ", " +
                           std::to_string(points.size()) + " trading days");
        style::area_chart(screen, chart, chart.size());
        screen << "  First " << style::price(std::to_string(first)) << "   Last " << style::bold(style::price(std::to_string(last)))
               << "   Low " << style::price(std::to_string(low->value)) << "   High "
               << style::price(std::to_string(high->value)) << "   Change " << style::percent_change((last - first) / first)
               << '\n';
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
        style::fail(screen, "Days must be between 1 and 365.");
        return;
    }

    const auto predictions = db::predict_prices(database, symbol, *days);
    if (predictions.empty()) {
        style::fail(screen, "Not enough price data to predict " + symbol + ".");
        return;
    }

    if (style::fancy()) {
        print_fancy_prediction(database, symbol, predictions, screen);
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

    const auto number = pick_portfolio(database, login, "Portfolio ID: ", input, screen);
    if (!number) return;
    const auto range = prompt_range(database, input, screen);
    if (!range) return;

    const auto report = db::portfolio_stats(database, *login.username, *number, *range);
    if (!report) {
        style::fail(screen, "Portfolio not found or not owned by you.");
        return;
    }
    print_report(*report, screen);
}

void list_stats(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Accessible, input, screen);
    if (!number) return;
    const auto range = prompt_range(database, input, screen);
    if (!range) return;

    const auto report = db::list_stats(database, *login.username, *number, *range);
    if (!report) {
        style::fail(screen, "List not found or not accessible to you.");
        return;
    }
    print_report(*report, screen);
}

} // namespace stocknet::ui::stocks
