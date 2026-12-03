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

} // namespace stocknet::db
