-- indexes.sql
CREATE INDEX IF NOT EXISTS friendships_by_requester_status_updated
    ON Friendships (requester, status, updated_at DESC);

CREATE INDEX IF NOT EXISTS friendships_by_requestee_status_updated
    ON Friendships (requestee, status, updated_at DESC);

CREATE INDEX IF NOT EXISTS shared_with_by_user_list
    ON SharedWith (username, list_id);

CREATE INDEX IF NOT EXISTS shared_with_by_list_user
    ON SharedWith (list_id, username);

CREATE INDEX IF NOT EXISTS stock_lists_by_creator_public_name
    ON StockLists (creator_username, is_public, name);

CREATE INDEX IF NOT EXISTS reviews_by_list_updated
    ON Reviews (list_id, updated_at DESC);

CREATE INDEX IF NOT EXISTS reviews_by_user_updated
    ON Reviews (username, updated_at DESC);

-- Index-only scans for per-symbol price reads and stats.
CREATE INDEX IF NOT EXISTS daily_prices_symbol_date_close
    ON DailyPrices (symbol, trade_date) INCLUDE (close);

-- Incoming transfers in transaction history.
CREATE INDEX IF NOT EXISTS cash_movement_by_destination
    ON CashMovement (destination_portfolio_id)
    WHERE destination_portfolio_id IS NOT NULL;
