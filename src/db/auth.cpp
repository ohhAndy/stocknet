#include "db/db.hpp"
#include "db/sql.hpp"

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

} // namespace

bool create_user(pqxx::connection& database,
                 const std::string& user_name,
                 const std::string& password) {
    const std::string salt = random_salt();
    pqxx::work action{database};
    try {
        const pqxx::result result = run_sql(action,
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
    const pqxx::result result = run_sql(action,
        "SELECT password_hash = encode(sha256(convert_to(password_salt || $2, 'UTF8')), 'hex') "
        "AS ok "
        "FROM Users WHERE username = $1",
        user_name,
        password);
    if (result.empty()) return false;
    return result[0]["ok"].as<bool>();
}

} // namespace stocknet::db
