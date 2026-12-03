-- functions.sql
-- SQL functions used by the app and by each other.
--
-- Rule: write queries inline in src/db/*.cpp by default. Make a SQL function
-- only when it is
--   1. heavy, multi-step computation that should run next to the data in one
--      round trip (get_stock_stats, get_pair_stats, predict_prices), or
--   2. a business rule reused in several places, especially from other SQL
--      (can_user_access_list, get_accessible_lists, get_visible_reviews).

-- Access rule for stock lists: the creator, anyone if public, or a user the
-- list is shared with. get_accessible_lists is the list form of
-- can_user_access_list; keep the two in step.
-- visibility is the spec's category, derived from the data (not stored):
--   'public'  is_public
--   'shared'  not public, shared with at least one user
--   'private' otherwise (only the creator can see it)
-- DROP first: CREATE OR REPLACE cannot change a function's result columns.
SET client_min_messages = warning;  -- hide the "does not exist, skipping" notice
DROP FUNCTION IF EXISTS get_accessible_lists(VARCHAR);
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

-- Daily simple returns within [p_start, p_end].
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

-- Beta benchmark: equal-weighted average daily return of all symbols.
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

-- CoV and beta per symbol; only cache misses are computed.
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

-- Covariance/correlation of daily returns; only cache misses are computed.
-- The diagonal is computed each call (PairStatsCache requires a < b).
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

-- Linear-trend prediction for the next p_days weekdays.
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

-- Public list: all reviews. Otherwise the creator sees all, others their own.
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
