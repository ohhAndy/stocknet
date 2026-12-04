#include "ui/ui.hpp"

#include <cstdio>
#include <iomanip>
#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

namespace stocknet::ui::portfolio {

namespace {

const char* describe(db::TxStatus status) {
    switch (status) {
    case db::TxStatus::Ok: return "Done.";
    case db::TxStatus::NotFound: return "Portfolio not found or not owned by you.";
    case db::TxStatus::InvalidAmount: return "Invalid amount (use a positive number with at most 2 decimals).";
    case db::TxStatus::InsufficientCash: return "Insufficient cash.";
    case db::TxStatus::InsufficientShares: return "Insufficient shares.";
    case db::TxStatus::UnknownSymbol: return "Unknown symbol.";
    case db::TxStatus::NoPrice: return "No price data for that symbol.";
    case db::TxStatus::SamePortfolio: return "Source and destination must be different portfolios.";
    }
    return "Failed.";
}

double number_of(const std::string& text) {
    return text.empty() ? 0.0 : std::stod(text);
}

std::string cents(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", value);
    return text;
}

std::optional<db::PortfolioRow> find_portfolio(pqxx::connection& database, const Session& login, int number) {
    for (auto& row : db::list_portfolios(database, *login.username)) {
        if (row.portfolio_id == number) return row;
    }
    return std::nullopt;
}

// After a cash change in a terminal, show the new balance.
void show_cash(pqxx::connection& database, const Session& login, int number, std::ostream& screen) {
    if (!style::fancy()) return;
    if (const auto row = find_portfolio(database, login, number)) {
        style::info(screen, "Cash in " + style::bold(row->name) + " is now " + style::money(row->cash) + ".");
    }
}

void report_trade(const char* verb, const std::string& symbol, int quantity,
                  const db::TradeResult& result, std::ostream& screen) {
    if (result.status != db::TxStatus::Ok) {
        style::fail(screen, describe(result.status));
        return;
    }
    if (style::fancy()) {
        style::ok(screen, std::string{verb} + ' ' + std::to_string(quantity) + ' ' + style::bold(symbol) + " at " +
                              style::price(result.price) + " (close of " + result.price_date + "), total " +
                              style::money(result.total) + ".");
        return;
    }
    screen << verb << ' ' << quantity << ' ' << symbol << " at " << result.price
           << " (close of " << result.price_date << "), total " << result.total << ".\n";
}

void trade(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen, bool buying) {
    if (!require_login(login, screen)) return;

    const auto number = pick_portfolio(database, login, "Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const auto quantity = input::parse_positive_int(input::trim(prompt_line("Shares: ", input, screen)));
    if (!quantity) {
        style::fail(screen, "Shares must be a positive whole number.");
        return;
    }

    if (buying) {
        report_trade("Bought", symbol, *quantity,
                     db::buy_stock(database, *login.username, *number, symbol, *quantity), screen);
    } else {
        report_trade("Sold", symbol, *quantity,
                     db::sell_stock(database, *login.username, *number, symbol, *quantity), screen);
    }
    show_cash(database, login, *number, screen);
}

void print_holdings_table(const db::PortfolioRow& portfolio, const std::vector<db::HoldingRow>& holdings,
                          std::ostream& screen) {
    const double total = number_of(portfolio.total_value);
    auto weight = [&](double value) {
        if (total <= 0) return std::string{};
        char text[16];
        std::snprintf(text, sizeof text, "%5.1f%% ", value / total * 100.0);
        return std::string{text} + style::cyan(style::bar(value / total, 12));
    };

    style::heading(screen, portfolio.name + " (#" + std::to_string(portfolio.portfolio_id) + ")",
                   "valued at each stock's latest close");
    style::Table table{{"Symbol", "Shares", "Last close", "As of", "Market value", "Weight"},
                       {false, true, true, false, true, false}, {}, {}};
    for (const auto& row : holdings) {
        table.rows.push_back({style::bold(row.symbol), std::to_string(row.shares), style::price(row.last_close),
                              row.last_date.empty() ? "n/a" : row.last_date, style::money(row.market_value),
                              weight(number_of(row.market_value))});
    }
    table.footer.push_back({"Cash", "", "", "", style::money(portfolio.cash), weight(number_of(portfolio.cash))});
    table.footer.push_back({style::bold("Total"), "", "", "", style::bold(style::money(portfolio.total_value)), ""});
    table.print(screen);
}

} // namespace

void create_portfolio(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string title = input::trim(prompt_line("Portfolio name: ", input, screen));
    if (title.empty()) {
        style::fail(screen, "Portfolio name is required.");
        return;
    }
    const auto number = db::create_portfolio(database, *login.username, title);
    if (!number) {
        style::fail(screen, "Could not create portfolio (duplicate name or invalid input).");
        return;
    }
    style::ok(screen, "Created portfolio #" + std::to_string(*number) + ".");
}

void show_portfolios(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto items = db::list_portfolios(database, *login.username);
    if (items.empty()) {
        style::info(screen, "No portfolios.");
        return;
    }
    if (style::fancy()) {
        style::heading(screen, "Your portfolios", "stocks valued at their latest close");
        style::Table table{{"#", "Name", "Cash", "Stocks", "Total"}, {true, false, true, true, true}, {}, {}};
        double cash = 0, stocks = 0, total = 0;
        for (const auto& item : items) {
            table.rows.push_back({std::to_string(item.portfolio_id), style::bold(item.name), style::money(item.cash),
                                  style::money(item.stock_value), style::money(item.total_value)});
            cash += number_of(item.cash);
            stocks += number_of(item.stock_value);
            total += number_of(item.total_value);
        }
        table.footer.push_back({"", style::bold("All"), style::money(cents(cash)), style::money(cents(stocks)),
                                style::bold(style::money(cents(total)))});
        table.print(screen);
        return;
    }
    screen << "Portfolios (stock value at latest close):\n";
    for (const auto& item : items) {
        screen << "- #" << item.portfolio_id << ' ' << item.name
               << "  cash " << item.cash
               << "  stocks " << item.stock_value
               << "  total " << item.total_value << '\n';
    }
}

void show_holdings(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_portfolio(database, login, "Portfolio ID: ", input, screen);
    if (!number) return;
    const auto holdings = db::get_holdings(database, *login.username, *number);
    if (!holdings) {
        style::fail(screen, describe(db::TxStatus::NotFound));
        return;
    }
    if (style::fancy()) {
        if (const auto portfolio = find_portfolio(database, login, *number)) {
            print_holdings_table(*portfolio, *holdings, screen);
            return;
        }
    }
    if (holdings->empty()) {
        style::info(screen, "No holdings.");
        return;
    }
    screen << std::left << std::setw(8) << "Symbol" << std::right << std::setw(10) << "Shares"
           << std::setw(14) << "Last close" << std::setw(13) << "Close date"
           << std::setw(16) << "Market value" << '\n';
    for (const auto& row : *holdings) {
        screen << std::left << std::setw(8) << row.symbol << std::right << std::setw(10) << row.shares
               << std::setw(14) << (row.last_close.empty() ? "n/a" : row.last_close)
               << std::setw(13) << (row.last_date.empty() ? "n/a" : row.last_date)
               << std::setw(16) << (row.market_value.empty() ? "n/a" : row.market_value) << '\n';
    }
}

void deposit(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_portfolio(database, login, "Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string amount = input::trim(prompt_line("Amount to deposit: ", input, screen));
    const auto status = db::deposit_cash(database, *login.username, *number, amount);
    if (status != db::TxStatus::Ok) {
        style::fail(screen, describe(status));
        return;
    }
    style::ok(screen, "Deposited.");
    show_cash(database, login, *number, screen);
}

void withdraw(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_portfolio(database, login, "Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string amount = input::trim(prompt_line("Amount to withdraw: ", input, screen));
    const auto status = db::withdraw_cash(database, *login.username, *number, amount);
    if (status != db::TxStatus::Ok) {
        style::fail(screen, describe(status));
        return;
    }
    style::ok(screen, "Withdrew.");
    show_cash(database, login, *number, screen);
}

void transfer(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto from = pick_portfolio(database, login, "From portfolio ID: ", input, screen);
    if (!from) return;
    const auto to = pick_portfolio(database, login, "To portfolio ID: ", input, screen, false);
    if (!to) return;
    const std::string amount = input::trim(prompt_line("Amount to transfer: ", input, screen));
    const auto status = db::transfer_cash(database, *login.username, *from, *to, amount);
    if (status != db::TxStatus::Ok) {
        style::fail(screen, describe(status));
        return;
    }
    style::ok(screen, "Transferred.");
    show_cash(database, login, *from, screen);
    show_cash(database, login, *to, screen);
}

void buy(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    trade(database, login, input, screen, true);
}

void sell(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    trade(database, login, input, screen, false);
}

void show_history(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_portfolio(database, login, "Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string limit_text = input::trim(prompt_line("How many (blank = 20): ", input, screen));
    int limit = 20;
    if (!limit_text.empty()) {
        const auto parsed = input::parse_positive_int(limit_text);
        if (!parsed) {
            style::fail(screen, "Invalid count.");
            return;
        }
        limit = *parsed;
    }

    const auto rows = db::list_transactions(database, *login.username, *number, limit);
    if (!rows) {
        style::fail(screen, describe(db::TxStatus::NotFound));
        return;
    }
    if (rows->empty()) {
        style::info(screen, "No transactions.");
        return;
    }
    if (style::fancy()) {
        style::heading(screen, "Transactions", "newest first");
        style::Table table{{"#", "When", "Action", "Details", "Cash"}, {true, false, false, false, true}, {}, {}};
        for (const auto& row : *rows) {
            std::string details;
            if (!row.symbol.empty()) {
                details = std::to_string(row.quantity) + ' ' + style::bold(row.symbol) + " @ " + style::price(row.price);
            }
            if (row.other_portfolio_id) {
                details = (row.action == "TRANSFER_IN" ? "from #" : "to #") + std::to_string(*row.other_portfolio_id);
            }
            table.rows.push_back({std::to_string(row.transaction_id), row.created_at.substr(0, 16), row.action, details,
                                  style::signed_money(row.cash_delta)});
        }
        table.print(screen);
        return;
    }
    screen << "Transactions (newest first):\n";
    for (const auto& row : *rows) {
        screen << "- #" << row.transaction_id << ' ' << row.created_at << ' ' << row.action;
        if (!row.symbol.empty()) {
            screen << ' ' << row.quantity << ' ' << row.symbol << " @ " << row.price;
        }
        if (row.other_portfolio_id) {
            screen << (row.action == "TRANSFER_IN" ? " from #" : " to #") << *row.other_portfolio_id;
        }
        screen << "  cash " << (row.cash_delta.rfind('-', 0) == 0 ? "" : "+") << row.cash_delta << '\n';
    }
}

} // namespace stocknet::ui::portfolio
