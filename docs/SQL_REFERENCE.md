# SQL reference

For each function in the project spec, this lists the SQL the app runs for it:
the menu option, the spec requirement, the C++ function that sends the SQL, and
the SQL itself. It is meant for the live demo ("show the SQL queries used to
implement each of these functions") and as a report appendix.

The SQL below is what `STOCKNET_SHOW_SQL=1 bin/stocknet` prints, so the same
text appears on screen during the demo. `$1, $2, ...` are bound parameters:
user input never becomes part of the SQL text. Each menu option runs in
one transaction (`pqxx::work`, or `pqxx::read_transaction` for reads), so
a failed check rolls back everything before it.

To demo: `scripts/reset_db.sh <csv> && scripts/seed_demo.sh`, then
`STOCKNET_SHOW_SQL=1 bin/stocknet`. The seed's users all have the password
`demo`.

## Index

| Spec requirement | Menu | Section |
|---|---|---|
| Register, log in | 1, 2 | [Accounts](#accounts) |
| Create and list portfolios, market value | 14, 15 | [Portfolios](#portfolios) |
| Examine a portfolio (cash, holdings, values) | 16 | [Portfolios](#16-view-portfolio-holdings) |
| Deposit and withdraw cash | 17, 18 | [Cash](#cash) |
| Move cash between portfolios | 19 | [Cash](#19-transfer-cash-between-portfolios) |
| Record stocks bought and sold | 20, 21 | [Trades](#trades) |
| Transaction history | 22 | [Trades](#22-portfolio-transaction-history) |
| Record new daily stock data, unified view | 23 | [Stock data](#23-record-daily-stock-price) |
| Historical prices over an interval | 24 | [Stock data](#24-stock-price-history) |
| Future price prediction | 25 | [Stock data](#25-predict-stock-prices) |
| Portfolio statistics (CoV, Beta, covariance/correlation), cached | 26 | [Statistics](#statistics) |
| Stock list statistics | 27 | [Statistics](#27-stock-list-statistics) |
| Send, accept/reject, remove friends; 5-minute rule | 4, 5, 6 | [Friends](#friends) |
| View friends, incoming and outgoing requests | 7, 8, 35 | [Friends](#7-8-35-view-friends-and-requests) |
| Create, share, make public, delete stock lists | 9–12, 34 | [Stock lists](#stock-lists) |
| View accessible lists tagged private/shared/public | 13 | [Stock lists](#13-list-accessible-lists) |
| Stock list contents | 31, 32, 33 | [Stock lists](#31-32-33-list-contents) |
| Write/edit, delete, view reviews | 28, 29, 30 | [Reviews](#reviews) |

---

## Accounts

### 1. Register

> Register for an account and log in.

[`db::create_user`](../src/db/auth.cpp). The salt (`$2`) is 16 random bytes
made in C++. Only the salted SHA-256 hash is stored.

```sql
INSERT INTO Users (username, password_hash, password_salt)
VALUES ($1, encode(sha256(convert_to($2 || $3, 'UTF8')), 'hex'), $2);
```

A taken username fails on the primary key, and the app reports "Registration failed."

### 2. Log in

[`db::authenticate_user`](../src/db/auth.cpp)

```sql
SELECT password_hash = encode(sha256(convert_to(password_salt || $2, 'UTF8')), 'hex') AS ok
FROM Users
WHERE username = $1;
```

---

## Portfolios

### 14. Create portfolio

> Access their portfolios. A user may have one or more portfolios.

[`db::create_portfolio`](../src/db/portfolio.cpp). `UNIQUE (owner_username, name)` rejects
duplicate names.

```sql
INSERT INTO Portfolios (owner_username, name)
VALUES ($1, $2)
RETURNING portfolio_id;
```

### 15. List portfolios

> Get the estimated present market value of the portfolio, the individual stock
> holdings, and the cash account. [...] based on the last close price we have
> available.

[`db::list_portfolios`](../src/db/portfolio.cpp). The `LATERAL` subquery finds each
holding's latest close with one index probe on `(symbol, trade_date)`. There is
no query per holding.

```sql
SELECT p.portfolio_id,
       p.name,
       p.cash::text AS cash,
       round(coalesce(sum(h.shares * lp.close), 0), 2)::text AS stock_value,
       (p.cash + round(coalesce(sum(h.shares * lp.close), 0), 2))::text AS total_value
FROM Portfolios p
LEFT JOIN HoldsStock h ON h.portfolio_id = p.portfolio_id
LEFT JOIN LATERAL (
  SELECT d.close
  FROM DailyPrices d
  WHERE d.symbol = h.symbol
  ORDER BY d.trade_date DESC
  LIMIT 1
) lp ON TRUE
WHERE p.owner_username = $1
GROUP BY p.portfolio_id
ORDER BY p.name;
```

### 16. View portfolio holdings

> Examine the portfolio. The portfolio display should show the total amount of
> cash, and the holdings of each of the stocks.

[`db::get_holdings`](../src/db/portfolio.cpp). `owner_username = $2` keeps
other users' portfolios private.

```sql
SELECT h.symbol,
       h.shares,
       lp.close::text AS last_close,
       lp.trade_date::text AS last_date,
       round(h.shares * lp.close, 2)::text AS market_value
FROM Portfolios p
LEFT JOIN HoldsStock h ON h.portfolio_id = p.portfolio_id
LEFT JOIN LATERAL (
  SELECT d.close, d.trade_date
  FROM DailyPrices d
  WHERE d.symbol = h.symbol
  ORDER BY d.trade_date DESC
  LIMIT 1
) lp ON TRUE
WHERE p.portfolio_id = $1
  AND p.owner_username = $2
ORDER BY h.symbol;
```

---

## Cash

Every cash change writes the `Portfolios.cash` update, the `TransactionHistory`
row and its `CashMovement` subtype row in **one statement** (a CTE chain). They
all succeed or none do. `CHECK (cash >= 0)` is the final guard against
overdrafts.

### 17. Deposit cash

> Deposit and withdraw cash from the cash account.

[`db::deposit_cash`](../src/db/portfolio.cpp). If the portfolio isn't the
user's, `p` is empty and nothing is inserted (0 rows).

```sql
WITH p AS (
  UPDATE Portfolios
  SET cash = cash + $3::numeric
  WHERE portfolio_id = $1
    AND owner_username = $2
  RETURNING portfolio_id
), th AS (
  INSERT INTO TransactionHistory (portfolio_id, kind)
  SELECT portfolio_id, 'CASH'
  FROM p
  RETURNING transaction_id
)
INSERT INTO CashMovement (transaction_id, movement, amount)
SELECT transaction_id, 'DEPOSIT', $3::numeric
FROM th;
```

### 18. Withdraw cash

[`db::withdraw_cash`](../src/db/portfolio.cpp). First it locks the row and checks the balance:

```sql
SELECT cash >= $3::numeric AS enough
FROM Portfolios
WHERE portfolio_id = $1
  AND owner_username = $2
FOR UPDATE;
```

Then, still in the same transaction:

```sql
WITH p AS (
  UPDATE Portfolios
  SET cash = cash - $2::numeric
  WHERE portfolio_id = $1
  RETURNING portfolio_id
), th AS (
  INSERT INTO TransactionHistory (portfolio_id, kind)
  SELECT portfolio_id, 'CASH'
  FROM p
  RETURNING transaction_id
)
INSERT INTO CashMovement (transaction_id, movement, amount)
SELECT transaction_id, 'WITHDRAWAL', $2::numeric
FROM th;
```

### 19. Transfer cash between portfolios

> The owner can also deposit more money from cash accounts in other portfolios.

[`db::transfer_cash`](../src/db/portfolio.cpp). Both portfolios must belong to
the user. Rows are locked in id order (`ORDER BY portfolio_id`), so two
opposite transfers can't deadlock.

```sql
SELECT portfolio_id, cash >= $4::numeric AS enough
FROM Portfolios
WHERE portfolio_id IN ($1, $2)
  AND owner_username = $3
ORDER BY portfolio_id
FOR UPDATE;
```

```sql
WITH moved AS (
  UPDATE Portfolios
  SET cash = cash + CASE WHEN portfolio_id = $1 THEN -$3::numeric ELSE $3::numeric END
  WHERE portfolio_id IN ($1, $2)
  RETURNING portfolio_id
), th AS (
  INSERT INTO TransactionHistory (portfolio_id, kind)
  SELECT $1, 'CASH'
  WHERE (SELECT count(*) FROM moved) = 2
  RETURNING transaction_id
)
INSERT INTO CashMovement (transaction_id, movement, amount, destination_portfolio_id)
SELECT transaction_id, 'TRANSFER', $3::numeric, $2
FROM th;
```

---

## Trades

### 20. Buy stock

> Record stocks bought and sold, i.e., changing the cash and stock holdings in
> the portfolio.

[`db::buy_stock`](../src/db/portfolio.cpp). Trades execute at the latest close.
The first query locks the portfolio (`FOR UPDATE OF p`) and checks, in one
round trip, that the symbol exists, that it has a price, and that the cash covers it:

```sql
SELECT EXISTS (SELECT 1 FROM Stocks WHERE symbol = $3) AS known,
       lp.close::text AS price,
       lp.trade_date::text AS price_date,
       round($4::int * lp.close, 2)::text AS total,
       p.cash >= round($4::int * lp.close, 2) AS enough
FROM Portfolios p
LEFT JOIN LATERAL (
  SELECT d.close, d.trade_date
  FROM DailyPrices d
  WHERE d.symbol = $3
  ORDER BY d.trade_date DESC
  LIMIT 1
) lp ON TRUE
WHERE p.portfolio_id = $1
  AND p.owner_username = $2
FOR UPDATE OF p;
```

Then one statement updates cash, upserts the holding and records the trade:

```sql
WITH p AS (
  UPDATE Portfolios
  SET cash = cash - $5::numeric
  WHERE portfolio_id = $1
  RETURNING portfolio_id
), h AS (
  INSERT INTO HoldsStock (portfolio_id, symbol, shares)
  SELECT portfolio_id, $2, $3
  FROM p
  ON CONFLICT (portfolio_id, symbol)
  DO UPDATE SET shares = HoldsStock.shares + EXCLUDED.shares
  RETURNING portfolio_id
), th AS (
  INSERT INTO TransactionHistory (portfolio_id, kind)
  SELECT portfolio_id, 'TRADE'
  FROM h
  RETURNING transaction_id
)
INSERT INTO Trade (transaction_id, symbol, side, quantity, execution_price)
SELECT transaction_id, $2, 'BUY', $3, $4::numeric
FROM th;
```

### 21. Sell stock

[`db::sell_stock`](../src/db/portfolio.cpp). The check reads the shares held:

```sql
SELECT h.shares,
       lp.close::text AS price,
       lp.trade_date::text AS price_date,
       round($4::int * lp.close, 2)::text AS total
FROM Portfolios p
LEFT JOIN HoldsStock h ON h.portfolio_id = p.portfolio_id
  AND h.symbol = $3
LEFT JOIN LATERAL (
  SELECT d.close, d.trade_date
  FROM DailyPrices d
  WHERE d.symbol = $3
  ORDER BY d.trade_date DESC
  LIMIT 1
) lp ON TRUE
WHERE p.portfolio_id = $1
  AND p.owner_username = $2
FOR UPDATE OF p;
```

A partial sale decrements the holding, and a full sale deletes it, because
`CHECK (shares > 0)` doesn't allow zero rows. Only one of `dec` and `del`
matches a row:

```sql
WITH p AS (
  UPDATE Portfolios
  SET cash = cash + $5::numeric
  WHERE portfolio_id = $1
  RETURNING portfolio_id
), dec AS (
  UPDATE HoldsStock
  SET shares = shares - $3
  WHERE portfolio_id = $1
    AND symbol = $2
    AND shares > $3
  RETURNING portfolio_id
), del AS (
  DELETE FROM HoldsStock
  WHERE portfolio_id = $1
    AND symbol = $2
    AND shares = $3
  RETURNING portfolio_id
), th AS (
  INSERT INTO TransactionHistory (portfolio_id, kind)
  SELECT portfolio_id, 'TRADE'
  FROM p
  RETURNING transaction_id
)
INSERT INTO Trade (transaction_id, symbol, side, quantity, execution_price)
SELECT transaction_id, $2, 'SELL', $3, $4::numeric
FROM th;
```

### 22. Portfolio transaction history

[`db::list_transactions`](../src/db/portfolio.cpp). It first checks ownership
(`SELECT 1 FROM Portfolios WHERE portfolio_id = $1 AND owner_username = $2`).
The history joins the `TransactionHistory` supertype to its two subtypes and
adds incoming transfers, which are stored once, on the sending portfolio:

```sql
SELECT x.transaction_id,
       x.created_at::text AS created_at,
       x.action,
       x.symbol,
       x.quantity,
       x.price::text AS price,
       x.cash_delta::text AS cash_delta,
       x.other_portfolio_id
FROM (
  SELECT th.transaction_id,
         th.created_at,
         CASE WHEN t.side IS NOT NULL THEN t.side WHEN cm.movement = 'TRANSFER' THEN 'TRANSFER_OUT' ELSE cm.movement END AS action,
         t.symbol,
         t.quantity,
         t.execution_price AS price,
         CASE WHEN t.side = 'BUY' THEN -round(t.quantity * t.execution_price, 2) WHEN t.side = 'SELL' THEN round(t.quantity * t.execution_price, 2) WHEN cm.movement = 'DEPOSIT' THEN cm.amount ELSE -cm.amount END AS cash_delta,
         cm.destination_portfolio_id AS other_portfolio_id
  FROM TransactionHistory th
  LEFT JOIN Trade t ON t.transaction_id = th.transaction_id
  LEFT JOIN CashMovement cm ON cm.transaction_id = th.transaction_id
  WHERE th.portfolio_id = $1
  UNION ALL
  SELECT th.transaction_id,
         th.created_at,
         'TRANSFER_IN',
         NULL,
         NULL,
         NULL,
         cm.amount,
         th.portfolio_id
  FROM CashMovement cm
  JOIN TransactionHistory th ON th.transaction_id = cm.transaction_id
  WHERE cm.destination_portfolio_id = $1
) x
ORDER BY x.created_at DESC, x.transaction_id DESC
LIMIT $2;
```

---

## Stock data

### Unified view of historical and new data

> Integrate stock information from the historical data (which is read-only) and
> from the new daily stock information to provide a unified view.

`DailyPrices` holds both kinds of row and marks each with `is_historical`, so
every query that reads prices (valuation, history, statistics, prediction)
sees both automatically. A trigger in [`sql/schema.sql`](../sql/schema.sql)
makes the historical rows read-only:

```sql
CREATE FUNCTION protect_historical_prices() RETURNS trigger AS $$
BEGIN
    IF OLD.is_historical THEN
        RAISE EXCEPTION 'historical price (%, %) is read-only', OLD.symbol, OLD.trade_date;
    END IF;
    IF TG_OP = 'DELETE' THEN
        RETURN OLD;
    END IF;
    RETURN NEW;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER daily_prices_read_only_history
    BEFORE UPDATE OR DELETE ON DailyPrices
    FOR EACH ROW EXECUTE FUNCTION protect_historical_prices();
```

### 23. Record daily stock price

> Record new daily stock information, beyond that in the historic data.

[`db::record_daily_price`](../src/db/stocks.cpp). A new symbol gets a `Stocks`
row. Re-entering a user-entered date updates it. A historical date is left
alone (`WHERE NOT is_historical`), so `RETURNING` gives no row and the app
reports "read-only". `xmax = 0` is true only for a freshly inserted row, so it
tells an insert from an update.

```sql
INSERT INTO Stocks (symbol)
VALUES ($1)
ON CONFLICT DO NOTHING;
```

```sql
INSERT INTO DailyPrices (symbol, trade_date, open, high, low, close, volume, is_historical)
VALUES ($1, $2::date, $3::numeric, $4::numeric, $5::numeric, $6::numeric, $7::bigint, FALSE)
ON CONFLICT (symbol, trade_date)
DO UPDATE SET open = EXCLUDED.open, high = EXCLUDED.high, low = EXCLUDED.low, close = EXCLUDED.close, volume = EXCLUDED.volume
WHERE NOT DailyPrices.is_historical
RETURNING (xmax = 0) AS inserted;
```

New prices also clear any cached statistics they affect (see
[Cache invalidation](#cache-invalidation)).

### 24. Stock price history

> Select any stock to generate a graph of the stock's past value (the close
> price) for some interval of time [...] a week, a month, a quarter, a year, and
> five years.

[`db::price_history`](../src/db/stocks.cpp). The period maps to `$2` (`7 days`,
`1 month`, `3 months`, `1 year`, `5 years`) and is measured back from the
symbol's last trading day, because the data ends in 2018. The UI draws the
chart from these rows.

```sql
SELECT trade_date::text AS trade_date,
       open::text AS open,
       high::text AS high,
       low::text AS low,
       close::text AS close,
       volume::text AS volume
FROM DailyPrices
WHERE symbol = $1
  AND trade_date > ((SELECT max(trade_date) FROM DailyPrices WHERE symbol = $1) - $2::interval)::date
ORDER BY trade_date;
```

### 25. Predict stock prices

> Create (or use) a tool that predicts the future value (close price) of a
> stock from its past.

[`db::predict_prices`](../src/db/stocks.cpp) calls a SQL function:

```sql
SELECT trade_date::text AS trade_date,
       predicted_close::text AS predicted_close
FROM predict_prices($1, $2);
```

`predict_prices` in [`sql/functions.sql`](../sql/functions.sql) fits a
least-squares line (`regr_slope`, `regr_intercept`) of close against day over
the last year of the symbol's data. It then extends the line over the next
`p_days` weekdays, with a floor of 0.01.

```sql
CREATE OR REPLACE FUNCTION predict_prices(p_symbol VARCHAR, p_days INT,
                                          p_lookback INTERVAL DEFAULT INTERVAL '1 year')
RETURNS TABLE(trade_date DATE, predicted_close NUMERIC) AS $$
    WITH last AS (
        SELECT max(dp.trade_date) AS d FROM DailyPrices dp WHERE dp.symbol = p_symbol
    ),
    fit AS (
        SELECT regr_slope(dp.close::float8, (dp.trade_date - l.d)::float8)     AS slope,
               regr_intercept(dp.close::float8, (dp.trade_date - l.d)::float8) AS intercept
        FROM DailyPrices dp, last l
        WHERE dp.symbol = p_symbol
          AND dp.trade_date > (l.d - p_lookback)::date
    ),
    future AS (
        SELECT l.d + i AS d, i AS offset_days
        FROM last l, generate_series(1, p_days * 2 + 7) AS i
        WHERE extract(isodow FROM l.d + i) < 6
        ORDER BY i
        LIMIT GREATEST(p_days, 0)
    )
    SELECT f.d,
           round(GREATEST(fit.intercept + fit.slope * f.offset_days, 0.01)::numeric, 2)
    FROM future f, fit
    WHERE fit.slope IS NOT NULL
    ORDER BY f.d;
$$ LANGUAGE sql STABLE;
```

---

## Statistics

> The coefficient of variation and the Beta of each stock. The
> covariance/correlation matrix of the stocks in the portfolio. [...] over any
> interval of time [...] do the computation within the database [...] these
> can take some time to compute, so they should be cached.

### 26. Portfolio statistics

[`db::portfolio_stats`](../src/db/stocks.cpp) and `build_report`. A blank start
or end date means the earliest or latest date in the data:

```sql
SELECT s::text AS start_date, e::text AS end_date, s <= e AS ordered
FROM (
  SELECT coalesce($1::date, (SELECT min(trade_date) FROM DailyPrices)) AS s,
         coalesce($2::date, (SELECT max(trade_date) FROM DailyPrices)) AS e
) x;
```

After an ownership check (`SELECT 1 FROM Portfolios WHERE portfolio_id = $1 AND
owner_username = $2`), it runs two queries. The portfolio's symbols are passed
to the SQL functions as an array. All the computation happens in PostgreSQL,
and only one row per stock or pair comes back.

```sql
SELECT s.symbol, i.shares, s.cov, s.beta, s.from_cache
FROM get_stock_stats(ARRAY(
  SELECT s.symbol
  FROM (
    SELECT symbol, shares
    FROM HoldsStock
    WHERE portfolio_id = $1
  ) s
)::varchar[], $2::date, $3::date) s
JOIN (
  SELECT symbol, shares
  FROM HoldsStock
  WHERE portfolio_id = $1
) i ON i.symbol = s.symbol
ORDER BY s.symbol;
```

```sql
SELECT symbol_a, symbol_b, covariance, correlation, from_cache
FROM get_pair_stats(ARRAY(
  SELECT s.symbol
  FROM (
    SELECT symbol, shares
    FROM HoldsStock
    WHERE portfolio_id = $1
  ) s
)::varchar[], $2::date, $3::date);
```

Run it twice with the same dates: the second run reports every value as
cached (`from_cache`). The cache key is (symbol or pair, start, end), so a
pair cached for a portfolio is reused by any list with the same two stocks.

### 27. Stock list statistics

> For any stock list accessible to a user [...] the user should be able to
> access its statistics.

[`db::list_stats`](../src/db/stocks.cpp). Same two queries with `ListItems WHERE
list_id = $1` as the source. The access check uses the shared rule:

```sql
SELECT can_user_access_list($1, $2) AS ok;
```

### The statistics functions

From [`sql/functions.sql`](../sql/functions.sql). Definitions:

- **CoV** = `stddev_samp(close) / avg(close)` over the interval.
- **Beta** = `covar_samp(stock return, market return) / var_samp(market return)`,
  using daily simple returns. The market is the equal-weighted average daily
  return of all symbols.
- **Matrix**: `covar_samp` and `corr` of two stocks' daily returns, over dates
  where both have a return. The diagonal is the variance, and 1.

Daily returns use the `lag` window function:

```sql
CREATE OR REPLACE FUNCTION daily_returns(p_symbols VARCHAR[], p_start DATE, p_end DATE)
RETURNS TABLE(symbol VARCHAR, trade_date DATE, ret DOUBLE PRECISION) AS $$
    SELECT x.symbol, x.trade_date, x.ret
    FROM (
        SELECT dp.symbol,
               dp.trade_date,
               dp.close::float8
                 / lag(dp.close::float8) OVER (PARTITION BY dp.symbol ORDER BY dp.trade_date)
                 - 1 AS ret
        FROM DailyPrices dp
        WHERE dp.symbol = ANY (p_symbols)
          AND dp.trade_date BETWEEN p_start AND p_end
    ) x
    WHERE x.ret IS NOT NULL;
$$ LANGUAGE sql STABLE;

CREATE OR REPLACE FUNCTION market_returns(p_start DATE, p_end DATE)
RETURNS TABLE(trade_date DATE, ret DOUBLE PRECISION) AS $$
    SELECT x.trade_date, avg(x.ret)
    FROM (
        SELECT dp.trade_date,
               dp.close::float8
                 / lag(dp.close::float8) OVER (PARTITION BY dp.symbol ORDER BY dp.trade_date)
                 - 1 AS ret
        FROM DailyPrices dp
        WHERE dp.trade_date BETWEEN p_start AND p_end
    ) x
    WHERE x.ret IS NOT NULL
    GROUP BY x.trade_date;
$$ LANGUAGE sql STABLE;
```

`get_stock_stats` finds the symbols that aren't cached yet, computes all of
them in one set-based `INSERT`, and then returns everything from the cache.
`computed_at < now()` is true for rows cached by an earlier transaction:
`now()` is fixed at the start of a transaction, so a row computed in this call
counts as fresh.

```sql
CREATE OR REPLACE FUNCTION get_stock_stats(p_symbols VARCHAR[], p_start DATE, p_end DATE)
RETURNS TABLE(symbol VARCHAR, cov DOUBLE PRECISION, beta DOUBLE PRECISION, from_cache BOOLEAN) AS $$
#variable_conflict use_column
DECLARE
    v_missing VARCHAR[];
BEGIN
    SELECT array_agg(DISTINCT s.sym)
      INTO v_missing
      FROM unnest(p_symbols) AS s(sym)
     WHERE NOT EXISTS (
        SELECT 1 FROM StockStatsCache c
         WHERE c.symbol = s.sym AND c.start_date = p_start AND c.end_date = p_end);

    IF v_missing IS NOT NULL THEN
        INSERT INTO StockStatsCache (symbol, start_date, end_date, cov, beta)
        SELECT m.sym, p_start, p_end, cv.cov, bt.beta
        FROM unnest(v_missing) AS m(sym)
        LEFT JOIN (
            SELECT dp.symbol,
                   stddev_samp(dp.close::float8) / NULLIF(avg(dp.close::float8), 0) AS cov
            FROM DailyPrices dp
            WHERE dp.symbol = ANY (v_missing)
              AND dp.trade_date BETWEEN p_start AND p_end
            GROUP BY dp.symbol
        ) cv ON cv.symbol = m.sym
        LEFT JOIN (
            SELECT r.symbol,
                   covar_samp(r.ret, mk.ret) / NULLIF(var_samp(mk.ret), 0) AS beta
            FROM daily_returns(v_missing, p_start, p_end) r
            JOIN market_returns(p_start, p_end) mk ON mk.trade_date = r.trade_date
            GROUP BY r.symbol
        ) bt ON bt.symbol = m.sym
        ON CONFLICT DO NOTHING;
    END IF;

    RETURN QUERY
    SELECT c.symbol, c.cov, c.beta, c.computed_at < now()
    FROM StockStatsCache c
    WHERE c.symbol = ANY (p_symbols)
      AND c.start_date = p_start
      AND c.end_date = p_end
    ORDER BY c.symbol;
END;
$$ LANGUAGE plpgsql;
```

`get_pair_stats` does the same for each pair `a < b`. The diagonal is computed
on every call, because the cache stores only `a < b`.

```sql
CREATE OR REPLACE FUNCTION get_pair_stats(p_symbols VARCHAR[], p_start DATE, p_end DATE)
RETURNS TABLE(symbol_a VARCHAR, symbol_b VARCHAR,
              covariance DOUBLE PRECISION, correlation DOUBLE PRECISION,
              from_cache BOOLEAN) AS $$
#variable_conflict use_column
DECLARE
    v_syms VARCHAR[];
BEGIN
    SELECT array_agg(DISTINCT s.sym) INTO v_syms FROM unnest(p_symbols) AS s(sym);
    IF v_syms IS NULL THEN
        RETURN;
    END IF;

    IF EXISTS (
        SELECT 1
        FROM unnest(v_syms) a(sym) JOIN unnest(v_syms) b(sym) ON a.sym < b.sym
        WHERE NOT EXISTS (
            SELECT 1 FROM PairStatsCache c
             WHERE c.symbol_a = a.sym AND c.symbol_b = b.sym
               AND c.start_date = p_start AND c.end_date = p_end))
    THEN
        INSERT INTO PairStatsCache (symbol_a, symbol_b, start_date, end_date, covariance, correlation)
        WITH r AS MATERIALIZED (
            SELECT * FROM daily_returns(v_syms, p_start, p_end)
        ),
        pairs AS (
            SELECT a.sym AS a, b.sym AS b
            FROM unnest(v_syms) a(sym) JOIN unnest(v_syms) b(sym) ON a.sym < b.sym
            WHERE NOT EXISTS (
                SELECT 1 FROM PairStatsCache c
                 WHERE c.symbol_a = a.sym AND c.symbol_b = b.sym
                   AND c.start_date = p_start AND c.end_date = p_end)
        )
        SELECT p.a, p.b, p_start, p_end, covar_samp(ra.ret, rb.ret), corr(ra.ret, rb.ret)
        FROM pairs p
        LEFT JOIN r ra ON ra.symbol = p.a
        LEFT JOIN r rb ON rb.symbol = p.b AND rb.trade_date = ra.trade_date
        GROUP BY p.a, p.b
        ON CONFLICT DO NOTHING;
    END IF;

    RETURN QUERY
    SELECT c.symbol_a, c.symbol_b, c.covariance, c.correlation, c.computed_at < now()
    FROM PairStatsCache c
    WHERE c.symbol_a = ANY (v_syms)
      AND c.symbol_b = ANY (v_syms)
      AND c.start_date = p_start
      AND c.end_date = p_end
    UNION ALL
    SELECT r.symbol, r.symbol, var_samp(r.ret),
           CASE WHEN var_samp(r.ret) > 0 THEN 1.0::float8 END, FALSE
    FROM daily_returns(v_syms, p_start, p_end) r
    GROUP BY r.symbol
    ORDER BY 1, 2;
END;
$$ LANGUAGE plpgsql;
```

### Cache invalidation

From [`sql/schema.sql`](../sql/schema.sql). Any insert, update or delete in
`DailyPrices` drops the cached results whose interval covers a changed date.
The triggers are statement-level and read the changed rows from a transition
table, so a bulk load runs one `DELETE`, not one per row. Every symbol is
invalidated, because Beta uses the whole market.

```sql
CREATE FUNCTION invalidate_stats_cache() RETURNS trigger AS $$
DECLARE
    lo DATE;
    hi DATE;
BEGIN
    SELECT min(trade_date), max(trade_date) INTO lo, hi FROM changed_rows;
    IF lo IS NOT NULL THEN
        DELETE FROM StockStatsCache WHERE start_date <= hi AND end_date >= lo;
        DELETE FROM PairStatsCache  WHERE start_date <= hi AND end_date >= lo;
    END IF;
    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

CREATE TRIGGER daily_prices_invalidate_cache_ins
    AFTER INSERT ON DailyPrices
    REFERENCING NEW TABLE AS changed_rows
    FOR EACH STATEMENT EXECUTE FUNCTION invalidate_stats_cache();
-- ..._upd (AFTER UPDATE, NEW TABLE) and ..._del (AFTER DELETE, OLD TABLE) are the same.
```

---

## Friends

`Friendships` keeps one row per unordered pair, enforced by a unique index on
`(LEAST(requester, requestee), GREATEST(requester, requestee))`. Its `status`
is `PENDING`, `ACCEPTED`, `REJECTED` or `REMOVED`. After a rejection or an
unfriend, the row's `requester` is the user who was turned down or removed.

### 4. Send friend request

> No duplicate requests should be sent, and a rejected request can be re-sent
> again five minutes later from the rejection. [...] the five-minute limit is
> also applied to requests from deleted friends.

[`db::send_friend_request`](../src/db/friends.cpp). It checks that both users exist, then locks the pair's row, if one exists:

```sql
SELECT username
FROM Users
WHERE username IN ($1, $2);
```

```sql
SELECT requester, requestee, status, updated_at
FROM Friendships
WHERE LEAST(requester, requestee) = LEAST($1, $2)
  AND GREATEST(requester, requestee) = GREATEST($1, $2)
FOR UPDATE;
```

- **No row**: a new request.
  ```sql
  INSERT INTO Friendships (requester, requestee, status)
  VALUES ($1, $2, 'PENDING');
  ```
- **PENDING or ACCEPTED**: refused ("already sent", "already sent you one",
  "already friends"). Nothing is written.
- **REJECTED or REMOVED, and the sender is the stored requester** (the user who
  was turned down or removed): the app checks the time left in the 5 minutes
  (`$1` is the row's `updated_at`). If any time is left, it refuses and says
  how long to wait.
  ```sql
  SELECT ceil(extract(epoch FROM $1::timestamptz + interval '5 minutes' - now()))::int AS wait_seconds;
  ```
- **Otherwise** (the wait is over, or the other user is sending): the same
  row is reused as a new pending request.
  ```sql
  UPDATE Friendships
  SET requester = $1, requestee = $2, status = 'PENDING', updated_at = now()
  WHERE LEAST(requester, requestee) = LEAST($1, $2)
    AND GREATEST(requester, requestee) = GREATEST($1, $2);
  ```

### 5. Respond to request

> They can process a request from another user by either accepting or rejecting it.

[`db::respond_friend_request`](../src/db/friends.cpp). `$1` is the sender,
`$2` the logged-in user, and `$3` is `'ACCEPTED'` or `'REJECTED'`. Only a
pending request addressed to you matches.

```sql
UPDATE Friendships
SET status = $3, updated_at = now()
WHERE requester = $1
  AND requestee = $2
  AND status = 'PENDING';
```

### 6. Remove friend

> Users can delete friends.

[`db::remove_friendship`](../src/db/friends.cpp). `$1` is the remover and `$2`
the removed friend. The removed friend is stored as `requester`, so the
5-minute check in option 4 applies to them and not to the remover.

```sql
UPDATE Friendships
SET status = 'REMOVED', requester = $2, requestee = $1, updated_at = now()
WHERE LEAST(requester, requestee) = LEAST($1, $2)
  AND GREATEST(requester, requestee) = GREATEST($1, $2)
  AND status = 'ACCEPTED';
```

### 7, 8, 35. View friends and requests

> View existing friends, incoming friend requests, as well as outgoing requests
> that have been sent but haven't been accepted. [...] cannot be accessed by
> other users.

[`db::list_friends`, `db::list_incoming_requests`,
`db::list_outgoing_requests`](../src/db/friends.cpp). `$1` is always the
logged-in user, so nobody can see another user's lists.

```sql
-- 7. Friends
SELECT CASE WHEN requester = $1 THEN requestee ELSE requester END AS other_user,
       status,
       updated_at::text AS updated_at
FROM Friendships
WHERE status = 'ACCEPTED'
  AND (requester = $1 OR requestee = $1)
ORDER BY other_user;

-- 8. Incoming requests
SELECT requester AS other_user, status, updated_at::text AS updated_at
FROM Friendships
WHERE requestee = $1
  AND status = 'PENDING'
ORDER BY updated_at DESC;

-- 35. Outgoing requests
SELECT requestee AS other_user, status, updated_at::text AS updated_at
FROM Friendships
WHERE requester = $1
  AND status = 'PENDING'
ORDER BY updated_at DESC;
```

---

## Stock lists

### 9. Create stock list

> Manage stock lists. A user can have zero or more stock lists.

[`db::create_stock_list`](../src/db/lists.cpp)

```sql
INSERT INTO StockLists (creator_username, name, is_public)
VALUES ($1, $2, $3)
RETURNING list_id;
```

### 10. Set list visibility

> Stock lists can also be made public.

[`db::set_list_visibility`](../src/db/lists.cpp). Only the creator matches.

```sql
UPDATE StockLists
SET is_public = $1
WHERE list_id = $2
  AND creator_username = $3;
```

### 11. Share list

> Share stock lists with friends.

[`db::share_list_with_user`](../src/db/lists.cpp). Three checks in one
transaction (the user owns the list, the other user exists, and they are
friends), then the insert:

```sql
SELECT 1
FROM StockLists
WHERE list_id = $1
  AND creator_username = $2;
```

```sql
SELECT 1
FROM Users
WHERE username = $1;
```

```sql
SELECT 1
FROM Friendships
WHERE LEAST(requester, requestee) = LEAST($1, $2)
  AND GREATEST(requester, requestee) = GREATEST($1, $2)
  AND status = 'ACCEPTED';
```

```sql
INSERT INTO SharedWith (list_id, username)
VALUES ($1, $2)
ON CONFLICT DO NOTHING;
```

### 12. Unshare list

[`db::unshare_list_with_user`](../src/db/lists.cpp). The join with `StockLists` ensures only the creator can unshare.

```sql
DELETE FROM SharedWith sw
USING StockLists sl
WHERE sw.list_id = sl.list_id
  AND sw.list_id = $1
  AND sw.username = $2
  AND sl.creator_username = $3;
```

### 13. List accessible lists

> View all stock lists accessible to them, tagged by the proper visibility
> category (i.e., whether the stock list is "private" to the owner themselves,
> "shared" with a friend, or "public" to all platform users).

[`db::list_accessible_lists`](../src/db/lists.cpp)

```sql
SELECT list_id, creator_username, name, visibility
FROM get_accessible_lists($1)
ORDER BY creator_username, name;
```

The access rule is written once in SQL. There are two forms: the set of lists
a user can open, and a yes/no check for one list, which options 27, 28, 30
and 33 use.

```sql
CREATE FUNCTION get_accessible_lists(p_username VARCHAR)
RETURNS TABLE(
    list_id INT,
    creator_username VARCHAR,
    name VARCHAR,
    is_public BOOLEAN,
    is_shared_with_me BOOLEAN,
    visibility VARCHAR
) AS $$
    SELECT
        sl.list_id,
        sl.creator_username,
        sl.name,
        sl.is_public,
        (sw.username IS NOT NULL) AS is_shared_with_me,
        (CASE
            WHEN sl.is_public THEN 'public'
            WHEN EXISTS (SELECT 1 FROM SharedWith s WHERE s.list_id = sl.list_id) THEN 'shared'
            ELSE 'private'
        END)::VARCHAR AS visibility
    FROM StockLists sl
    LEFT JOIN SharedWith sw
           ON sw.list_id = sl.list_id
          AND sw.username = p_username
    WHERE sl.creator_username = p_username
       OR sl.is_public
       OR sw.username IS NOT NULL
    ORDER BY sl.creator_username, sl.name;
$$ LANGUAGE sql STABLE;

CREATE OR REPLACE FUNCTION can_user_access_list(p_list_id INT, p_username VARCHAR)
RETURNS BOOLEAN AS $$
    SELECT EXISTS (
        SELECT 1
        FROM StockLists sl
        LEFT JOIN SharedWith sw
               ON sw.list_id = sl.list_id
              AND sw.username = p_username
        WHERE sl.list_id = p_list_id
          AND (sl.creator_username = p_username OR sl.is_public OR sw.username IS NOT NULL)
    );
$$ LANGUAGE sql STABLE;
```

### 31, 32, 33. List contents

> A stock list consists of stocks and their shares.

**31. Add stock** ([`db::add_list_item`](../src/db/lists.cpp)) locks the list
(creator only), checks the symbol, then adds the shares. If the symbol is
already in the list, the shares are added to it.

```sql
SELECT 1
FROM StockLists
WHERE list_id = $1
  AND creator_username = $2
FOR UPDATE;
```

```sql
SELECT 1
FROM Stocks
WHERE symbol = $1;
```

```sql
INSERT INTO ListItems (list_id, symbol, shares)
VALUES ($1, $2, $3)
ON CONFLICT (list_id, symbol)
DO UPDATE SET shares = ListItems.shares + EXCLUDED.shares;
```

**32. Remove stock** ([`db::remove_list_item`](../src/db/lists.cpp)). The list
lock is the same as above. Then it reads the current shares:

```sql
SELECT shares
FROM ListItems
WHERE list_id = $1
  AND symbol = $2
FOR UPDATE;
```

A partial removal runs the first statement below. A full removal (blank count,
or every share) runs the second.

```sql
UPDATE ListItems
SET shares = shares - $3
WHERE list_id = $1
  AND symbol = $2;
```

```sql
DELETE FROM ListItems
WHERE list_id = $1
  AND symbol = $2;
```

**33. View list contents** ([`db::list_items`](../src/db/lists.cpp)). Anyone
with access can view a list.

```sql
SELECT can_user_access_list($1, $2) AS ok;
```

```sql
SELECT i.symbol,
       i.shares,
       lp.close::text AS last_close,
       lp.trade_date::text AS last_date,
       round(i.shares * lp.close, 2)::text AS market_value
FROM ListItems i
LEFT JOIN LATERAL (
  SELECT d.close, d.trade_date
  FROM DailyPrices d
  WHERE d.symbol = i.symbol
  ORDER BY d.trade_date DESC
  LIMIT 1
) lp ON TRUE
WHERE i.list_id = $1
ORDER BY i.symbol;
```

### 34. Delete list

> The user can delete stock lists that were created by them. [...] If a stock
> list is deleted, all the associated reviews should be deleted.

[`db::delete_stock_list`](../src/db/lists.cpp). `ListItems`, `SharedWith` and
`Reviews` reference `StockLists` with `ON DELETE CASCADE`, so this single
statement removes the list's items, shares and reviews too.

```sql
DELETE FROM StockLists
WHERE list_id = $1
  AND creator_username = $2;
```

---

## Reviews

### 28. Write or edit review

> A user can write at most one review for a stock list that is accessible to
> them, although a review can be edited by the reviewer after it is written.
> [...] a review never exceeds four thousand characters.

[`db::write_review`](../src/db/reviews.cpp). It checks access and whether the
user created the list (creators can't review their own lists). `FOR SHARE`
stops the list from being deleted while the review is written.

```sql
SELECT can_user_access_list(list_id, $2) AS ok,
       creator_username = $2 AS own
FROM StockLists
WHERE list_id = $1
FOR SHARE;
```

The primary key `(list_id, username)` allows one review per user per list, so
writing again edits the review. `xmax = 0` tells "posted" from "updated".
`review_text VARCHAR(4000) CHECK (length(btrim(review_text)) > 0)` enforces
the length limit and rejects empty reviews.

```sql
INSERT INTO Reviews (list_id, username, review_text)
VALUES ($1, $2, $3)
ON CONFLICT (list_id, username)
DO UPDATE SET review_text = EXCLUDED.review_text, updated_at = now()
RETURNING (xmax = 0) AS created;
```

### 29. Delete review

> A review can be deleted by the reviewer or the stock list creator.

[`db::delete_review`](../src/db/reviews.cpp). `$2` is the logged-in user and
`$3` the reviewer.

```sql
DELETE FROM Reviews r
USING StockLists sl
WHERE r.list_id = sl.list_id
  AND r.list_id = $1
  AND r.username = $3
  AND (r.username = $2 OR sl.creator_username = $2);
```

### 30. View reviews

> A review for a non-public stock list can be viewed only by the reviewer and
> its creator. All the reviews of a public stock list can be viewed by any user.

[`db::list_visible_reviews`](../src/db/reviews.cpp)

```sql
SELECT can_user_access_list($1, $2) AS ok;
```

```sql
SELECT list_id,
       username,
       review_text,
       created_at::text AS created_at,
       updated_at::text AS updated_at
FROM get_visible_reviews($1, $2);
```

```sql
CREATE OR REPLACE FUNCTION get_visible_reviews(p_list_id INT, p_viewer VARCHAR)
RETURNS TABLE(list_id INT, username VARCHAR, review_text VARCHAR,
              created_at TIMESTAMPTZ, updated_at TIMESTAMPTZ) AS $$
    SELECT r.list_id, r.username, r.review_text, r.created_at, r.updated_at
    FROM StockLists sl
    JOIN Reviews r ON r.list_id = sl.list_id
    WHERE sl.list_id = p_list_id
      AND can_user_access_list(p_list_id, p_viewer)
      AND (sl.is_public OR sl.creator_username = p_viewer OR r.username = p_viewer)
    ORDER BY r.updated_at DESC, r.username;
$$ LANGUAGE sql STABLE;
```
