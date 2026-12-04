#!/usr/bin/env bash
# Fill a freshly reset database with demo users, friendships, portfolios,
# stock lists and reviews, so every menu option has something to show.
#
# Usage: scripts/reset_db.sh <csv> && scripts/seed_demo.sh
#
# Every change goes through bin/stocknet with scripted input, the same way a
# user would type it, so the seed exercises the real code paths. Connection
# settings come from the usual libpq env vars (PGDATABASE, PGUSER, ...).
# All users get the password "demo".
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
app="$PWD/bin/stocknet"
if [[ ! -x "$app" ]]; then
  echo "Build bin/stocknet with make first." >&2
  exit 1
fi
: "${PGDATABASE:?PGDATABASE must be set}"
# A user's STOCKNET_SHOW_SQL would only add noise here.
unset STOCKNET_SHOW_SQL STOCKNET_UI

password=demo
output=""

# run EXPECTED INPUT...: feeds the inputs (one per line) to the app, then quits.
# Stops the script unless the output contains EXPECTED.
run() {
  local expected="$1"
  shift
  if ! output="$(printf '%s\n' "$@" 0 | "$app" 2>&1)" || ! grep -Fq -- "$expected" <<<"$output"; then
    printf 'Seeding stopped. Expected "%s" after input: %s\nApp output:\n%s\n' \
      "$expected" "$*" "$output" >&2
    exit 1
  fi
}

# as USER EXPECTED INPUT...: the same, logged in as USER.
as() {
  local user="$1" expected="$2"
  shift 2
  run "$expected" 2 "$user" "$password" "$@"
}

# The number after "#" in the last output, e.g. "Created list #3." -> 3.
new_id() {
  sed -n 's/.*Created [a-z]* #\([0-9][0-9]*\)\..*/\1/p' <<<"$output" | tail -n 1
}

echo ">> Users: alice, bob, carol, dave (password: $password)"
for user in alice bob carol dave; do
  if ! output="$(printf '%s\n' 1 "$user" "$password" 0 | "$app" 2>&1)" \
      || ! grep -Fq "Registered and logged in as $user." <<<"$output"; then
    printf 'Could not register %s. Seed a freshly reset database:\n' "$user" >&2
    printf '  scripts/reset_db.sh <csv> && scripts/seed_demo.sh\nApp output:\n%s\n' "$output" >&2
    exit 1
  fi
done

echo ">> Friendships"
# Friends: alice-bob and bob-carol.
as alice "Friend request sent." 4 bob
as bob   "Request accepted."    5 alice y
as bob   "Friend request sent." 4 carol
as carol "Request accepted."    5 bob y
# Pending: carol -> alice (alice's incoming) and alice -> dave (alice's outgoing).
as carol "Friend request sent." 4 alice
as alice "Friend request sent." 4 dave
# Rejected: bob rejects dave. For the next 5 minutes dave can't ask bob again.
as dave  "Friend request sent." 4 bob
as bob   "Request rejected."    5 dave n

echo ">> Portfolios"
as alice "Created portfolio #" 14 Growth
growth="$(new_id)"
as alice "Created portfolio #" 14 Savings
savings="$(new_id)"
as bob   "Created portfolio #" 14 Main
bob_main="$(new_id)"

as alice "Deposited."   17 "$growth" 50000
as alice "Deposited."   17 "$savings" 10000
as alice "Bought 40 AAPL" 20 "$growth" AAPL 40
as alice "Bought 30 MSFT" 20 "$growth" MSFT 30
as alice "Bought 15 NVDA" 20 "$growth" NVDA 15
as alice "Bought 5 GOOGL" 20 "$growth" GOOGL 5
as alice "Sold 10 AAPL"   21 "$growth" AAPL 10
as alice "Transferred." 19 "$savings" "$growth" 2000
as alice "Withdrew."    18 "$savings" 500

as bob "Deposited."   17 "$bob_main" 20000
as bob "Bought 50 JPM" 20 "$bob_main" JPM 50
as bob "Bought 40 XOM" 20 "$bob_main" XOM 40

echo ">> Stock lists"
# Private: only alice sees it.
as alice "Created list #" 9 "Tech Watch" n
tech="$(new_id)"
as alice "Added." 31 "$tech" AAPL 10
as alice "Added." 31 "$tech" AMZN 5

# Shared with bob (a friend), not public.
as alice "Created list #" 9 "Big Banks" n
banks="$(new_id)"
as alice "Added." 31 "$banks" JPM 20
as alice "Added." 31 "$banks" BAC 50
as alice "Added." 31 "$banks" WFC 30
as alice "List shared." 11 "$banks" bob

# Public: everyone sees it.
as alice "Created list #" 9 "Dividend Picks" y
dividends="$(new_id)"
as alice "Added." 31 "$dividends" KO 40
as alice "Added." 31 "$dividends" PG 25
as alice "Added." 31 "$dividends" JNJ 15

# Bob's own private list.
as bob "Created list #" 9 "Energy" n
energy="$(new_id)"
as bob "Added." 31 "$energy" XOM 30
as bob "Added." 31 "$energy" CVX 20

echo ">> Reviews"
as bob   "Review posted." 28 "$banks" "Solid picks, but heavy on one sector."
as carol "Review posted." 28 "$dividends" "Good steady income list."
as dave  "Review posted." 28 "$dividends" "Would add some utilities."

cat <<EOF

Done. Seeded database "$PGDATABASE":

  Users (password "$password"): alice, bob, carol, dave
  Friends:   alice-bob, bob-carol
  Pending:   carol -> alice, alice -> dave
  Rejected:  bob rejected dave (dave can ask again 5 minutes after seeding)

  Portfolios (alice): #$growth Growth  (AAPL 30, MSFT 30, NVDA 15, GOOGL 5 + cash)
                      #$savings Savings (cash only; 2000 moved to Growth, 500 withdrawn)
  Portfolio  (bob):   #$bob_main Main    (JPM 50, XOM 40 + cash)

  Lists: #$tech Tech Watch      alice, private  (AAPL, AMZN)
         #$banks Big Banks       alice, shared with bob  (JPM, BAC, WFC)  review by bob
         #$dividends Dividend Picks  alice, public  (KO, PG, JNJ)  reviews by carol, dave
         #$energy Energy          bob, private  (XOM, CVX)

Stats caches are empty, so the first statistics request computes and the
second is served from the cache.
EOF
