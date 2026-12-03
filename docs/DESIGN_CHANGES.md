# Design changes from the original design

Repo name: `stocknet`. Schema: `sql/schema.sql`. Loader: `sql/load.sql`.
Both were tested on PostgreSQL 16 (the syntax is the same on 19): the full load, plus every constraint and trigger below.

## Revised relational schema (15 relations)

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
StockStatsCache(symbol, start_date, end_date, cov, beta, computed_at)      -- new
PairStatsCache(symbol_a, symbol_b, start_date, end_date, covariance, correlation, computed_at)  -- new
```

All relations are still in BCNF. Every nontrivial FD has the primary key as its determinant. The new
UNIQUE constraints, `(owner_username, name)` and `(creator_username, name)`, add candidate keys
but no non-key determinants.

## What changed and why

| # | Change | Why |
|---|--------|-----|
| 1 | Friendships has a unique index on `(LEAST(requester, requestee), GREATEST(requester, requestee))` and `CHECK (requester <> requestee)` | The PK `(requester, requestee)` allowed both (a,b) and (b,a). That broke your own "one record per unordered pair" assumption and allowed crossed requests. |
| 2 | Friendship `status` is limited to `PENDING / ACCEPTED / REJECTED / REMOVED` | It makes the 5-minute rule checkable. After a rejection, the rejected requester can resend to that person only when `updated_at <= now() - interval '5 minutes'`; the person who rejected can send a request right away. After an unfriend (REMOVED), the same rule applies to the removed user, and the remover can send a request right away. The app stores the removed user as `requester` so one check covers both cases. The app updates the existing row instead of inserting a new one. |
| 3 | New `StockStatsCache` and `PairStatsCache` tables | The spec requires caching stats. Per-pair caching lets a portfolio and a list containing the same two stocks share results. |
| 4 | Statement-level triggers on DailyPrices clear cached stats whose date range covers any inserted, updated or deleted price | Without this, the cache goes stale after new daily data is added. All symbols are cleared because Beta depends on the whole market. |
| 5 | Trigger blocks UPDATE and DELETE on `is_historical = TRUE` rows | The spec says historical data is read-only. |
| 6 | Money and prices use `NUMERIC`, volume uses `BIGINT` | REAL has rounding error on cash. INT caps at about 2.1B shares, and BIGINT removes the overflow risk at no real cost. |
| 7 | `timestamp` renamed to `trade_date` (DATE) | It avoids a type-name column, and the data is daily. |
| 8 | `TransactionHistory.kind` + composite FK `(transaction_id, kind)` from Trade and CashMovement | It enforces your "trade or cash movement, never both" assumption in the DB. The original design didn't enforce it. Tested: a CASH transaction can't get a Trade row. |
| 9 | Trade `kind` split into `side` (BUY/SELL). CashMovement `kind` became `movement` (DEPOSIT/WITHDRAWAL/TRANSFER) with `CHECK (movement = 'TRANSFER') = (destination IS NOT NULL)` | It avoids clashing with the ISA discriminator and makes invalid transfers impossible. |
| 10 | `password` became `password_hash` + `password_salt` | No plaintext passwords. Use PG's built-in `sha256()`. pgcrypto isn't available because PG was built without OpenSSL. |
| 11 | Portfolios and StockLists gained a `name`, unique per user | Users need a way to tell their portfolios and lists apart in the CLI. |
| 12 | CHECKs added: `cash >= 0`, `shares > 0`, `quantity > 0`, `price > 0`, `high >= low`, review text non-empty and at most 4000 chars | These reject bad data at the DB instead of trusting the app. HoldsStock rows are deleted when shares reach 0. |
| 13 | Every FK has an explicit ON DELETE rule. Deleting a list cascades to its items, shares and reviews | The spec requires that deleting a list deletes its reviews. |
| 14 | Secondary indexes on FK and lookup columns | These cover common queries such as a user's portfolios, incoming requests and lists shared with a user. |

## Still enforced in the app, not the DB

These rules need cross-table checks, which a CHECK can't do. Put them in the C++ transaction (or a SQL function) and say so in the report:
- Only a friend of the creator can be added to SharedWith.
- A review can only be written on a list accessible to the reviewer.
- A transfer's destination must be another portfolio of the same owner.
- A sale can't exceed the shares held, and a buy can't exceed the cash available. The CHECKs on `shares` and `cash` will throw if this is violated, but give the user a clean error.

## Open questions for you

- ~~5-minute rule direction~~ Decided: the cooldown applies only to a requester who was rejected, and only toward the person who rejected them. B can send to A right away. Following the spec ("the five-minute limit is also applied to requests from deleted friends"), an unfriend works the same way: the removed user waits 5 minutes, the remover does not.
- **Beta benchmark:** the plan is the equal-weighted average daily return of all symbols. Say so in the report.

## Portfolios, market data, stats and reviews

Code: `src/ui/portfolio.cpp`, `src/ui/stocks.cpp`, `src/ui/reviews.cpp` (UI)
and `src/db/portfolio.cpp`, `src/db/stocks.cpp`, `src/db/reviews.cpp` (DB
layer, declared in `src/db/db.hpp`). Menu options 14–30.

## Code layout and where SQL lives

```
src/main.cpp   menu loop
src/ui/        prompts, input checks, output   (ui.hpp, input.hpp)
src/db/        SQL through libpqxx             (db.hpp; db.cpp holds connect())
```

Each feature has one file in each layer with the same name: `auth`,
`friends`, `lists`, `portfolio`, `stocks`, `reviews`. Files include headers
by their path from `src/` (`#include "db/db.hpp"`). UI files never contain
SQL, and DB files never print. The one exception is `src/db/sql.hpp`: every
query runs through its `run_sql()`, which echoes the query to stderr when
`STOCKNET_SHOW_SQL` is set, for the demo.

Queries are written inline in the `src/db/*.cpp` files by default. A query becomes
a SQL function in `functions.sql` only when it is:

1. heavy, multi-step computation that should run next to the data in one
   round trip (`get_stock_stats`, `get_pair_stats`, `predict_prices`), or
2. a business rule reused in several places, especially from other SQL
   (`can_user_access_list`, `get_accessible_lists`, `get_visible_reviews`).

Each rule is defined once. For example, the list access rule is used by the
C++ code and by `get_visible_reviews` through the same SQL function. For
simple lookups the choice has no measurable speed impact: both forms are one
round trip with the same plan. The stats functions are where SQL functions pay
off, because they avoid shipping price rows to the app.

### Design decisions (worth stating in the report)

| Area | Decision |
|------|----------|
| Trade price | Buys and sells execute at the symbol's **latest close** in DailyPrices (historical or user-entered). Cost/proceeds = `round(quantity * close, 2)`. |
| Concurrency | Every cash/trade operation locks the portfolio row (`FOR UPDATE`) before checking cash or shares. Transfers lock both rows in id order to avoid deadlocks. |
| Transfers | Both portfolios must belong to the logged-in user. History shows `TRANSFER_OUT` on the source and `TRANSFER_IN` on the destination. |
| Amounts | Positive, at most 2 decimals, validated in C++ before reaching SQL. |
| Valuation | Market value = shares × latest close, in a single query (LATERAL latest-close probe per holding, no N+1). |
| New daily data | Any symbol may be recorded; a new symbol gets a Stocks row. Re-entering a user-entered date updates it; a historical date is rejected as read-only. |
| History periods | week/month/quarter/year/5years are measured back from the **symbol's last trading day**, not today (the data ends in 2018). |
| Prediction | Least-squares line of close vs. calendar day over the last year of the symbol's data, projected over the next N weekdays, floored at 0.01. This is the "simple technique" for the report. |
| Beta | Answers the open question below: benchmark = equal-weighted average daily return of all symbols that traded that day. Returns are simple daily returns computed inside the chosen window. |
| CoV | `stddev_samp(close) / avg(close)` over the window (sample estimators throughout). |
| Matrix | Covariance and correlation of daily returns, using only dates where both stocks have a return. Diagonal = variance and 1. |
| Stats range | Blank start/end default to the earliest/latest date in DailyPrices, so default requests share cache keys. |
| Cache | `get_stock_stats` / `get_pair_stats` (functions.sql) read the cache first and compute only missing symbols/pairs in one set-based statement. The market series is built only on a miss. Symbols with no data are cached as NULL. A pair cached for a portfolio is reused by any list with the same two stocks (tested). The diagonal is computed each call, because `PairStatsCache` requires `symbol_a < symbol_b`; it is cheap. |
| Review visibility | `get_visible_reviews`: the viewer must be able to access the list. Public list: all reviews. Otherwise the creator sees all, and others see only their own. |
| Review edit/delete | One review per (list, user); writing again edits it (`updated_at` bumped). The reviewer or the list creator can delete. A creator can't review their own list. |

### Performance work

- `daily_prices_symbol_date_close` on `DailyPrices (symbol, trade_date) INCLUDE (close)`.
  Market returns, per-stock returns, latest close and price history become
  index-only scans. The index order feeds `lag()` with no sort. On 652k
  rows (500 symbols × 5 years), market returns run with 0 heap fetches.
- `cash_movement_by_destination` (partial) serves incoming transfers in
  history and the FK cascade.
- Measured on that dataset: cold stats for 10 stocks over 5 years take
  about 350 ms (mostly the market series). Cached: 0.2 ms. 45 pairs cold:
  about 35 ms.
- `load.sql` inserts sorted by `(symbol, trade_date)` with larger
  `work_mem`, then runs `VACUUM (ANALYZE)` so the visibility map is set for
  index-only scans. `reset_db.sh` now runs `functions.sql` and `indexes.sql`
  **after** the load, so those indexes are built once in bulk. Full reset of
  652k rows takes about 5 s.

### Needs a team decision

1. ~~List contents have no owner.~~ Done: menu 31–34 add and remove stocks
   (adding to an existing symbol adds shares; removing with a blank count
   removes the whole position), view a list with latest-close values, and
   delete a list. Only the creator can change or delete a list; anyone with
   access can view it. Deleting cascades to items, shares and reviews.
2. ~~`db::list_reviews_for_list` ignores visibility.~~ Removed, along with
   the other unused functions (`user_exists`, `can_user_review_list`, the C++
   copy of `can_user_access_list`, and the SQL `get_accepted_friends`).
3. ~~Can a creator review their own list?~~ Decided: no. `db::write_review`
   returns `OwnList`.
4. ~~Reviews after access is revoked~~ Decided: they stay. The reviewer can
   no longer see the list or the review; the creator still sees all reviews
   and can delete them.
5. **libpqxx version.** Every query goes through `run_sql()` in
   `src/db/sql.hpp`, which calls `exec_params`. That call is deprecated in
   libpqxx 7.x and 8 (it compiles with warnings) but still works. Once we
   confirm the lab machine's version, moving to `exec(query, pqxx::params{...})`
   is a one-line change in `run_sql()`.
6. **Possible next optimisation.** The market return series is rebuilt on
   every cache miss. A table of market daily returns, maintained by the same
   DailyPrices trigger, would make a cold miss cost about as much as a cached
   read. It isn't needed at current sizes.
