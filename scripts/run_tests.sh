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
unset PGSERVICE PGHOSTADDR PGOPTIONS STOCKNET_UI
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
expect_cli "Logged in as alice." 2 "  alice " test-password
alice "Logged out from alice." 3
alice "You must log in first." 3 13
ok "Registration, duplicate account, login, logout, and login guard"

alice "You can't send a friend request to yourself." 4 alice
alice "No user named nobody." 4 nobody
bob "No outgoing requests." 35
alice "Friend request sent." 4 bob
alice "- to bob at " 35
bob "No outgoing requests." 35
alice "You already sent bob a friend request. It's still pending." 4 bob
bob "alice already sent you a friend request. Accept it with option 5." 4 alice
bob "- from alice at " 8
alice "No incoming requests." 8
alice "No matching pending request found." 5 bob y
bob "Request rejected." 5 alice n
alice "bob rejected your last request. You can send another in 5 minutes." 4 bob
bob "Friend request sent." 4 alice
alice "Request rejected." 5 bob n
bob "alice rejected your last request. You can send another in" 4 alice
alice "Friend request sent." 4 " bob "
bob "Request accepted." 5 " alice " Yes
alice "No outgoing requests." 35
alice "You and bob are already friends." 4 bob
bob "No incoming requests." 8
alice "- bob (" 7
bob "- alice (" 7
expect_sql "alice|bob" "SELECT requester, requestee FROM Friendships WHERE status = 'ACCEPTED'"
expect_sql 0 "SELECT count(*) FROM Friendships WHERE status = 'ACCEPTED' AND 'charlie' IN (requester, requestee)"
ok "Friend requests, duplicate prevention, rejection, retry, and acceptance"

alice "Created list #" 9 Watchlist n
list_id="$(sql -c "SELECT list_id FROM StockLists WHERE creator_username='alice' AND name='Watchlist'")"
list_label="#$list_id alice/Watchlist"
alice "Could not create list" 9 Watchlist n
alice "Could not create list" 9 " Watchlist " n
alice "List name is required." 9 "   " n
alice "Invalid list ID." 11 "${list_id}abc"
alice "Invalid list ID." 12 ""
alice "$list_label [private] (yours)" 13
bob "No accessible lists." 13
expect_sql f "SELECT can_user_access_list($list_id, 'bob')"
expect_sql t "SELECT can_user_access_list($list_id, 'alice')"
expect_sql "" "SELECT list_id FROM get_accessible_lists('charlie')"
alice "Share failed" 11 "$list_id" charlie
bob "Share failed" 11 "$list_id" alice
bob "List not found or not owned by you." 10 "$list_id" y
alice "List shared." 11 "$list_id" " bob "
alice "Share failed" 11 "$list_id" bob
bob "$list_label [shared]" 13
alice "$list_label [shared] (yours)" 13
expect_sql "shared" "SELECT visibility FROM get_accessible_lists('bob')"
expect_sql "$list_id|t" "SELECT list_id, is_shared_with_me FROM get_accessible_lists('bob')"
expect_sql t "SELECT can_user_access_list($list_id, 'bob')"
expect_cli "No accessible lists." 2 charlie test-password 13
bob "No matching share found or list not owned by you." 12 "$list_id" bob
alice "Unshared." 12 "$list_id" bob
bob "No accessible lists." 13
alice "$list_label [private] (yours)" 13
expect_sql f "SELECT can_user_access_list($list_id, 'bob')"
alice "Invalid list ID." 10 invalid y
alice "Visibility updated." 10 "$list_id" y
alice "$list_label [public] (yours)" 13
expect_cli "$list_label [public]" 2 charlie test-password 13
expect_sql "$list_id|t|f" "SELECT list_id, is_public, is_shared_with_me FROM get_accessible_lists('charlie')"
expect_sql t "SELECT can_user_access_list($list_id, 'charlie')"
alice "Visibility updated." 10 "$list_id" n
expect_cli "No accessible lists." 2 charlie test-password 13
ok "Stock list creation, owner checks, sharing, unsharing, and visibility"

bob "Friend removed." 6 alice
alice "No friends yet." 7
bob "No friends yet." 7
expect_sql 0 "SELECT count(*) FROM Friendships WHERE status = 'ACCEPTED' AND 'alice' IN (requester, requestee)"
expect_sql "alice|bob|REMOVED" "SELECT requester, requestee, status FROM Friendships"
alice "bob removed you as a friend. You can send another in 5 minutes." 4 bob
sql -c "UPDATE Friendships SET updated_at = now() - interval '6 minutes'"
alice "Friend request sent." 4 bob
bob "Request accepted." 5 alice y
alice "Friend removed." 6 bob
bob "alice removed you as a friend. You can send another in 5 minutes." 4 alice
alice "Friend request sent." 4 bob
bob "Request rejected." 5 alice n
sql -c "UPDATE Friendships SET updated_at = now() - interval '4 minutes 30 seconds'"
alice "bob rejected your last request. You can send another in 1 minute." 4 bob
sql -c "UPDATE Friendships SET updated_at = now() - interval '6 minutes'"
alice "Friend request sent." 4 bob
ok "Friend removal and rejection cooldowns, remover exempt, cooldown expiry"

# ---------------------------------------------------------------------------
# Portfolios, market data, stats, reviews
# ---------------------------------------------------------------------------
expect_sql 2 "SELECT count(*) FROM pg_indexes WHERE indexname IN (
  'daily_prices_symbol_date_close', 'cash_movement_by_destination')"
ok "Trading and stats indexes load"

sql -c "COPY (
  SELECT d::date AS ts, c, c + 1, c - 1, c, 1000 * n, sym
  FROM (
    SELECT s.sym, d, n,
           round((50 * s.k + n * (s.k - 1.5) + 3 * sin(n * s.k) + (n % 4) * s.k)::numeric, 4) AS c
    FROM (VALUES (1, 'AAA'), (2, 'BBB'), (3, 'CCC')) AS s(k, sym),
         LATERAL (
           SELECT d, row_number() OVER (ORDER BY d) AS n
           FROM generate_series(date '2021-03-01', date '2021-04-09', interval '1 day') AS d
           WHERE extract(isodow FROM d) < 6
         ) days
  ) x
  ORDER BY sym, d
) TO STDOUT WITH (FORMAT csv, HEADER true)" >"$scratch/market.csv"
sql -v csv="$scratch/market.csv" -f sql/load.sql >/dev/null
expect_sql 90 "SELECT count(*) FROM DailyPrices WHERE symbol IN ('AAA','BBB','CCC') AND is_historical"
last_aaa="$(sql -c "SELECT close FROM DailyPrices WHERE symbol='AAA' ORDER BY trade_date DESC LIMIT 1")"
ok "Load second CSV"

for option in {14..35}; do
  expect_cli "You must log in first." "$option"
done
ok "Login guard on portfolio, stock, review and list-contents options"

alice "Created portfolio #" 14 Main
alice "Created portfolio #" 14 Savings
alice "Could not create portfolio" 14 Main
main_id="$(sql -c "SELECT portfolio_id FROM Portfolios WHERE owner_username='alice' AND name='Main'")"
save_id="$(sql -c "SELECT portfolio_id FROM Portfolios WHERE owner_username='alice' AND name='Savings'")"
bob "Created portfolio #" 14 Bobs
bob_id="$(sql -c "SELECT portfolio_id FROM Portfolios WHERE owner_username='bob'")"

alice "Invalid amount" 17 "$main_id" -5
alice "Invalid amount" 17 "$main_id" 1.234
alice "Invalid amount" 17 "$main_id" 0
bob "Portfolio not found or not owned by you." 17 "$main_id" 100
alice "Deposited." 17 "$main_id" 10000.50
alice "Insufficient cash." 18 "$main_id" 10000.51
alice "Withdrew." 18 "$main_id" 0.50
alice "Transferred." 19 "$main_id" "$save_id" 2500
alice "Portfolio not found" 19 "$main_id" "$bob_id" 1
alice "Source and destination" 19 "$main_id" "$main_id" 1
alice "Insufficient cash." 19 "$save_id" "$main_id" 2500.01
expect_sql "7500.00|2500.00" "SELECT
  (SELECT cash FROM Portfolios WHERE portfolio_id=$main_id),
  (SELECT cash FROM Portfolios WHERE portfolio_id=$save_id)"
ok "Deposit, withdraw, transfer, ownership and cash checks"

alice "Unknown symbol." 20 "$main_id" ZZZ 1
alice "Shares must be a positive whole number." 20 "$main_id" AAA 0
alice "Insufficient cash." 20 "$main_id" AAA 1000000
alice "Bought 10 AAA at $last_aaa" 20 "$main_id" aaa 10
alice "Bought 5 BBB" 20 "$main_id" BBB 5
alice "Bought 3 CCC" 20 "$main_id" CCC 3
alice "Bought 2 AAA" 20 "$main_id" AAA 2
alice "Insufficient shares." 21 "$main_id" AAA 13
alice "Sold 12 AAA" 21 "$main_id" AAA 12
alice "Insufficient shares." 21 "$main_id" AAA 1
alice "Bought 4 AAA" 20 "$main_id" AAA 4
alice "Sold 1 BBB" 21 "$main_id" BBB 1
expect_sql "AAA|4
BBB|4
CCC|3" "SELECT symbol, shares FROM HoldsStock WHERE portfolio_id=$main_id ORDER BY symbol"
expect_sql t "SELECT cash = 7500 - (SELECT sum(CASE side WHEN 'BUY' THEN 1 ELSE -1 END
                                    * round(quantity * execution_price, 2))
                                FROM Trade JOIN TransactionHistory USING (transaction_id)
                                WHERE portfolio_id=$main_id)
              FROM Portfolios WHERE portfolio_id=$main_id"
alice "AAA              4" 16 "$main_id"
bob "Portfolio not found" 16 "$main_id"
alice "- #$main_id Main  cash " 15
alice "TRANSFER_OUT" 22 "$main_id" ""
alice "TRANSFER_IN" 22 "$save_id" ""
alice "SELL 1 BBB" 22 "$main_id" 1
expect_sql 10 "SELECT count(*) FROM TransactionHistory WHERE portfolio_id=$main_id"
ok "Buy, sell, holdings cleanup, valuation and transaction history"

alice "Price recorded." 23 aaa 2021-04-12 "" "" "" 999 ""
alice "Price updated." 23 AAA 2021-04-12 1 2 1 101 500
alice "Historical data for that date is read-only." 23 AAA 2021-03-01 "" "" "" 5 ""
alice "Invalid price data." 23 AAA not-a-date "" "" "" 5 ""
alice "Invalid price data." 23 AAA 2021-04-13 "" 1 2 5 ""
alice "Invalid price data." 23 AAA 2021-04-13 "" "" "" -1 ""
alice "Price recorded." 23 NEWCO 2021-04-12 "" "" "" 10 ""
expect_sql "101.0000|f" "SELECT close, is_historical FROM DailyPrices WHERE symbol='AAA' AND trade_date='2021-04-12'"
expect_sql 1 "SELECT count(*) FROM Stocks WHERE symbol='NEWCO'"
alice "Bought 1 AAA at 101.0000 (close of 2021-04-12)" 20 "$main_id" AAA 1
alice "Sold 1 AAA" 21 "$main_id" AAA 1
ok "Record daily prices, read-only history and trading at the newest close"

alice "AAA closes, 2021-04-06 to 2021-04-12 (5 trading days)" 24 AAA week
alice "AAA closes, 2021-03-15 to 2021-04-12 (21 trading days)" 24 AAA month
alice "No price data" 24 AAA decade
alice "No price data" 24 ZZZ year
alice "Predicted BBB closes" 25 BBB 5
expect_sql 5 "SELECT count(*) FROM predict_prices('BBB', 5)"
expect_sql 0 "SELECT count(*) FROM predict_prices('BBB', 5) WHERE extract(isodow FROM trade_date) > 5"
alice "Not enough price data" 25 NEWCO 5
alice "Days must be between" 25 BBB 0
ok "Price history periods and prediction"

# First call computes, second hits the cache.
alice "Cache: 0/3 stock stats and 0/3 pair stats were already cached." 26 "$main_id" 2021-03-01 2021-04-09
alice "Cache: 3/3 stock stats and 3/3 pair stats were already cached." 26 "$main_id" 2021-03-01 2021-04-09
expect_sql 3 "SELECT count(*) FROM StockStatsCache WHERE start_date='2021-03-01' AND end_date='2021-04-09'"
expect_sql 3 "SELECT count(*) FROM PairStatsCache WHERE start_date='2021-03-01' AND end_date='2021-04-09'"
alice "Invalid date range." 26 "$main_id" 2021-04-09 2021-03-01
alice "Invalid date range." 26 "$main_id" nope ""
bob "Portfolio not found" 26 "$main_id" "" ""
expect_sql t "SELECT bool_and(correlation = 1) FROM get_pair_stats('{AAA,BBB,CCC}', '2021-03-01', '2021-04-09') WHERE symbol_a = symbol_b"
expect_sql t "SELECT abs(p.covariance - (SELECT var_samp(ret) FROM daily_returns('{AAA}', '2021-03-01', '2021-04-09'))) < 1e-15
              FROM get_pair_stats('{AAA,BBB}', '2021-03-01', '2021-04-09') p WHERE p.symbol_a = 'AAA' AND p.symbol_b = 'AAA'"
# New price inside the interval invalidates the cache.
alice "Price recorded." 23 BBB 2021-04-03 "" "" "" 77 ""
expect_sql 0 "SELECT count(*) FROM StockStatsCache WHERE start_date='2021-03-01' AND end_date='2021-04-09'"
alice "Cache: 0/3 stock stats" 26 "$main_id" 2021-03-01 2021-04-09
ok "Portfolio stats, cache hits, validation and invalidation"

alice "Unknown symbol." 31 "$list_id" ZZZ 1
alice "Shares must be a positive whole number." 31 "$list_id" AAA 0
alice "Invalid list ID." 31 nope
bob "List not found or not owned by you." 31 "$list_id" AAA 1
alice "The list is empty." 33 "$list_id"
alice "Added." 31 "$list_id" aaa 6
alice "Added." 31 "$list_id" AAA 4
alice "Added." 31 "$list_id" CCC 5
alice "Added." 31 "$list_id" BBB 2
alice "The list has fewer shares than that." 32 "$list_id" BBB 3
alice "Removed." 32 "$list_id" BBB 1
expect_sql 1 "SELECT shares FROM ListItems WHERE list_id=$list_id AND symbol='BBB'"
alice "Removed." 32 "$list_id" BBB ""
alice "That stock is not in the list." 32 "$list_id" BBB ""
bob "List not found or not owned by you." 32 "$list_id" AAA ""
expect_sql "AAA|10
CCC|5" "SELECT symbol, shares FROM ListItems WHERE list_id=$list_id ORDER BY symbol"
alice "AAA             10" 33 "$list_id"
expect_cli "List not found or not accessible to you." 2 charlie test-password 33 "$list_id"
ok "Stock list contents: add, remove, view and owner/access checks"

alice "Cache: 2/2 stock stats and 1/1 pair stats were already cached." 27 "$list_id" 2021-03-01 2021-04-09
expect_cli "List not found or not accessible to you." 2 charlie test-password 27 "$list_id" "" ""
ok "Stock list stats reuse portfolio cache entries"

sql -c "UPDATE Friendships SET status='ACCEPTED' WHERE LEAST(requester,requestee)='alice' AND GREATEST(requester,requestee)='bob'"
alice "List shared." 11 "$list_id" bob
charlie() { local expected="$1"; shift; expect_cli "$expected" 2 charlie test-password "$@"; }
charlie "List not found or not accessible to you." 28 "$list_id" "nice list"
bob "Review must be 1 to 4000 characters." 28 "$list_id" "   "
bob "Review posted." 28 "$list_id" "solid picks"
bob "Review updated." 28 "$list_id" "solid picks, updated"
alice "You can't review your own list." 28 "$list_id" "my own notes"
expect_sql 1 "SELECT count(*) FROM Reviews WHERE list_id=$list_id"
bob "- bob (" 30 "$list_id"
expect_sql "bob" "SELECT string_agg(username, ',') FROM get_visible_reviews($list_id, 'bob')"
expect_sql "bob" "SELECT string_agg(username, ',' ORDER BY username) FROM get_visible_reviews($list_id, 'alice')"
charlie "List not found or not accessible to you." 30 "$list_id"
alice "Visibility updated." 10 "$list_id" y
charlie "Review posted." 28 "$list_id" "public now"
expect_sql "bob,charlie" "SELECT string_agg(username, ',' ORDER BY username) FROM get_visible_reviews($list_id, 'charlie')"
charlie "No such review" 29 "$list_id" bob
bob "Review deleted." 29 "$list_id" ""
alice "Review deleted." 29 "$list_id" charlie
expect_sql "" "SELECT string_agg(username, ',') FROM Reviews WHERE list_id=$list_id"
alice "Visibility updated." 10 "$list_id" n
bob "No reviews visible to you." 30 "$list_id"
bob "Review posted." 28 "$list_id" "before unshare"
alice "Unshared." 12 "$list_id" bob
bob "List not found or not accessible to you." 30 "$list_id"
alice "- bob (" 30 "$list_id"
expect_sql 1 "SELECT count(*) FROM Reviews WHERE list_id=$list_id AND username='bob'"
ok "Review create, edit, visibility, own-list ban, author and creator delete, revoked access"

alice "List shared." 11 "$list_id" bob
bob "List not found or not owned by you." 34 "$list_id" y
alice "Not deleted." 34 "$list_id" n
alice "Deleted list." 34 "$list_id" y
expect_sql "0|0|0|0" "SELECT (SELECT count(*) FROM StockLists WHERE list_id=$list_id),
  (SELECT count(*) FROM ListItems WHERE list_id=$list_id),
  (SELECT count(*) FROM SharedWith WHERE list_id=$list_id),
  (SELECT count(*) FROM Reviews WHERE list_id=$list_id)"
alice "No accessible lists." 13
ok "Deleting a list removes its items, shares and reviews"
