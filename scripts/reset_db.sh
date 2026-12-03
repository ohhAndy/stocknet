#!/usr/bin/env bash
# Drop and recreate $PGDATABASE, then load the schema, data, functions and indexes.
#
# Usage: scripts/reset_db.sh <path/to/SP500History.csv>
#
# Connection settings come from the usual libpq env vars
# (PGDATABASE, PGUSER, PGHOST, PGPORT). PG_HOME selects the PostgreSQL
# install whose client tools are used (default /data/pg19).
#
# load.sql uses server-side COPY, so the CSV must be readable by the
# PostgreSQL server's OS user, and PGUSER needs superuser or the
# pg_read_server_files role.
set -euo pipefail

usage() { echo "usage: $0 <csv_file>" >&2; exit 2; }

[[ $# -eq 1 ]] || usage
CSV="$1"
[[ -f "$CSV" ]] || { echo "error: CSV file not found: $CSV" >&2; exit 1; }
# COPY runs on the server, so give it an absolute path.
CSV="$(cd "$(dirname "$CSV")" && pwd)/$(basename "$CSV")"

: "${PGDATABASE:?PGDATABASE must be set}"
case "$PGDATABASE" in
  postgres|template0|template1)
    echo "error: refusing to drop system database '$PGDATABASE'" >&2; exit 1 ;;
esac

PG_HOME="${PG_HOME:-/data/pg19}"
if [[ -x "$PG_HOME/bin/psql" ]]; then
  BIN="$PG_HOME/bin/"
else
  BIN=""   # fall back to whatever is on PATH
fi

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SQL_DIR="$REPO_ROOT/sql"

echo ">> Recreating database '$PGDATABASE'"
# Connect to the maintenance DB so we aren't connected to the one we drop.
"${BIN}dropdb"   --maintenance-db=postgres --if-exists "$PGDATABASE"
"${BIN}createdb" --maintenance-db=postgres "$PGDATABASE"

PSQL=("${BIN}psql" -X -q -v ON_ERROR_STOP=1 -d "$PGDATABASE")

echo ">> Loading schema"
"${PSQL[@]}" -f "$SQL_DIR/schema.sql"

echo ">> Loading data from $CSV"
"${PSQL[@]}" -v csv="$CSV" -f "$SQL_DIR/load.sql"

# Indexes after the load so they are built in one pass.
echo ">> Loading functions"
"${PSQL[@]}" -f "$SQL_DIR/functions.sql"

echo ">> Building indexes"
"${PSQL[@]}" -f "$SQL_DIR/indexes.sql"
"${PSQL[@]}" -c "ANALYZE"

echo ">> Done"
