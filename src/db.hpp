#pragma once

#include <pqxx/pqxx>

namespace stocknet::db {

// Opens a connection using an empty connection string, so libpq picks up
// PGDATABASE, PGUSER, PGHOST, PGPORT, etc. from the environment.
pqxx::connection connect();

} // namespace stocknet::db
