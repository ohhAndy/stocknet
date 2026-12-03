#include "db/db.hpp"

#include <map>

namespace stocknet::db {

namespace {

template <typename Field>
std::string text_or_empty(const Field& field) {
    return field.is_null() ? std::string{} : field.template as<std::string>();
}

std::optional<std::string> null_if_empty(const std::string& text) {
    if (text.empty()) return std::nullopt;
    return text;
}

template <typename Field>
std::optional<double> optional_double(const Field& field) {
    if (field.is_null()) return std::nullopt;
    return field.template as<double>();
}

// symbols_sql: a query returning (symbol, shares), with $1 as its parameter.
// source_id fills $1: the portfolio id or list id the symbols come from.
StatsReport build_report(pqxx::work& action,
                         const std::string& symbols_sql,
                         int source_id,
                         const DateRange& range) {
    StatsReport report;
    report.range = range;

    const std::string array_sql =
        "ARRAY(SELECT s.symbol FROM (" + symbols_sql + ") s)::varchar[]";

    const pqxx::result stocks = action.exec_params(
        "SELECT s.symbol, i.shares, s.cov, s.beta, s.from_cache "
        "FROM get_stock_stats(" + array_sql + ", $2::date, $3::date) s "
        "JOIN (" + symbols_sql + ") i ON i.symbol = s.symbol "
        "ORDER BY s.symbol",
        source_id,
        range.start,
        range.end);
    for (const auto& row : stocks) {
        report.stocks.push_back(StockStatRow{
            row["symbol"].as<std::string>(),
            row["shares"].as<int>(),
            optional_double(row["cov"]),
            optional_double(row["beta"]),
            row["from_cache"].as<bool>()
        });
    }

    const pqxx::result pairs = action.exec_params(
        "SELECT symbol_a, symbol_b, covariance, correlation, from_cache "
        "FROM get_pair_stats(" + array_sql + ", $2::date, $3::date)",
        source_id,
        range.start,
        range.end);
    for (const auto& row : pairs) {
        report.pairs.push_back(PairStatRow{
            row["symbol_a"].as<std::string>(),
            row["symbol_b"].as<std::string>(),
            optional_double(row["covariance"]),
            optional_double(row["correlation"]),
            row["from_cache"].as<bool>()
        });
    }
    return report;
}

} // namespace

PriceWriteStatus record_daily_price(pqxx::connection& database,
                                    const std::string& symbol,
                                    const std::string& trade_date,
                                    const std::string& open,
                                    const std::string& high,
                                    const std::string& low,
                                    const std::string& close,
                                    const std::string& volume) {
    if (symbol.empty() || symbol.size() > 10 || trade_date.empty() || close.empty()) {
        return PriceWriteStatus::Invalid;
    }
    pqxx::work action{database};
    try {
        action.exec_params(
            "INSERT INTO Stocks (symbol) VALUES ($1) ON CONFLICT DO NOTHING",
            symbol);

        // No row returned means a historical row blocked the update.
        const pqxx::result result = action.exec_params(
            "INSERT INTO DailyPrices "
            "  (symbol, trade_date, open, high, low, close, volume, is_historical) "
            "VALUES ($1, $2::date, $3::numeric, $4::numeric, $5::numeric, "
            "        $6::numeric, $7::bigint, FALSE) "
            "ON CONFLICT (symbol, trade_date) DO UPDATE "
            "  SET open = EXCLUDED.open, high = EXCLUDED.high, low = EXCLUDED.low, "
            "      close = EXCLUDED.close, volume = EXCLUDED.volume "
            "  WHERE NOT DailyPrices.is_historical "
            "RETURNING (xmax = 0) AS inserted",
            symbol,
            trade_date,
            null_if_empty(open),
            null_if_empty(high),
            null_if_empty(low),
            close,
            null_if_empty(volume));
        if (result.empty()) return PriceWriteStatus::HistoricalReadOnly;
        const bool inserted = result[0]["inserted"].as<bool>();
        action.commit();
        return inserted ? PriceWriteStatus::Inserted : PriceWriteStatus::Updated;
    } catch (const pqxx::data_exception&) {
        return PriceWriteStatus::Invalid;
    } catch (const pqxx::integrity_constraint_violation&) {
        return PriceWriteStatus::Invalid;
    }
}

std::vector<PricePoint> price_history(pqxx::connection& database,
                                      const std::string& symbol,
                                      const std::string& period) {
    static const std::map<std::string, std::string> kPeriods{
        {"week", "7 days"},
        {"month", "1 month"},
        {"quarter", "3 months"},
        {"year", "1 year"},
        {"5years", "5 years"},
    };
    const auto found = kPeriods.find(period);
    if (found == kPeriods.end()) return {};

    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT trade_date::text AS trade_date, open::text AS open, high::text AS high, "
        "       low::text AS low, close::text AS close, volume::text AS volume "
        "FROM DailyPrices "
        "WHERE symbol = $1 "
        "  AND trade_date > ("
        "    (SELECT max(trade_date) FROM DailyPrices WHERE symbol = $1) - $2::interval"
        "  )::date "
        "ORDER BY trade_date",
        symbol,
        found->second);

    std::vector<PricePoint> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(PricePoint{
            row["trade_date"].as<std::string>(),
            text_or_empty(row["open"]),
            text_or_empty(row["high"]),
            text_or_empty(row["low"]),
            row["close"].as<std::string>(),
            text_or_empty(row["volume"])
        });
    }
    return items;
}

std::vector<Prediction> predict_prices(pqxx::connection& database,
                                       const std::string& symbol,
                                       int days_ahead) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT trade_date::text AS trade_date, predicted_close::text AS predicted_close "
        "FROM predict_prices($1, $2)",
        symbol,
        days_ahead);

    std::vector<Prediction> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(Prediction{
            row["trade_date"].as<std::string>(),
            row["predicted_close"].as<std::string>()
        });
    }
    return items;
}

std::optional<DateRange> resolve_date_range(pqxx::connection& database,
                                            const std::string& start_text,
                                            const std::string& end_text) {
    pqxx::read_transaction action{database};
    try {
        const pqxx::result result = action.exec_params(
            "SELECT s::text AS start_date, e::text AS end_date, s <= e AS ordered "
            "FROM (SELECT coalesce($1::date, (SELECT min(trade_date) FROM DailyPrices)) AS s, "
            "             coalesce($2::date, (SELECT max(trade_date) FROM DailyPrices)) AS e) x",
            null_if_empty(start_text),
            null_if_empty(end_text));
        const auto row = result[0];
        if (row["start_date"].is_null() || row["end_date"].is_null()) return std::nullopt;
        if (!row["ordered"].as<bool>()) return std::nullopt;
        return DateRange{row["start_date"].as<std::string>(), row["end_date"].as<std::string>()};
    } catch (const pqxx::data_exception&) {
        return std::nullopt;
    }
}

std::optional<StatsReport> portfolio_stats(pqxx::connection& database,
                                           const std::string& owner,
                                           int portfolio_number,
                                           const DateRange& range) {
    pqxx::work action{database};
    const pqxx::result owned = action.exec_params(
        "SELECT 1 FROM Portfolios WHERE portfolio_id = $1 AND owner_username = $2",
        portfolio_number,
        owner);
    if (owned.empty()) return std::nullopt;

    StatsReport report = build_report(
        action,
        "SELECT symbol, shares FROM HoldsStock WHERE portfolio_id = $1",
        portfolio_number,
        range);
    action.commit();
    return report;
}

std::optional<StatsReport> list_stats(pqxx::connection& database,
                                      const std::string& viewer,
                                      int list_number,
                                      const DateRange& range) {
    pqxx::work action{database};
    const pqxx::result access = action.exec_params(
        "SELECT can_user_access_list($1, $2) AS ok",
        list_number,
        viewer);
    if (!access[0]["ok"].as<bool>()) return std::nullopt;

    StatsReport report = build_report(
        action,
        "SELECT symbol, shares FROM ListItems WHERE list_id = $1",
        list_number,
        range);
    action.commit();
    return report;
}

} // namespace stocknet::db
