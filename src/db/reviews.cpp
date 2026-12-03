#include "db/db.hpp"
#include "db/sql.hpp"

namespace stocknet::db {

ReviewStatus write_review(pqxx::connection& database,
                          int list_number,
                          const std::string& user_name,
                          const std::string& text) {
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) return ReviewStatus::Invalid;

    pqxx::work action{database};
    const pqxx::result access = run_sql(action,
        "SELECT can_user_access_list(list_id, $2) AS ok, creator_username = $2 AS own "
        "FROM StockLists WHERE list_id = $1 FOR SHARE",
        list_number,
        user_name);
    if (access.empty() || !access[0]["ok"].as<bool>()) return ReviewStatus::NoAccess;
    if (access[0]["own"].as<bool>()) return ReviewStatus::OwnList;

    try {
        const pqxx::result result = run_sql(action,
            "INSERT INTO Reviews (list_id, username, review_text) VALUES ($1, $2, $3) "
            "ON CONFLICT (list_id, username) DO UPDATE "
            "  SET review_text = EXCLUDED.review_text, updated_at = now() "
            "RETURNING (xmax = 0) AS created",
            list_number,
            user_name,
            text);
        const bool created = result[0]["created"].as<bool>();
        action.commit();
        return created ? ReviewStatus::Created : ReviewStatus::Updated;
    } catch (const pqxx::data_exception&) {
        return ReviewStatus::Invalid;
    } catch (const pqxx::integrity_constraint_violation&) {
        return ReviewStatus::Invalid;
    }
}

bool delete_review(pqxx::connection& database,
                   int list_number,
                   const std::string& actor,
                   const std::string& reviewer) {
    pqxx::work action{database};
    const pqxx::result result = run_sql(action,
        "DELETE FROM Reviews r USING StockLists sl "
        "WHERE r.list_id = sl.list_id "
        "  AND r.list_id = $1 "
        "  AND r.username = $3 "
        "  AND (r.username = $2 OR sl.creator_username = $2)",
        list_number,
        actor,
        reviewer);
    action.commit();
    return result.affected_rows() == 1;
}

std::optional<std::vector<ReviewRow>> list_visible_reviews(pqxx::connection& database,
                                                           int list_number,
                                                           const std::string& viewer) {
    pqxx::read_transaction action{database};
    const pqxx::result access = run_sql(action,
        "SELECT can_user_access_list($1, $2) AS ok",
        list_number,
        viewer);
    if (!access[0]["ok"].as<bool>()) return std::nullopt;

    const pqxx::result result = run_sql(action,
        "SELECT list_id, username, review_text, "
        "       created_at::text AS created_at, updated_at::text AS updated_at "
        "FROM get_visible_reviews($1, $2)",
        list_number,
        viewer);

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

} // namespace stocknet::db
