#include "db/db.hpp"

namespace stocknet::db {

FriendRequestResult send_friend_request(pqxx::connection& database,
                                        const std::string& sender,
                                        const std::string& receiver) {
    if (sender == receiver) return {FriendRequestStatus::ToSelf};

    pqxx::work action{database};

    const pqxx::result people = action.exec_params(
        "SELECT username FROM Users WHERE username IN ($1, $2)",
        sender,
        receiver);
    if (people.size() != 2) {
        action.abort();
        return {FriendRequestStatus::UnknownUser};  // the sender is logged in, so it exists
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
        return {FriendRequestStatus::Sent};
    }

    const auto row = old_request[0];
    const std::string last_sender = row["requester"].as<std::string>();
    const std::string state = row["status"].as<std::string>();

    if (state == "ACCEPTED") {
        action.abort();
        return {FriendRequestStatus::AlreadyFriends};
    }
    if (state == "PENDING") {
        action.abort();
        return {last_sender == sender ? FriendRequestStatus::AlreadySent
                                      : FriendRequestStatus::AlreadyReceived};
    }

    // After a rejection or an unfriend the row's requester is the person who
    // was turned down or removed. Only they wait 5 minutes before asking the
    // same person again; the other side may send a request right away.
    if ((state == "REJECTED" || state == "REMOVED") && last_sender == sender) {
        const pqxx::result wait_check = action.exec_params(
            "SELECT ceil(extract(epoch FROM $1::timestamptz + interval '5 minutes' - now()))::int "
            "       AS wait_seconds",
            row["updated_at"].c_str());
        const int wait_seconds = wait_check[0]["wait_seconds"].as<int>();
        if (wait_seconds > 0) {
            action.abort();
            return {state == "REJECTED" ? FriendRequestStatus::RejectedCooldown
                                        : FriendRequestStatus::RemovedCooldown,
                    wait_seconds};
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
    return {FriendRequestStatus::Sent};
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
                       const std::string& remover,
                       const std::string& removed_user) {
    if (remover == removed_user) return false;

    // Store the removed user as requester, so the cooldown check in
    // send_friend_request applies to them and not to the remover.
    pqxx::work action{database};
    const pqxx::result result = action.exec_params(
        "UPDATE Friendships "
        "SET status = 'REMOVED', requester = $2, requestee = $1, updated_at = now() "
        "WHERE LEAST(requester, requestee) = LEAST($1, $2) "
        "  AND GREATEST(requester, requestee) = GREATEST($1, $2) "
        "  AND status = 'ACCEPTED'",
        remover,
        removed_user);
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

std::vector<FriendRow> list_outgoing_requests(pqxx::connection& database,
                                              const std::string& user_name) {
    pqxx::read_transaction action{database};
    const pqxx::result result = action.exec_params(
        "SELECT requestee AS other_user, status, updated_at::text AS updated_at "
        "FROM Friendships "
        "WHERE requester = $1 AND status = 'PENDING' "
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

} // namespace stocknet::db
