# Design

Schema: `sql/schema.sql`. Functions: `sql/functions.sql`. Indexes:
`sql/indexes.sql`. Loader: `sql/load.sql`. The SQL behind each menu option is
in [SQL_REFERENCE.md](SQL_REFERENCE.md).

## Relational schema (15 relations)

```
Users(username, password_hash, password_salt, created_at)
Stocks(symbol)
DailyPrices(symbol, trade_date, open, high, low, close, volume, is_historical)
Portfolios(portfolio_id, owner_username, name, cash)
HoldsStock(portfolio_id, symbol, shares)
TransactionHistory(transaction_id, portfolio_id, kind, created_at)
Trade(transaction_id, kind, symbol, side, quantity, execution_price)
CashMovement(transaction_id, kind, movement, amount, destination_portfolio_id)
StockLists(list_id, creator_username, name, is_public)
ListItems(list_id, symbol, shares)
SharedWith(list_id, username)
Reviews(list_id, username, review_text, created_at, updated_at)
Friendships(requester, requestee, status, updated_at)
StockStatsCache(symbol, start_date, end_date, cov, beta, computed_at)
PairStatsCache(symbol_a, symbol_b, start_date, end_date, covariance, correlation, computed_at)
```

All relations are in BCNF. Every nontrivial FD has the primary key as its
determinant. The UNIQUE constraints `(owner_username, name)` and
`(creator_username, name)` add candidate keys but no non-key determinants.

## Changes from the original design

| # | Change | Reason |
|---|--------|--------|
| 1 | Friendships has a unique index on `(LEAST(requester, requestee), GREATEST(requester, requestee))` and `CHECK (requester <> requestee)` | The primary key `(requester, requestee)` allowed both (a,b) and (b,a), so two crossed requests could exist for one pair. |
| 2 | Friendship `status` is one of `PENDING / ACCEPTED / REJECTED / REMOVED`, and the row is kept after a rejection or unfriend | This makes the 5-minute rule checkable. A new request for an existing pair updates the row instead of inserting one. |
| 3 | New `StockStatsCache` and `PairStatsCache` tables | Statistics must be cached. Caching per pair lets a portfolio and a list with the same two stocks share results. |
| 4 | Statement-level triggers on DailyPrices clear cached statistics whose interval covers a changed price | Otherwise the cache goes stale when new daily data is added. All symbols are cleared because Beta depends on the whole market. |
| 5 | A trigger blocks UPDATE and DELETE on `is_historical = TRUE` rows | Historical data is read-only. |
| 6 | Money and prices are `NUMERIC`, volume is `BIGINT` | REAL has rounding error on cash, and INT overflows at about 2.1B shares. |
| 7 | `timestamp` renamed to `trade_date` (DATE) | Avoids a column named after a type, and the data is daily. |
| 8 | `TransactionHistory.kind` with a composite FK `(transaction_id, kind)` from Trade and CashMovement | Enforces the disjoint ISA (a transaction is a trade or a cash movement, never both) in the database. |
| 9 | Trade's type became `side` (BUY/SELL); CashMovement's became `movement` (DEPOSIT/WITHDRAWAL/TRANSFER) with `CHECK ((movement = 'TRANSFER') = (destination_portfolio_id IS NOT NULL))` | Avoids clashing with the ISA discriminator and makes invalid transfers impossible. |
| 10 | `password` became `password_hash` + `password_salt` | No plaintext passwords. Uses PostgreSQL's built-in `sha256()`. |
| 11 | Portfolios and StockLists have a `name`, unique per user | Users need a way to tell their portfolios and lists apart. |
| 12 | CHECKs: `cash >= 0`, `shares > 0`, `quantity > 0`, prices `> 0`, `high >= low`, review text non-empty and at most 4000 characters | Bad data is rejected by the database, not only by the app. A HoldsStock or ListItems row is deleted when its shares reach 0. |
| 13 | Every FK has an explicit ON DELETE rule; deleting a list cascades to its items, shares and reviews | Deleting a list must delete its reviews. |
| 14 | Secondary indexes on FK and lookup columns | Covers common queries such as a user's portfolios, incoming requests and lists shared with a user. |

## Rules enforced in the application

These need checks across tables, which a CHECK constraint can't express. Each
runs inside the same transaction as the write it guards:

- Only a friend of the creator can be added to SharedWith.
- A review can only be written on a list the reviewer can access, and not by
  the list's creator.
- A transfer's destination must be another portfolio of the same owner.
- A sale can't exceed the shares held, and a purchase can't exceed the cash
  available. The CHECKs on `shares` and `cash` are the final guard.

## Code layout

```
src/main.cpp   menu loop
src/ui/        prompts, input checks, output   (ui.hpp, input.hpp)
src/db/        SQL through libpqxx             (db.hpp; db.cpp holds connect())
```

Each feature has one file in each layer: `auth`, `friends`, `lists`,
`portfolio`, `stocks`, `reviews`. UI files contain no SQL and DB files don't
print. Every query runs through `run_sql()` in `src/db/sql.hpp`, which binds
parameters and, when `STOCKNET_SHOW_SQL` is set, prints the query to stderr.

Queries are written inline in `src/db/*.cpp` by default. A query becomes a SQL
function in `functions.sql` only when it is:

1. heavy, multi-step computation that should run next to the data in one round
   trip (`get_stock_stats`, `get_pair_stats`, `predict_prices`), or
2. a business rule used in several places, including from other SQL
   (`can_user_access_list`, `get_accessible_lists`, `get_visible_reviews`).

## Design decisions

| Area | Decision |
|------|----------|
| Unified price view | Historical and user-entered prices share the `DailyPrices` table, marked by `is_historical`, so every price query sees both. |
| Trade price | Buys and sells execute at the symbol's latest close. Cost or proceeds = `round(quantity * close, 2)`. |
| Concurrency | Every cash or trade operation locks the portfolio row (`FOR UPDATE`) before checking cash or shares. Transfers lock both rows in id order to avoid deadlocks. |
| Atomic writes | A trade or cash movement updates the portfolio, the history row and its subtype row in one statement (a CTE chain). |
| Transfers | Both portfolios must belong to the user. History shows `TRANSFER_OUT` on the source and `TRANSFER_IN` on the destination. |
| Amounts | Positive, at most 2 decimals, validated before reaching SQL. |
| Valuation | Market value = shares * latest close, computed in one query (a LATERAL latest-close probe per holding). |
| New daily data | Any symbol may be recorded; a new symbol gets a Stocks row. Re-entering a user-entered date updates it; a historical date is rejected as read-only. |
| History periods | week/month/quarter/year/5years are measured back from the symbol's last trading day, since the data ends in 2018. |
| Prediction | Least-squares line of close against day over the last year of the symbol's data, projected over the next N weekdays, floored at 0.01. |
| Beta | Benchmark = equal-weighted average daily return of all symbols that traded that day. Returns are simple daily returns within the chosen interval. |
| CoV | `stddev_samp(close) / avg(close)` over the interval. |
| Matrix | Covariance and correlation of daily returns, over dates where both stocks have a return. The diagonal is the variance and 1. |
| Stats interval | A blank start or end date means the earliest or latest date in DailyPrices. |
| Cache | `get_stock_stats` and `get_pair_stats` read the cache first and compute only the missing symbols or pairs, in one set-based statement. |
| Friend requests | No duplicate requests in either direction. After a rejection, the rejected user waits 5 minutes before asking the same person again; the person who rejected may send a request right away. After an unfriend, the removed user waits 5 minutes and the remover does not. The waiting user is stored as `requester`, so one check covers both cases. |
| List visibility | Derived, not stored: `public` if `is_public`, `shared` if shared with at least one user, otherwise `private`. |
| List contents | Only the creator can change or delete a list; anyone with access can view it and its statistics. Adding a symbol already in the list adds to its shares. |
| Reviews | One review per (list, user); writing again edits it. The reviewer or the list creator can delete it. A creator can't review their own list. On a public list everyone sees every review; otherwise the creator sees all of them and other users see only their own. |
| Revoked access | If a list is unshared, the user's review stays, but they can no longer see the list or the review. The creator still sees it and can delete it. |

## Performance

- `DailyPrices (symbol, trade_date) INCLUDE (close)` makes latest-close lookups,
  per-stock returns, market returns and price history index-only scans. The
  index order feeds `lag()` without a sort.
- A partial index on `CashMovement (destination_portfolio_id)` serves incoming
  transfers.
- On the full dataset (about 620k rows), cold statistics for 10 stocks over 5
  years take about 350 ms, mostly building the market series; cached, about
  0.2 ms.
- `load.sql` inserts rows sorted by `(symbol, trade_date)` and then runs
  `VACUUM (ANALYZE)`. `reset_db.sh` builds the extra indexes after the load, so
  a full reset takes about 5 seconds.
