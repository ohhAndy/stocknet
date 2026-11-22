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
| 2 | Friendship `status` is limited to `PENDING / ACCEPTED / REJECTED / REMOVED` | It makes the 5-minute rule checkable. A resend is allowed when the status is REJECTED or REMOVED and `updated_at <= now() - interval '5 minutes'`. The app updates the existing row instead of inserting a new one. |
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

- **5-minute rule direction:** after A's request to B is rejected, can B send a request to A right away? The spec only restricts the re-sender. The schema supports either reading.
- **Beta benchmark:** the plan is the equal-weighted average daily return of all symbols. Say so in the report.
