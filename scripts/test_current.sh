#!/usr/bin/env bash
# Run from any directory after building bin/stocknet.
# Point PG_HOME at a PostgreSQL installation if its server tools are off PATH.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
app="$PWD/bin/stocknet"
if [[ ! -x "$app" ]]; then
  echo "Build bin/stocknet with make first." >&2
  exit 1
fi
if [[ -n "${PG_HOME:-}" ]]; then
  export PATH="$PG_HOME/bin:$PATH"
fi
for tool in initdb pg_ctl psql; do
  if ! command -v "$tool" >/dev/null; then
    echo "Missing $tool. Set PG_HOME to your PostgreSQL server installation." >&2
    exit 1
  fi
done

scratch="$(mktemp -d /tmp/stocknet-test.XXXXXXXX)"
cleanup() {
  if pg_ctl -D "$scratch/data" status >/dev/null 2>&1; then
    pg_ctl -D "$scratch/data" -m fast -w stop >/dev/null || return
  fi
  rm -rf -- "$scratch"
}
trap cleanup EXIT

# Use a private socket directory and disable TCP. Never connect to the user's DB.
unset PGSERVICE PGHOSTADDR PGOPTIONS
export PGHOST="$scratch" PGPORT=5432 PGDATABASE=postgres PGUSER=stocknet_test
export PGCONNECT_TIMEOUT=5
initdb -D "$scratch/data" -U "$PGUSER" -A trust --no-locale -E UTF8 >/dev/null
if ! pg_ctl -D "$scratch/data" -l "$scratch/server.log" \
    -o "-c listen_addresses='' -c unix_socket_directories=$scratch -p $PGPORT" -w start >/dev/null; then
  cat "$scratch/server.log" >&2
  exit 1
fi

sql() {
  psql -X -qAt -v ON_ERROR_STOP=1 "$@"
}

ok() { printf 'PASS %s\n' "$1"; }

expect_cli() {
  local expected="$1" output
  shift
  if ! output="$(printf '%s\n' "$@" 0 | "$app" 2>&1)"; then
    printf 'CLI failed:\n%s\n' "$output" >&2
    exit 1
  fi
  if ! grep -Fq -- "$expected" <<<"$output"; then
    printf 'Expected CLI output: %s\nActual output:\n%s\n' "$expected" "$output" >&2
    exit 1
  fi
}

expect_sql() {
  local expected="$1" actual
  actual="$(sql -c "$2")"
  if [[ "$actual" != "$expected" ]]; then
    printf 'SQL: %s\nExpected: %s\nActual: %s\n' "$2" "$expected" "$actual" >&2
    exit 1
  fi
}

alice() { local expected="$1"; shift; expect_cli "$expected" 2 alice test-password "$@"; }
bob() { local expected="$1"; shift; expect_cli "$expected" 2 bob test-password "$@"; }

for file in schema functions indexes; do
  sql -f "sql/$file.sql"
done
expect_sql 7 "SELECT count(*) FROM pg_indexes WHERE indexname IN (
  'friendships_by_requester_status_updated', 'friendships_by_requestee_status_updated',
  'shared_with_by_user_list', 'shared_with_by_list_user', 'stock_lists_by_creator_public_name',
  'reviews_by_list_updated', 'reviews_by_user_updated')"
ok "Schema, SQL functions, and indexes load"

cat >"$scratch/prices.csv" <<'CSV'
ts,open,high,low,close,volume,symbol
2020-01-02,12,10,12,11,100,TEST
CSV
sql -v csv="$scratch/prices.csv" -f sql/load.sql >/dev/null
expect_sql 1 "SELECT count(*) FROM DailyPrices WHERE symbol='TEST' AND is_historical AND high < low"
sql <<'SQL'
DO $$
BEGIN
  BEGIN
    INSERT INTO DailyPrices (symbol, trade_date, high, low, close)
    VALUES ('TEST', '2020-01-03', 10, 12, 11);
    RAISE EXCEPTION 'Expected invalid daily price to be rejected';
  EXCEPTION WHEN check_violation THEN
    NULL;
  END;
END $$;
SQL
ok "Historical CSV permits high below low and daily entries reject it"

for option in {4..13}; do
  expect_cli "You must log in first." "$option"
done
expect_cli "Username and password can't be empty." 1 "" test-password
expect_cli "Registered and logged in as alice." 1 alice test-password
expect_cli "Registered and logged in as bob." 1 bob test-password
expect_cli "Registered and logged in as charlie." 1 charlie test-password
expect_cli "Registration failed." 1 alice test-password
expect_cli "Login failed." 2 alice wrong-password
expect_cli "Logged in as alice." 2 alice test-password
alice "Logged out from alice." 3
alice "You must log in first." 3 13
ok "Registration, duplicate account, login, logout, and login guard"

send_failed="Could not send request"
alice "$send_failed" 4 alice
alice "$send_failed" 4 nobody
alice "Friend request sent." 4 bob
alice "$send_failed" 4 bob
bob "$send_failed" 4 alice
bob "- from alice at " 8
alice "No incoming requests." 8
alice "No matching pending request found." 5 bob y
bob "Request rejected." 5 alice n
alice "$send_failed" 4 bob
sql -c "UPDATE Friendships SET updated_at = now() - interval '6 minutes'"
alice "Friend request sent." 4 bob
bob "Request accepted." 5 alice y
bob "No incoming requests." 8
alice "- bob (" 7
bob "- alice (" 7
expect_sql bob "SELECT other_user FROM get_accepted_friends('alice')"
expect_sql alice "SELECT other_user FROM get_accepted_friends('bob')"
expect_sql "" "SELECT other_user FROM get_accepted_friends('charlie')"
ok "Friend requests, duplicate prevention, rejection, retry, and acceptance"

alice "Created list #" 9 Watchlist n
list_id="$(sql -c "SELECT list_id FROM StockLists WHERE creator_username='alice' AND name='Watchlist'")"
list_label="#$list_id alice/Watchlist"
alice "Could not create list" 9 Watchlist n
alice "$list_label [your-private]" 13
bob "No accessible lists." 13
expect_sql f "SELECT can_user_access_list($list_id, 'bob')"
expect_sql t "SELECT can_user_access_list($list_id, 'alice')"
expect_sql "" "SELECT list_id FROM get_accessible_lists('charlie')"
alice "Share failed" 11 "$list_id" charlie
bob "Share failed" 11 "$list_id" alice
bob "List not found or not owned by you." 10 "$list_id" y
alice "List shared." 11 "$list_id" bob
alice "Share failed" 11 "$list_id" bob
bob "$list_label [shared]" 13
expect_sql "$list_id|t" "SELECT list_id, is_shared_with_me FROM get_accessible_lists('bob')"
expect_sql t "SELECT can_user_access_list($list_id, 'bob')"
expect_cli "No accessible lists." 2 charlie test-password 13
bob "No matching share found or list not owned by you." 12 "$list_id" bob
alice "Unshared." 12 "$list_id" bob
bob "No accessible lists." 13
expect_sql f "SELECT can_user_access_list($list_id, 'bob')"
alice "Invalid list ID." 10 invalid y
alice "Visibility updated." 10 "$list_id" y
alice "$list_label [your-public]" 13
expect_cli "$list_label [public]" 2 charlie test-password 13
expect_sql "$list_id|t|f" "SELECT list_id, is_public, is_shared_with_me FROM get_accessible_lists('charlie')"
expect_sql t "SELECT can_user_access_list($list_id, 'charlie')"
alice "Visibility updated." 10 "$list_id" n
expect_cli "No accessible lists." 2 charlie test-password 13
ok "Stock list creation, owner checks, sharing, unsharing, and visibility"

bob "Friend removed." 6 alice
alice "No friends yet." 7
bob "No friends yet." 7
expect_sql "" "SELECT other_user FROM get_accepted_friends('alice')"
alice "$send_failed" 4 bob
sql -c "UPDATE Friendships SET updated_at = now() - interval '6 minutes'"
alice "Friend request sent." 4 bob
ok "Friend removal and resend cooldown"
