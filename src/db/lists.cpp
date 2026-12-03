#include "db/db.hpp"

namespace stocknet::db {

std::optional<int> create_stock_list(pqxx::connection& database,
                                     const std::string& owner,
                                     const std::string& title,
                                     bool public_list) {
    pqxx::work action{database};
    try {
        const pqxx::result result = action.exec_params(
            "INSERT INTO StockLists (creator_username, name, is_public) "
            "VALUES ($1, $2, $3) RETURNING list_id",
            owner,
            title,
            public_list);
        action.commit();
        return result[0]["list_id"].as<int>();
    } catch (const pqxx::sql_error&) {
        action.abort();
        return std::nullopt;
    }
}

bool set_list_visibility(pqxx::connection& database,
                         int list_number,
                         const std::string& owner,
                         bool public_list) {
    pqxx::work action{database};
    const pqxx::result result = action.exec_params(
        "UPDATE StockLists "
        "SET is_public = $1 "
        "WHERE list_id = $2 AND creator_username = $3",
        public_list,
        list_number,
        owner);
    action.commit();
    return result.affected_rows() == 1;
}

bool share_list_with_user(pqxx::connection& database,
                          int list_number,
                          const std::string& owner,
                          const std::string& person) {
    pqxx::work action{database};

    const pqxx::result owner_match = action.exec_params(
        "SELECT 1 FROM StockLists WHERE list_id = $1 AND creator_username = $2",
        list_number,
        owner);
    if (owner_match.empty()) {
        action.abort();
        return false;
    }

    const pqxx::result person_match = action.exec_params(
        "SELECT 1 FROM Users WHERE username = $1",
        person);
    if (person_match.empty()) {
        action.abort();
        return false;
    }

    if (owner != person) {
        const pqxx::result friend_match = action.exec_params(
            "SELECT 1 FROM Friendships "
            "WHERE LEAST(requester, requestee) = LEAST($1, $2) "
            "  AND GREATEST(requester, requestee) = GREATEST($1, $2) "
            "  AND status = 'ACCEPTED'",
            owner,
            person);
        if (friend_match.empty()) {
            action.abort();
            return false;
        }
    }

    const pqxx::result result = action.exec_params(
        "INSERT INTO SharedWith (list_id, username) VALUES ($1, $2) "
        "ON CONFLICT DO NOTHING",
        list_number,
        person);

    action.commit();
    return result.affected_rows() == 1;
}

bool unshare_list_with_user(pqxx::connection& database,
                            int list_number,
                            const std::string& owner,
                            const std::string& person) {
    pqxx::work action{database};
    const pqxx::result result = action.exec_params(
        "DELETE FROM SharedWith sw "
        "USING StockLists sl "
        "WHERE sw.list_id = sl.list_id "
        "  AND sw.list_id = $1 "
        "  AND sw.username = $2 "
        "  AND sl.creator_username = $3",
        list_number,
        person,
        owner);
    action.commit();
    return result.affected_rows() == 1;
}

std::vector<ListRow> list_accessible_lists(pqxx::connection& database,
                                           const std::string& user_name) {
    pqxx::read_transaction action{database};
    // The access rule lives in SQL (functions.sql), next to can_user_access_list.
    const pqxx::result result = action.exec_params(
        "SELECT list_id, creator_username, name, is_public, is_shared_with_me "
        "FROM get_accessible_lists($1) "
        "ORDER BY creator_username, name",
        user_name);

    std::vector<ListRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(ListRow{
            row["list_id"].as<int>(),
            row["creator_username"].as<std::string>(),
            row["name"].as<std::string>(),
            row["is_public"].as<bool>(),
            row["is_shared_with_me"].as<bool>()
        });
    }
    return items;
}

namespace {

template <typename Field>
std::string text_or_empty(const Field& field) {
    return field.is_null() ? std::string{} : field.template as<std::string>();
}

bool owns_list(pqxx::work& action, int list_number, const std::string& owner) {
    const pqxx::result result = action.exec_params(
        "SELECT 1 FROM StockLists WHERE list_id = $1 AND creator_username = $2 FOR UPDATE",
        list_number,
        owner);
    return !result.empty();
}

} // namespace

ListEditStatus add_list_item(pqxx::connection& database,
                             const std::string& owner,
                             int list_number,
                             const std::string& symbol,
                             int shares) {
    if (shares <= 0) return ListEditStatus::InvalidAmount;
    pqxx::work action{database};
    if (!owns_list(action, list_number, owner)) return ListEditStatus::NotFound;

    const pqxx::result known = action.exec_params(
        "SELECT 1 FROM Stocks WHERE symbol = $1",
        symbol);
    if (known.empty()) return ListEditStatus::UnknownSymbol;

    try {
        action.exec_params(
            "INSERT INTO ListItems (list_id, symbol, shares) VALUES ($1, $2, $3) "
            "ON CONFLICT (list_id, symbol) "
            "DO UPDATE SET shares = ListItems.shares + EXCLUDED.shares",
            list_number,
            symbol,
            shares);
        action.commit();
        return ListEditStatus::Ok;
    } catch (const pqxx::data_exception&) {
        return ListEditStatus::InvalidAmount;  // total would overflow INT
    }
}

ListEditStatus remove_list_item(pqxx::connection& database,
                                const std::string& owner,
                                int list_number,
                                const std::string& symbol,
                                std::optional<int> shares) {
    if (shares && *shares <= 0) return ListEditStatus::InvalidAmount;
    pqxx::work action{database};
    if (!owns_list(action, list_number, owner)) return ListEditStatus::NotFound;

    const pqxx::result held = action.exec_params(
        "SELECT shares FROM ListItems WHERE list_id = $1 AND symbol = $2 FOR UPDATE",
        list_number,
        symbol);
    if (held.empty()) return ListEditStatus::NotInList;
    const int current = held[0]["shares"].as<int>();
    if (shares && *shares > current) return ListEditStatus::InsufficientShares;

    // Removing every share deletes the row (ListItems requires shares > 0).
    if (!shares || *shares == current) {
        action.exec_params(
            "DELETE FROM ListItems WHERE list_id = $1 AND symbol = $2",
            list_number,
            symbol);
    } else {
        action.exec_params(
            "UPDATE ListItems SET shares = shares - $3 WHERE list_id = $1 AND symbol = $2",
            list_number,
            symbol,
            *shares);
    }
    action.commit();
    return ListEditStatus::Ok;
}

std::optional<std::vector<ListItemRow>> list_items(pqxx::connection& database,
                                                   const std::string& viewer,
                                                   int list_number) {
    pqxx::read_transaction action{database};
    const pqxx::result access = action.exec_params(
        "SELECT can_user_access_list($1, $2) AS ok",
        list_number,
        viewer);
    if (!access[0]["ok"].as<bool>()) return std::nullopt;

    const pqxx::result result = action.exec_params(
        "SELECT i.symbol, i.shares, lp.close::text AS last_close, "
        "       lp.trade_date::text AS last_date, "
        "       round(i.shares * lp.close, 2)::text AS market_value "
        "FROM ListItems i "
        "LEFT JOIN LATERAL ("
        "  SELECT d.close, d.trade_date FROM DailyPrices d "
        "  WHERE d.symbol = i.symbol ORDER BY d.trade_date DESC LIMIT 1"
        ") lp ON TRUE "
        "WHERE i.list_id = $1 "
        "ORDER BY i.symbol",
        list_number);

    std::vector<ListItemRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(ListItemRow{
            row["symbol"].as<std::string>(),
            row["shares"].as<int>(),
            text_or_empty(row["last_close"]),
            text_or_empty(row["last_date"]),
            text_or_empty(row["market_value"])
        });
    }
    return items;
}

bool delete_stock_list(pqxx::connection& database,
                       const std::string& owner,
                       int list_number) {
    pqxx::work action{database};
    const pqxx::result result = action.exec_params(
        "DELETE FROM StockLists WHERE list_id = $1 AND creator_username = $2",
        list_number,
        owner);
    action.commit();
    return result.affected_rows() == 1;
}

} // namespace stocknet::db
