-- Load SP500History.csv into Stocks + DailyPrices as historical data.
-- Usage: psql -d <db> -v ON_ERROR_STOP=1 -v csv=/data/SP500History.csv -f sql/load.sql
-- Server-side COPY reads the file as the server's OS user, so the CSV must be
-- readable by the postgres user (e.g. under /data).

BEGIN;

SET LOCAL work_mem = '256MB';
SET LOCAL maintenance_work_mem = '512MB';
SET LOCAL synchronous_commit = off;

CREATE TEMP TABLE staging (
    ts      DATE,
    open    NUMERIC,
    high    NUMERIC,
    low     NUMERIC,
    close   NUMERIC,
    volume  BIGINT,
    symbol  VARCHAR(10)
) ON COMMIT DROP;

COPY staging (ts, open, high, low, close, volume, symbol)
    FROM :'csv' WITH (FORMAT csv, HEADER true);

INSERT INTO Stocks (symbol)
SELECT DISTINCT symbol FROM staging WHERE symbol IS NOT NULL
ON CONFLICT DO NOTHING;

INSERT INTO DailyPrices (symbol, trade_date, open, high, low, close, volume, is_historical)
SELECT symbol, ts, open, high, low, close, volume, TRUE
FROM staging
WHERE symbol IS NOT NULL AND ts IS NOT NULL AND close IS NOT NULL
ORDER BY symbol, ts;

-- Rows skipped because of missing values (should be 0; check if not).
SELECT count(*) AS skipped_rows
FROM staging
WHERE symbol IS NULL OR ts IS NULL OR close IS NULL;

COMMIT;

VACUUM (ANALYZE) Stocks;
VACUUM (ANALYZE) DailyPrices;
