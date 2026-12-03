#include "db/db.hpp"

namespace stocknet::db {

pqxx::connection connect() {
    return pqxx::connection{""};
}

} // namespace stocknet::db
