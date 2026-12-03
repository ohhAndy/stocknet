#include "db/db.hpp"

#include <regex>

namespace stocknet::db {

namespace {

bool valid_amount(const std::string& text) {
    static const std::regex pattern{R"(^[0-9]{1,12}(\.[0-9]{1,2})?$)"};
    if (!std::regex_match(text, pattern)) return false;
    return text.find_first_not_of("0.") != std::string::npos;
}

template <typename Field>
std::string text_or_empty(const Field& field) {
    return field.is_null() ? std::string{} : field.template as<std::string>();
}

constexpr const char* kLatestPriceLateral =
    "LEFT JOIN LATERAL ("
    "  SELECT d.close, d.trade_date FROM DailyPrices d "
    "  WHERE d.symbol = $3 ORDER BY d.trade_date DESC LIMIT 1"
    ") lp ON TRUE ";

} // namespace

std::optional<int> create_portfolio(pqxx::connection& database,
                                    const std::string& owner,
                                    const std::string& name) {
    if (name.empty()) return std::nullopt;
    pqxx::work action{database};
    try {
        const pqxx::result result = action.exec_params(
            "INSERT INTO Portfolios (owner_username, name) VALUES ($1, $2) "
            "RETURNING portfolio_id",
            owner,
            name);
        action.commit();
        return result[0]["portfolio_id"].as<int>();
    } catch (const pqxx::sql_error&) {
        return std::nullopt;
    }
}

std::vector<PortfolioRow> list_portfolios(pqxx::connection& database,
                                          const std::string& owner) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT p.portfolio_id, p.name, p.cash::text AS cash, "
        "       round(coalesce(sum(h.shares * lp.close), 0), 2)::text AS stock_value, "
        "       (p.cash + round(coalesce(sum(h.shares * lp.close), 0), 2))::text AS total_value "
        "FROM Portfolios p "
        "LEFT JOIN HoldsStock h ON h.portfolio_id = p.portfolio_id "
        "LEFT JOIN LATERAL ("
        "  SELECT d.close FROM DailyPrices d "
        "  WHERE d.symbol = h.symbol ORDER BY d.trade_date DESC LIMIT 1"
        ") lp ON TRUE "
        "WHERE p.owner_username = $1 "
        "GROUP BY p.portfolio_id "
        "ORDER BY p.name",
        owner);

    std::vector<PortfolioRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(PortfolioRow{
            row["portfolio_id"].as<int>(),
            row["name"].as<std::string>(),
            row["cash"].as<std::string>(),
            row["stock_value"].as<std::string>(),
            row["total_value"].as<std::string>()
        });
    }
    return items;
}

std::optional<std::vector<HoldingRow>> get_holdings(pqxx::connection& database,
                                                    const std::string& owner,
                                                    int portfolio_number) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT h.symbol, h.shares, lp.close::text AS last_close, "
        "       lp.trade_date::text AS last_date, "
        "       round(h.shares * lp.close, 2)::text AS market_value "
        "FROM Portfolios p "
        "LEFT JOIN HoldsStock h ON h.portfolio_id = p.portfolio_id "
        "LEFT JOIN LATERAL ("
        "  SELECT d.close, d.trade_date FROM DailyPrices d "
        "  WHERE d.symbol = h.symbol ORDER BY d.trade_date DESC LIMIT 1"
        ") lp ON TRUE "
        "WHERE p.portfolio_id = $1 AND p.owner_username = $2 "
        "ORDER BY h.symbol",
        portfolio_number,
        owner);
    if (result.empty()) return std::nullopt;

    std::vector<HoldingRow> items;
    for (const auto& row : result) {
        if (row["symbol"].is_null()) continue;
        items.push_back(HoldingRow{
            row["symbol"].as<std::string>(),
            row["shares"].as<int>(),
            text_or_empty(row["last_close"]),
            text_or_empty(row["last_date"]),
            text_or_empty(row["market_value"])
        });
    }
    return items;
}

TxStatus deposit_cash(pqxx::connection& database,
                      const std::string& owner,
                      int portfolio_number,
                      const std::string& amount) {
    if (!valid_amount(amount)) return TxStatus::InvalidAmount;
    pqxx::work action{database};
    try {
        const pqxx::result result = action.exec_params(
            "WITH p AS ("
            "  UPDATE Portfolios SET cash = cash + $3::numeric "
            "  WHERE portfolio_id = $1 AND owner_username = $2 "
            "  RETURNING portfolio_id"
            "), th AS ("
            "  INSERT INTO TransactionHistory (portfolio_id, kind) "
            "  SELECT portfolio_id, 'CASH' FROM p RETURNING transaction_id"
            ") "
            "INSERT INTO CashMovement (transaction_id, movement, amount) "
            "SELECT transaction_id, 'DEPOSIT', $3::numeric FROM th",
            portfolio_number,
            owner,
            amount);
        if (result.affected_rows() != 1) return TxStatus::NotFound;
        action.commit();
        return TxStatus::Ok;
    } catch (const pqxx::data_exception&) {
        return TxStatus::InvalidAmount;
    }
}

TxStatus withdraw_cash(pqxx::connection& database,
                       const std::string& owner,
                       int portfolio_number,
                       const std::string& amount) {
    if (!valid_amount(amount)) return TxStatus::InvalidAmount;
    pqxx::work action{database};
    const pqxx::result locked = action.exec_params(
        "SELECT cash >= $3::numeric AS enough FROM Portfolios "
        "WHERE portfolio_id = $1 AND owner_username = $2 FOR UPDATE",
        portfolio_number,
        owner,
        amount);
    if (locked.empty()) return TxStatus::NotFound;
    if (!locked[0]["enough"].as<bool>()) return TxStatus::InsufficientCash;

    action.exec_params(
        "WITH p AS ("
        "  UPDATE Portfolios SET cash = cash - $2::numeric "
        "  WHERE portfolio_id = $1 RETURNING portfolio_id"
        "), th AS ("
        "  INSERT INTO TransactionHistory (portfolio_id, kind) "
        "  SELECT portfolio_id, 'CASH' FROM p RETURNING transaction_id"
        ") "
        "INSERT INTO CashMovement (transaction_id, movement, amount) "
        "SELECT transaction_id, 'WITHDRAWAL', $2::numeric FROM th",
        portfolio_number,
        amount);
    action.commit();
    return TxStatus::Ok;
}

TxStatus transfer_cash(pqxx::connection& database,
                       const std::string& owner,
                       int from_number,
                       int to_number,
                       const std::string& amount) {
    if (from_number == to_number) return TxStatus::SamePortfolio;
    if (!valid_amount(amount)) return TxStatus::InvalidAmount;
    pqxx::work action{database};
    try {
        // Lock in id order to avoid deadlocks.
        const pqxx::result locked = action.exec_params(
            "SELECT portfolio_id, cash >= $4::numeric AS enough FROM Portfolios "
            "WHERE portfolio_id IN ($1, $2) AND owner_username = $3 "
            "ORDER BY portfolio_id FOR UPDATE",
            from_number,
            to_number,
            owner,
            amount);
        if (locked.size() != 2) return TxStatus::NotFound;
        for (const auto& row : locked) {
            if (row["portfolio_id"].as<int>() == from_number && !row["enough"].as<bool>()) {
                return TxStatus::InsufficientCash;
            }
        }

        action.exec_params(
            "WITH moved AS ("
            "  UPDATE Portfolios "
            "  SET cash = cash + CASE WHEN portfolio_id = $1 THEN -$3::numeric ELSE $3::numeric END "
            "  WHERE portfolio_id IN ($1, $2) RETURNING portfolio_id"
            "), th AS ("
            "  INSERT INTO TransactionHistory (portfolio_id, kind) "
            "  SELECT $1, 'CASH' WHERE (SELECT count(*) FROM moved) = 2 "
            "  RETURNING transaction_id"
            ") "
            "INSERT INTO CashMovement (transaction_id, movement, amount, destination_portfolio_id) "
            "SELECT transaction_id, 'TRANSFER', $3::numeric, $2 FROM th",
            from_number,
            to_number,
            amount);
        action.commit();
        return TxStatus::Ok;
    } catch (const pqxx::data_exception&) {
        return TxStatus::InvalidAmount;
    }
}

TradeResult buy_stock(pqxx::connection& database,
                      const std::string& owner,
                      int portfolio_number,
                      const std::string& symbol,
                      int quantity) {
    if (quantity <= 0) return {TxStatus::InvalidAmount, {}, {}, {}};
    pqxx::work action{database};
    try {
        const pqxx::result locked = action.exec_params(
            std::string{
            "SELECT EXISTS (SELECT 1 FROM Stocks WHERE symbol = $3) AS known, "
            "       lp.close::text AS price, lp.trade_date::text AS price_date, "
            "       round($4::int * lp.close, 2)::text AS total, "
            "       p.cash >= round($4::int * lp.close, 2) AS enough "
            "FROM Portfolios p "} + kLatestPriceLateral +
            "WHERE p.portfolio_id = $1 AND p.owner_username = $2 "
            "FOR UPDATE OF p",
            portfolio_number,
            owner,
            symbol,
            quantity);
        if (locked.empty()) return {TxStatus::NotFound, {}, {}, {}};
        const auto row = locked[0];
        if (!row["known"].as<bool>()) return {TxStatus::UnknownSymbol, {}, {}, {}};
        if (row["price"].is_null()) return {TxStatus::NoPrice, {}, {}, {}};
        if (!row["enough"].as<bool>()) return {TxStatus::InsufficientCash, {}, {}, {}};

        const std::string price = row["price"].as<std::string>();
        const std::string total = row["total"].as<std::string>();

        action.exec_params(
            "WITH p AS ("
            "  UPDATE Portfolios SET cash = cash - $5::numeric "
            "  WHERE portfolio_id = $1 RETURNING portfolio_id"
            "), h AS ("
            "  INSERT INTO HoldsStock (portfolio_id, symbol, shares) "
            "  SELECT portfolio_id, $2, $3 FROM p "
            "  ON CONFLICT (portfolio_id, symbol) "
            "  DO UPDATE SET shares = HoldsStock.shares + EXCLUDED.shares "
            "  RETURNING portfolio_id"
            "), th AS ("
            "  INSERT INTO TransactionHistory (portfolio_id, kind) "
            "  SELECT portfolio_id, 'TRADE' FROM h RETURNING transaction_id"
            ") "
            "INSERT INTO Trade (transaction_id, symbol, side, quantity, execution_price) "
            "SELECT transaction_id, $2, 'BUY', $3, $4::numeric FROM th",
            portfolio_number,
            symbol,
            quantity,
            price,
            total);
        action.commit();
        return {TxStatus::Ok, price, total, row["price_date"].as<std::string>()};
    } catch (const pqxx::data_exception&) {
        return {TxStatus::InvalidAmount, {}, {}, {}};
    }
}

TradeResult sell_stock(pqxx::connection& database,
                       const std::string& owner,
                       int portfolio_number,
                       const std::string& symbol,
                       int quantity) {
    if (quantity <= 0) return {TxStatus::InvalidAmount, {}, {}, {}};
    pqxx::work action{database};
    try {
        const pqxx::result locked = action.exec_params(
            std::string{
            "SELECT h.shares, "
            "       lp.close::text AS price, lp.trade_date::text AS price_date, "
            "       round($4::int * lp.close, 2)::text AS total "
            "FROM Portfolios p "
            "LEFT JOIN HoldsStock h ON h.portfolio_id = p.portfolio_id AND h.symbol = $3 "}
            + kLatestPriceLateral +
            "WHERE p.portfolio_id = $1 AND p.owner_username = $2 "
            "FOR UPDATE OF p",
            portfolio_number,
            owner,
            symbol,
            quantity);
        if (locked.empty()) return {TxStatus::NotFound, {}, {}, {}};
        const auto row = locked[0];
        if (row["shares"].is_null() || row["shares"].as<int>() < quantity) {
            return {TxStatus::InsufficientShares, {}, {}, {}};
        }
        if (row["price"].is_null()) return {TxStatus::NoPrice, {}, {}, {}};

        const std::string price = row["price"].as<std::string>();
        const std::string total = row["total"].as<std::string>();

        // A full sale deletes the holding (shares must stay > 0).
        action.exec_params(
            "WITH p AS ("
            "  UPDATE Portfolios SET cash = cash + $5::numeric "
            "  WHERE portfolio_id = $1 RETURNING portfolio_id"
            "), dec AS ("
            "  UPDATE HoldsStock SET shares = shares - $3 "
            "  WHERE portfolio_id = $1 AND symbol = $2 AND shares > $3 "
            "  RETURNING portfolio_id"
            "), del AS ("
            "  DELETE FROM HoldsStock "
            "  WHERE portfolio_id = $1 AND symbol = $2 AND shares = $3 "
            "  RETURNING portfolio_id"
            "), th AS ("
            "  INSERT INTO TransactionHistory (portfolio_id, kind) "
            "  SELECT portfolio_id, 'TRADE' FROM p RETURNING transaction_id"
            ") "
            "INSERT INTO Trade (transaction_id, symbol, side, quantity, execution_price) "
            "SELECT transaction_id, $2, 'SELL', $3, $4::numeric FROM th",
            portfolio_number,
            symbol,
            quantity,
            price,
            total);
        action.commit();
        return {TxStatus::Ok, price, total, row["price_date"].as<std::string>()};
    } catch (const pqxx::data_exception&) {
        return {TxStatus::InvalidAmount, {}, {}, {}};
    }
}

std::optional<std::vector<TransactionRow>> list_transactions(pqxx::connection& database,
                                                             const std::string& owner,
                                                             int portfolio_number,
                                                             int limit) {
    pqxx::read_transaction action{database};
    const pqxx::result owned = action.exec_params(
        "SELECT 1 FROM Portfolios WHERE portfolio_id = $1 AND owner_username = $2",
        portfolio_number,
        owner);
    if (owned.empty()) return std::nullopt;

    const pqxx::result result = action.exec_params(
        "SELECT x.transaction_id, x.created_at::text AS created_at, x.action, "
        "       x.symbol, x.quantity, x.price::text AS price, "
        "       x.cash_delta::text AS cash_delta, x.other_portfolio_id "
        "FROM ("
        "  SELECT th.transaction_id, th.created_at, "
        "         CASE WHEN t.side IS NOT NULL THEN t.side "
        "              WHEN cm.movement = 'TRANSFER' THEN 'TRANSFER_OUT' "
        "              ELSE cm.movement END AS action, "
        "         t.symbol, t.quantity, t.execution_price AS price, "
        "         CASE WHEN t.side = 'BUY'  THEN -round(t.quantity * t.execution_price, 2) "
        "              WHEN t.side = 'SELL' THEN  round(t.quantity * t.execution_price, 2) "
        "              WHEN cm.movement = 'DEPOSIT' THEN cm.amount "
        "              ELSE -cm.amount END AS cash_delta, "
        "         cm.destination_portfolio_id AS other_portfolio_id "
        "  FROM TransactionHistory th "
        "  LEFT JOIN Trade t ON t.transaction_id = th.transaction_id "
        "  LEFT JOIN CashMovement cm ON cm.transaction_id = th.transaction_id "
        "  WHERE th.portfolio_id = $1 "
        "  UNION ALL "
        "  SELECT th.transaction_id, th.created_at, 'TRANSFER_IN', "
        "         NULL, NULL, NULL, cm.amount, th.portfolio_id "
        "  FROM CashMovement cm "
        "  JOIN TransactionHistory th ON th.transaction_id = cm.transaction_id "
        "  WHERE cm.destination_portfolio_id = $1"
        ") x "
        "ORDER BY x.created_at DESC, x.transaction_id DESC "
        "LIMIT $2",
        portfolio_number,
        limit);

    std::vector<TransactionRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(TransactionRow{
            row["transaction_id"].as<long long>(),
            row["created_at"].as<std::string>(),
            row["action"].as<std::string>(),
            text_or_empty(row["symbol"]),
            row["quantity"].is_null() ? 0 : row["quantity"].as<int>(),
            text_or_empty(row["price"]),
            row["cash_delta"].as<std::string>(),
            row["other_portfolio_id"].is_null()
                ? std::nullopt
                : std::optional<int>{row["other_portfolio_id"].as<int>()}
        });
    }
    return items;
}

} // namespace stocknet::db
