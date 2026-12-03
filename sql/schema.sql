-- stocknet: schema for the stock portfolio + social network app.
-- Target: PostgreSQL 19 (also runs on 13+). Uses no extensions.
-- Run on an empty database:  psql -d <db> -v ON_ERROR_STOP=1 -f sql/schema.sql

BEGIN;

-- ---------------------------------------------------------------------------
-- Users
-- ---------------------------------------------------------------------------
-- Passwords are never stored in plain text. The app generates a random salt
-- and stores encode(sha256(convert_to(salt || password, 'UTF8')), 'hex').
CREATE TABLE Users (
    username       VARCHAR(32) PRIMARY KEY,
    password_hash  CHAR(64)    NOT NULL,
    password_salt  VARCHAR(32) NOT NULL,
    created_at     TIMESTAMPTZ NOT NULL DEFAULT now(),
    CHECK (username ~ '^[A-Za-z0-9_]{3,32}$')
);

-- ---------------------------------------------------------------------------
-- Stocks and prices
-- ---------------------------------------------------------------------------
CREATE TABLE Stocks (
    symbol  VARCHAR(10) PRIMARY KEY
);

-- One table holds both the read-only historical data (is_historical = TRUE)
-- and user-entered daily data (is_historical = FALSE), so this table is
-- itself the "unified view" the spec asks for.
CREATE TABLE DailyPrices (
    symbol         VARCHAR(10)   NOT NULL REFERENCES Stocks(symbol) ON DELETE CASCADE,
    trade_date     DATE          NOT NULL,
    open           NUMERIC(12,4),
    high           NUMERIC(12,4),
    low            NUMERIC(12,4),
    close          NUMERIC(12,4) NOT NULL,
    volume         BIGINT,
    is_historical  BOOLEAN       NOT NULL DEFAULT FALSE,
    PRIMARY KEY (symbol, trade_date),
    CHECK (close > 0),
    CHECK (open IS NULL OR open > 0),
    CHECK (low  IS NULL OR low  > 0),
    CHECK (
        is_historical
        OR high IS NULL
        OR low IS NULL
        OR high >= low
    ),
    CHECK (volume IS NULL OR volume >= 0)
);

-- Historical rows are read-only: block UPDATE and DELETE on them.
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

-- ---------------------------------------------------------------------------
-- Portfolios and holdings
-- ---------------------------------------------------------------------------
CREATE TABLE Portfolios (
    portfolio_id    SERIAL        PRIMARY KEY,
    owner_username  VARCHAR(32)   NOT NULL REFERENCES Users(username) ON DELETE CASCADE,
    name            VARCHAR(64)   NOT NULL,
    cash            NUMERIC(14,2) NOT NULL DEFAULT 0 CHECK (cash >= 0),
    UNIQUE (owner_username, name)
);

-- A row exists only while shares > 0. The app deletes the row when a sale
-- brings the position to zero.
CREATE TABLE HoldsStock (
    portfolio_id  INT         NOT NULL REFERENCES Portfolios(portfolio_id) ON DELETE CASCADE,
    symbol        VARCHAR(10) NOT NULL REFERENCES Stocks(symbol),
    shares        INT         NOT NULL CHECK (shares > 0),
    PRIMARY KEY (portfolio_id, symbol)
);

-- ---------------------------------------------------------------------------
-- Transactions (disjoint ISA: every transaction is exactly one of
-- TRADE or CASH, enforced by the kind column + composite foreign keys)
-- ---------------------------------------------------------------------------
CREATE TABLE TransactionHistory (
    transaction_id  BIGSERIAL   PRIMARY KEY,
    portfolio_id    INT         NOT NULL REFERENCES Portfolios(portfolio_id) ON DELETE CASCADE,
    kind            VARCHAR(5)  NOT NULL CHECK (kind IN ('TRADE', 'CASH')),
    created_at      TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (transaction_id, kind)
);

CREATE TABLE Trade (
    transaction_id   BIGINT        PRIMARY KEY,
    kind             VARCHAR(5)    NOT NULL DEFAULT 'TRADE' CHECK (kind = 'TRADE'),
    symbol           VARCHAR(10)   NOT NULL REFERENCES Stocks(symbol),
    side             VARCHAR(4)    NOT NULL CHECK (side IN ('BUY', 'SELL')),
    quantity         INT           NOT NULL CHECK (quantity > 0),
    execution_price  NUMERIC(12,4) NOT NULL CHECK (execution_price > 0),
    FOREIGN KEY (transaction_id, kind)
        REFERENCES TransactionHistory(transaction_id, kind) ON DELETE CASCADE
);

-- DEPOSIT / WITHDRAWAL move money to or from an external bank account.
-- TRANSFER moves money from TransactionHistory.portfolio_id to
-- destination_portfolio_id (both must belong to the same user; app-checked).
CREATE TABLE CashMovement (
    transaction_id            BIGINT        PRIMARY KEY,
    kind                      VARCHAR(5)    NOT NULL DEFAULT 'CASH' CHECK (kind = 'CASH'),
    movement                  VARCHAR(10)   NOT NULL CHECK (movement IN ('DEPOSIT', 'WITHDRAWAL', 'TRANSFER')),
    amount                    NUMERIC(14,2) NOT NULL CHECK (amount > 0),
    destination_portfolio_id  INT           REFERENCES Portfolios(portfolio_id) ON DELETE CASCADE,
    CHECK ((movement = 'TRANSFER') = (destination_portfolio_id IS NOT NULL)),
    FOREIGN KEY (transaction_id, kind)
        REFERENCES TransactionHistory(transaction_id, kind) ON DELETE CASCADE
);

-- ---------------------------------------------------------------------------
-- Stock lists, sharing, reviews
-- ---------------------------------------------------------------------------
-- Visibility shown to users is derived, not stored:
--   is_public                       -> 'public'
--   NOT is_public AND shared rows   -> 'shared'
--   otherwise                       -> 'private'
CREATE TABLE StockLists (
    list_id           SERIAL      PRIMARY KEY,
    creator_username  VARCHAR(32) NOT NULL REFERENCES Users(username) ON DELETE CASCADE,
    name              VARCHAR(64) NOT NULL,
    is_public         BOOLEAN     NOT NULL DEFAULT FALSE,
    UNIQUE (creator_username, name)
);

CREATE TABLE ListItems (
    list_id  INT         NOT NULL REFERENCES StockLists(list_id) ON DELETE CASCADE,
    symbol   VARCHAR(10) NOT NULL REFERENCES Stocks(symbol),
    shares   INT         NOT NULL CHECK (shares > 0),
    PRIMARY KEY (list_id, symbol)
);

-- The app checks that username is a friend of the creator before inserting.
CREATE TABLE SharedWith (
    list_id   INT         NOT NULL REFERENCES StockLists(list_id) ON DELETE CASCADE,
    username  VARCHAR(32) NOT NULL REFERENCES Users(username) ON DELETE CASCADE,
    PRIMARY KEY (list_id, username)
);

-- One review per (list, user). Deleting a list deletes its reviews.
-- The app checks the list is accessible to the reviewer before inserting.
CREATE TABLE Reviews (
    list_id      INT           NOT NULL REFERENCES StockLists(list_id) ON DELETE CASCADE,
    username     VARCHAR(32)   NOT NULL REFERENCES Users(username) ON DELETE CASCADE,
    review_text  VARCHAR(4000) NOT NULL CHECK (length(btrim(review_text)) > 0),
    created_at   TIMESTAMPTZ   NOT NULL DEFAULT now(),
    updated_at   TIMESTAMPTZ   NOT NULL DEFAULT now(),
    PRIMARY KEY (list_id, username)
);

-- ---------------------------------------------------------------------------
-- Friendships: one row per unordered pair of users, kept after
-- rejection/removal so the 5-minute resend rule can be checked.
--   PENDING   requester asked, requestee has not answered
--   ACCEPTED  friends
--   REJECTED  requestee rejected; the rejected requester may resend to the
--             same person when updated_at <= now() - 5 min. The requestee
--             may send a request right away.
--   REMOVED   unfriended. The app stores the removed user as requester and
--             the remover as requestee; the removed user may send a new
--             request when updated_at <= now() - 5 min, the remover right away.
-- On a new request for an existing pair, the app UPDATEs the row
-- (requester, requestee, status = 'PENDING', updated_at = now()).
-- ---------------------------------------------------------------------------
CREATE TABLE Friendships (
    requester   VARCHAR(32) NOT NULL REFERENCES Users(username) ON DELETE CASCADE,
    requestee   VARCHAR(32) NOT NULL REFERENCES Users(username) ON DELETE CASCADE,
    status      VARCHAR(8)  NOT NULL DEFAULT 'PENDING'
                CHECK (status IN ('PENDING', 'ACCEPTED', 'REJECTED', 'REMOVED')),
    updated_at  TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (requester, requestee),
    CHECK (requester <> requestee)
);

-- Blocks (a,b) and (b,a) from coexisting.
CREATE UNIQUE INDEX friendships_unordered_pair
    ON Friendships (LEAST(requester, requestee), GREATEST(requester, requestee));

-- ---------------------------------------------------------------------------
-- Statistics cache. Per-stock and per-pair results are cached separately so
-- that a pair computed for one portfolio is reused by any portfolio or list
-- containing the same two stocks over the same interval.
-- ---------------------------------------------------------------------------
CREATE TABLE StockStatsCache (
    symbol       VARCHAR(10) NOT NULL REFERENCES Stocks(symbol) ON DELETE CASCADE,
    start_date   DATE        NOT NULL,
    end_date     DATE        NOT NULL,
    cov          DOUBLE PRECISION,   -- coefficient of variation of close price
    beta         DOUBLE PRECISION,   -- vs. equal-weighted market daily return
    computed_at  TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (symbol, start_date, end_date),
    CHECK (start_date <= end_date)
);

CREATE TABLE PairStatsCache (
    symbol_a     VARCHAR(10) NOT NULL REFERENCES Stocks(symbol) ON DELETE CASCADE,
    symbol_b     VARCHAR(10) NOT NULL REFERENCES Stocks(symbol) ON DELETE CASCADE,
    start_date   DATE        NOT NULL,
    end_date     DATE        NOT NULL,
    covariance   DOUBLE PRECISION,   -- of daily returns
    correlation  DOUBLE PRECISION,
    computed_at  TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (symbol_a, symbol_b, start_date, end_date),
    CHECK (symbol_a < symbol_b),
    CHECK (start_date <= end_date)
);

-- New or changed prices invalidate every cached result whose interval covers
-- an affected date. All symbols are invalidated (not only the changed one)
-- because beta depends on the market return, which uses every stock.
-- Statement-level so a bulk insert runs one DELETE, not one per row.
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

CREATE TRIGGER daily_prices_invalidate_cache_upd
    AFTER UPDATE ON DailyPrices
    REFERENCING NEW TABLE AS changed_rows
    FOR EACH STATEMENT EXECUTE FUNCTION invalidate_stats_cache();

CREATE TRIGGER daily_prices_invalidate_cache_del
    AFTER DELETE ON DailyPrices
    REFERENCING OLD TABLE AS changed_rows
    FOR EACH STATEMENT EXECUTE FUNCTION invalidate_stats_cache();

-- ---------------------------------------------------------------------------
-- Indexes for common access paths not covered by a primary key
-- ---------------------------------------------------------------------------
CREATE INDEX daily_prices_by_date      ON DailyPrices (trade_date);
CREATE INDEX portfolios_by_owner       ON Portfolios (owner_username);
CREATE INDEX transactions_by_portfolio ON TransactionHistory (portfolio_id, created_at);
CREATE INDEX stock_lists_by_creator    ON StockLists (creator_username);
CREATE INDEX stock_lists_public        ON StockLists (list_id) WHERE is_public;
CREATE INDEX shared_with_by_user       ON SharedWith (username);
CREATE INDEX friendships_by_requestee  ON Friendships (requestee, status);

COMMIT;
