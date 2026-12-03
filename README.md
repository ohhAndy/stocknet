# stocknet

A command-line stock portfolio and social network app, written in C++20 on
PostgreSQL 19 with [libpqxx](https://github.com/jtv/libpqxx).

## Layout

```
Makefile            build rules (sources: src/, src/ui/, src/db/; objects: build/, binary: bin/stocknet)
sql/schema.sql      tables and constraints
sql/load.sql        bulk-loads the CSV data
sql/functions.sql   stats functions and the unified price view
sql/indexes.sql     extra indexes
src/main.cpp        menu loop
src/ui/             UI layer: prompts and output, one file per feature
src/db/             DB layer: SQL via libpqxx, one file per feature (sql.hpp runs every query)
scripts/reset_db.sh rebuilds the database from scratch
scripts/seed_demo.sh fills a fresh database with demo users, portfolios, lists and reviews
scripts/test_current.sh end-to-end tests on a throwaway server (PG_HOME=... to pick one)
docs/               design notes (DESIGN_CHANGES.md), SQL behind each menu option (SQL_REFERENCE.md)
report/             write-up
```

## Requirements

- A C++20 compiler (g++ 10+ or clang++ 13+)
- PostgreSQL 19 (assumed at `/data/pg19`)
- libpqxx and libpq (linked with `-lpqxx -lpq`)

## Build

```sh
make            # builds bin/stocknet
make run        # builds and runs
make clean      # removes build/ and bin/
```

If PostgreSQL is installed somewhere other than `/data/pg19`, override it:

```sh
make PG_HOME=/path/to/pgsql
```

## Environment variables

The app connects with an empty connection string, so libpq reads all settings
from the environment:

| Variable     | Purpose                                     |
|--------------|---------------------------------------------|
| `PGDATABASE` | database name (required)                    |
| `PGUSER`     | database user (required)                    |
| `PGHOST`     | server host or socket dir (default: local)  |
| `PGPORT`     | server port (default: 5432)                 |
| `PG_HOME`    | PostgreSQL install used by `reset_db.sh` (default `/data/pg19`) |
| `STOCKNET_SHOW_SQL` | set to `1` to print every query, its parameters and its row count (see below) |

Example:

```sh
export PGDATABASE=stocknet
export PGUSER=$USER
```

## Showing the SQL behind each option

```sh
STOCKNET_SHOW_SQL=1 bin/stocknet
```

Before each query runs, the app prints it to stderr, laid out one clause per
line, followed by the values bound to `$1, $2, ...` and the number of rows
returned or changed (or the error, if the query fails). Values are always
sent as parameters, never pasted into the SQL text. To keep a copy, add
`2> sql.log`. With the variable unset, nothing extra is printed.
[`docs/SQL_REFERENCE.md`](docs/SQL_REFERENCE.md) has the same SQL for every
menu option, matched to the spec, with the SQL functions it calls.

## Resetting the database

`scripts/reset_db.sh` drops and recreates `$PGDATABASE`, runs
`sql/schema.sql`, runs `sql/load.sql` on the historical price CSV, and then
loads `sql/functions.sql` and `sql/indexes.sql` (after the data, so the extra
indexes are built in one pass):

```sh
scripts/reset_db.sh /data/SP500History.csv
```

The CSV's absolute path is passed to `load.sql` as the psql variable `csv`.
`load.sql` uses server-side `COPY`, so the server's OS user must be able to
read the file (for example, keep it under `/data`). `PGUSER` also needs
superuser or the `pg_read_server_files` role. CSV files are not committed (see
`.gitignore`).

The script refuses to drop `postgres`, `template0` or `template1`.

## Demo data

```sh
scripts/reset_db.sh /data/SP500History.csv && scripts/seed_demo.sh
```

`seed_demo.sh` drives `bin/stocknet` with scripted input (so it goes through
the same code as a user would) and creates the users alice, bob, carol and dave,
all with the password `demo`. It also creates friendships in every state, portfolios with trades
and a transfer, private, shared and public stock lists, and reviews. At the end
it prints the IDs it created. It only works on a freshly reset database. Bob's
rejection of dave is seeded too, so for 5 minutes after seeding dave can show
the friend-request cooldown.

## Branch workflow

- `main` always builds and runs against a freshly reset database.
- Do new work on a short-lived branch off `main`, named by area, for example
  `feature/portfolio`, `feature/friends`, `fix/load-dates`, `sql/indexes`.
- Keep commits small, and rebase on `main` before opening a pull request.
- Before merging, run `make` cleanly and run `scripts/reset_db.sh` on a scratch
  database.
- Merge through a pull request, then delete the branch.

```sh
git switch main && git pull
git switch -c feature/portfolio
# ...work, commit...
git push -u origin feature/portfolio
# open a PR, review, merge, then:
git switch main && git pull && git branch -d feature/portfolio
```
