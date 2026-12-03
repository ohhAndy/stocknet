#include "db.hpp"

#include <array>
#include <random>
#include <sstream>

namespace stocknet::db {

namespace {

std::string random_salt() {
    std::array<unsigned char, 16> bytes{};
    std::random_device random;
    for (auto& byte : bytes) {
        byte = static_cast<unsigned char>(random());
    }

    std::ostringstream hex_text;
    hex_text << std::hex;
    for (auto byte : bytes) {
        const unsigned int number = static_cast<unsigned int>(byte);
        if (number < 16U) hex_text << '0';
        hex_text << number;
    }
    return hex_text.str();
}

}

pqxx::connection connect() {
    return pqxx::connection{""};
}

bool create_user(pqxx::connection& database,
                 const std::string& user_name,
                 const std::string& password) {
    const std::string salt = random_salt();
    pqxx::work action{database};
    try {
        const pqxx::result result = action.exec_params(
            "INSERT INTO Users (username, password_hash, password_salt) "
            "VALUES ($1, encode(sha256(convert_to($2 || $3, 'UTF8')), 'hex'), $2)",
            user_name,
            salt,
            password);
        action.commit();
        return result.affected_rows() == 1;
    } catch (const pqxx::sql_error&) {
        action.abort();
        return false;
    }
}

bool authenticate_user(pqxx::connection& database,
                       const std::string& user_name,
                       const std::string& password) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT password_hash = encode(sha256(convert_to(password_salt || $2, 'UTF8')), 'hex') "
        "AS ok "
        "FROM Users WHERE username = $1",
        user_name,
        password);
    if (result.empty()) return false;
    return result[0]["ok"].as<bool>();
}

bool user_exists(pqxx::connection& database, const std::string& user_name) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT 1 FROM Users WHERE username = $1",
        user_name);
    return !result.empty();
}

bool send_friend_request(pqxx::connection& database,
                         const std::string& sender,
                         const std::string& receiver) {
    if (sender == receiver) return false;

    pqxx::work action{database};

    const pqxx::result people = action.exec_params(
        "SELECT username FROM Users WHERE username IN ($1, $2)",
        sender,
        receiver);
    if (people.size() != 2) {
        action.abort();
        return false;
    }

    const pqxx::result old_request = action.exec_params(
        "SELECT requester, requestee, status, updated_at "
        "FROM Friendships "
        "WHERE LEAST(requester, requestee) = LEAST($1, $2) "
        "  AND GREATEST(requester, requestee) = GREATEST($1, $2) "
        "FOR UPDATE",
        sender,
        receiver);

    if (old_request.empty()) {
        action.exec_params(
            "INSERT INTO Friendships (requester, requestee, status) "
            "VALUES ($1, $2, 'PENDING')",
            sender,
            receiver);
        action.commit();
        return true;
    }

    const auto row = old_request[0];
    const std::string last_sender = row["requester"].as<std::string>();
    const std::string state = row["status"].as<std::string>();

    if (state == "PENDING" || state == "ACCEPTED") {
        action.abort();
        return false;
    }

    if (last_sender == sender) {
        const pqxx::result wait_check = action.exec_params(
            "SELECT ($1::timestamptz <= now() - interval '5 minutes') AS allowed",
            row["updated_at"].c_str());
        if (!wait_check[0]["allowed"].as<bool>()) {
            action.abort();
            return false;
        }
    }

    action.exec_params(
        "UPDATE Friendships "
        "SET requester = $1, requestee = $2, status = 'PENDING', updated_at = now() "
        "WHERE LEAST(requester, requestee) = LEAST($1, $2) "
        "  AND GREATEST(requester, requestee) = GREATEST($1, $2)",
        sender,
        receiver);

    action.commit();
    return true;
}

bool respond_friend_request(pqxx::connection& database,
                            const std::string& receiver,
                            const std::string& sender,
                            bool said_yes) {
    pqxx::work action{database};
    const pqxx::result result = action.exec_params(
        "UPDATE Friendships "
        "SET status = $3, updated_at = now() "
        "WHERE requester = $1 AND requestee = $2 AND status = 'PENDING'",
        sender,
        receiver,
        said_yes ? "ACCEPTED" : "REJECTED");
    action.commit();
    return result.affected_rows() == 1;
}

bool remove_friendship(pqxx::connection& database,
                       const std::string& first_user,
                       const std::string& second_user) {
    if (first_user == second_user) return false;

    pqxx::work action{database};
    const pqxx::result result = action.exec_params(
        "UPDATE Friendships "
        "SET status = 'REMOVED', updated_at = now() "
        "WHERE LEAST(requester, requestee) = LEAST($1, $2) "
        "  AND GREATEST(requester, requestee) = GREATEST($1, $2) "
        "  AND status = 'ACCEPTED'",
        first_user,
        second_user);
    action.commit();
    return result.affected_rows() == 1;
}

std::vector<FriendRow> list_friends(pqxx::connection& database,
                                    const std::string& user_name) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT CASE WHEN requester = $1 THEN requestee ELSE requester END AS other_user, "
        "       status, "
        "       updated_at::text AS updated_at "
        "FROM Friendships "
        "WHERE status = 'ACCEPTED' "
        "  AND (requester = $1 OR requestee = $1) "
        "ORDER BY other_user",
        user_name);

    std::vector<FriendRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(FriendRow{
            row["other_user"].as<std::string>(),
            row["status"].as<std::string>(),
            row["updated_at"].as<std::string>()
        });
    }
    return items;
}

std::vector<FriendRow> list_incoming_requests(pqxx::connection& database,
                                              const std::string& user_name) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT requester AS other_user, status, updated_at::text AS updated_at "
        "FROM Friendships "
        "WHERE requestee = $1 AND status = 'PENDING' "
        "ORDER BY updated_at DESC",
        user_name);

    std::vector<FriendRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(FriendRow{
            row["other_user"].as<std::string>(),
            row["status"].as<std::string>(),
            row["updated_at"].as<std::string>()
        });
    }
    return items;
}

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
    const pqxx::result result = action.exec_params(
        "SELECT sl.list_id, sl.creator_username, sl.name, sl.is_public, "
        "       (sw.username IS NOT NULL) AS is_shared_with_me "
        "FROM StockLists sl "
        "LEFT JOIN SharedWith sw "
        "  ON sw.list_id = sl.list_id AND sw.username = $1 "
        "WHERE sl.creator_username = $1 "
        "   OR sl.is_public "
        "   OR sw.username IS NOT NULL "
        "ORDER BY sl.creator_username, sl.name",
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

bool can_user_access_list(pqxx::connection& database,
                          int list_number,
                          const std::string& user_name) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT 1 "
        "FROM StockLists sl "
        "LEFT JOIN SharedWith sw ON sw.list_id = sl.list_id AND sw.username = $2 "
        "WHERE sl.list_id = $1 "
        "  AND (sl.creator_username = $2 OR sl.is_public OR sw.username IS NOT NULL)",
        list_number,
        user_name);
    return !result.empty();
}

bool can_user_review_list(pqxx::connection& database,
                          int list_number,
                          const std::string& user_name) {
    return can_user_access_list(database, list_number, user_name);
}

std::vector<ReviewRow> list_reviews_for_list(pqxx::connection& database, int list_number) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT list_id, username, review_text, created_at::text AS created_at, updated_at::text AS updated_at "
        "FROM Reviews WHERE list_id = $1 "
        "ORDER BY updated_at DESC",
        list_number);

    std::vector<ReviewRow> items;
    items.reserve(result.size());
    for (const auto& row : result) {
        items.push_back(ReviewRow{
            row["list_id"].as<int>(),
            row["username"].as<std::string>(),
            row["review_text"].as<std::string>(),
            row["created_at"].as<std::string>(),
            row["updated_at"].as<std::string>()
        });
    }
    return items;
}

}
