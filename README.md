# stocknet

A command-line stock portfolio and social network app, written in C++20 on
PostgreSQL 19 with [libpqxx](https://github.com/jtv/libpqxx).

## Layout

```
Makefile               build rules (sources: src/, src/ui/, src/db/; objects: build/, binary: bin/stocknet)
sql/schema.sql         tables and constraints
sql/load.sql           bulk-loads the CSV data
sql/functions.sql      statistics, prediction, list access and review visibility functions
sql/indexes.sql        extra indexes
src/main.cpp           menu loop
src/ui/                UI layer: prompts and output, one file per feature
src/ui/style.*         terminal colours, tables and charts (see "Interface" below)
src/db/                DB layer: SQL via libpqxx, one file per feature (sql.hpp runs every query)
scripts/reset_db.sh    rebuilds the database from scratch
scripts/seed_demo.sh   fills a fresh database with demo users, portfolios, lists and reviews
scripts/run_tests.sh   end-to-end tests on a throwaway server (PG_HOME=... to pick one)
docs/DESIGN.md         schema, changes from the original design, design decisions
docs/SQL_REFERENCE.md  the SQL behind each menu option
docs/UI_APPENDIX.md    report appendix: interface improvements
```

## Requirements

- A C++20 compiler (g++ 10+ or clang++ 13+)
- PostgreSQL 19 (assumed at `/data/pg19`)
- libpqxx 7.x built as C++20, and libpq (linked with `-lpqxx -lpq`)

libpqxx must be compiled with the same C++ standard as the app. Ubuntu's
`libpqxx-dev` package is built as C++17, and linking it into this C++20 app
crashes with `free(): double free detected` when the connection closes. Build
libpqxx yourself instead. On the course VM it lives in `/data/pqxx`, next to
PostgreSQL, so both partners can build with it:

```sh
git clone --branch 7.10.0 --depth 1 https://github.com/jtv/libpqxx.git ~/libpqxx
cd ~/libpqxx
sudo install -d -o "$USER" -g stocknet -m 2775 /data/pqxx
./configure --prefix=/data/pqxx CXXFLAGS="-std=c++20 -O2" \
  --disable-documentation \
  --with-postgres-include=/data/pg19/include --with-postgres-lib=/data/pg19/lib
make -j"$(nproc)" && make install
```

Then build stocknet with it. Set the flags before `make`, as environment
variables, so the Makefile appends its own `/data/pg19` paths to them:

```sh
CPPFLAGS="-I/data/pqxx/include" LDFLAGS="-L/data/pqxx/lib" make
ldd bin/stocknet | grep pqxx || echo "OK: libpqxx is built in"
```

## Shared setup on the VM

The project lives in `/data/stocknet`, owned by the `stocknet` group so both
partners can edit and build it. Home folders are private, so don't keep it
there. Each partner, once:

```sh
git config --global --add safe.directory /data/stocknet
sudo -u postgres /data/pg19/bin/createuser -s "$USER"   # own database login
cat >> ~/.bashrc <<'EOF'
umask 002
export PATH=/data/pg19/bin:$PATH PGDATABASE=stocknet PGUSER=$USER
EOF
```

Then log out and back in.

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
| `STOCKNET_UI` | `plain` or `fancy` to force the interface style (default: fancy in a terminal) |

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

## Interface

Run in a terminal, the app uses colour, tables and charts:

- The menu is grouped by feature in two columns. It shows who is logged in,
  and greys out options that need a login.
- After each option the result stays on screen. Type the next number, or
  press Enter to see the menu again.
- When an option needs a portfolio or list, it lists yours first. Pick one by
  `#` or by name; Enter cancels. A wrong choice is asked again.
- Portfolios and holdings show dollar amounts, each holding's weight as a bar,
  and a total. Cash changes print the new balance.
- Price history (24) is a filled line chart. Predictions (25) draw the
  forecast after the last year of history, in another colour.
- Statistics (26, 27) mark each row as cached or computed now, say in words
  what each beta means, and draw the correlation matrix as a heatmap.

When stdout is not a terminal (pipes, `scripts/`), or `NO_COLOR` is set, the
output is plain text, the same as before these changes. The tests and
`seed_demo.sh` rely on that. `STOCKNET_UI=plain` forces plain text anywhere.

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

`seed_demo.sh` drives `bin/stocknet` with scripted input, so it goes through
the same code a user would. It creates the users alice, bob, carol and dave,
all with the password `demo`, along with friendships in every state, portfolios
with trades and a transfer, private, shared and public stock lists, and
reviews. At the end it prints the IDs it created. It only works on a freshly
reset database. Bob's rejection of dave is seeded too, so for 5 minutes after
seeding dave can show the friend-request cooldown.
