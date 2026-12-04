# Appendix: Interface improvements

stocknet is a command-line application. We did not build a GUI. Instead we
made the terminal interface easier to use and its output easier to read. All
of it is written in standard C++20 with ANSI terminal codes, so no extra
libraries are needed (`src/ui/style.cpp`, `src/ui/pick.cpp`).

## 1. Choosing instead of remembering IDs

Before, every option that worked on a portfolio or stock list asked for a bare
ID, so the user had to remember it or run another option to look it up. Now
the option first lists the user's own portfolios, or the lists they can see,
with their balance or visibility. The user can answer with the `#` or with the
name (case does not matter). An invalid choice is asked again, and Enter
cancels.

```
── Deposit cash ──
  #1  Growth   cash $35,816.45  ·  total $52,000.00
  #2  Savings  cash $7,500.00  ·  total $7,500.00
Portfolio ID (# or name, Enter = cancel): savings
Amount to deposit: 50
✔ Deposited.
› Cash in Savings is now $7,550.00.
```

Options that take a username show the relevant people first:
- Share list shows your friends.
- Respond to request shows who is waiting for an answer.
- Remove friend shows your friends.

## 2. A menu that fits on one screen

- The 35 options are grouped (Account, Friends, Stock lists, Portfolios,
  Stocks & statistics, Reviews) and laid out in two columns.
- A header shows who is logged in.
- Options that need a login are greyed out while logged out.
- After an option runs, its result stays on screen. Only a short prompt
  follows, and Enter brings the menu back.

## 3. Results that are easy to scan

- Every result line starts with a mark: ✔ green for success, ✖ red for an
  error, › for information.
- Lists of portfolios, holdings, list contents, transactions and accessible
  lists are drawn as aligned tables with dollar formatting and totals.
- Holdings show each stock's weight in the portfolio as a bar, with cash as
  its own row.
- Cash changes in the transaction history are green (in) or red (out).

## 4. Charts and statistics

- **Price history (option 24)** is a filled line chart with a price axis and
  dates. Under it are the first, last, low and high prices and the % change.
- **Prediction (option 25)** draws the last year of real prices with the
  forecast after it, in a second colour, so the trend line can be checked
  against the data it was fitted to. A summary gives the predicted change, and
  a table shows sample predicted prices.
- **Statistics (options 26, 27):**
  - Each stock's coefficient of variation and beta is labelled in words
    ("steadier than the market", "swings more than the market").
  - The correlation matrix is a colour heatmap with a legend.
  - Each row says whether it came from the cache or was computed now, and a
    closing line sums up the cache hits. This shows the stored cache in
    action.

## Keeping scripted use working

The rich output turns on only when stdout is a terminal and `NO_COLOR` is not
set. Pickers additionally need stdin to be a terminal. Otherwise the program
prints exactly the plain text it printed before. We checked this by running
the old and new builds on the same input, covering every menu option, and
comparing the output: they were identical. So our automated tests and the
demo seed script, which drive the app through pipes, work unchanged.
`STOCKNET_UI=plain` forces the plain form anywhere.
