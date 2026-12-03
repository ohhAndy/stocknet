#include "ui/ui.hpp"

#include <iomanip>
#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"

namespace stocknet::ui::portfolio {

namespace {

std::optional<int> prompt_portfolio_id(const std::string& message, std::istream& input, std::ostream& screen) {
    const auto number = input::parse_int(input::trim(prompt_line(message, input, screen)));
    if (!number) screen << "Invalid portfolio ID.\n";
    return number;
}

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

void report_trade(const char* verb, const std::string& symbol, int quantity,
                  const db::TradeResult& result, std::ostream& screen) {
    if (result.status != db::TxStatus::Ok) {
        screen << describe(result.status) << '\n';
        return;
    }
    screen << verb << ' ' << quantity << ' ' << symbol << " at " << result.price
           << " (close of " << result.price_date << "), total " << result.total << ".\n";
}

void trade(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen, bool buying) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_portfolio_id("Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const auto quantity = input::parse_positive_int(input::trim(prompt_line("Shares: ", input, screen)));
    if (!quantity) {
        screen << "Shares must be a positive whole number.\n";
        return;
    }

    if (buying) {
        report_trade("Bought", symbol, *quantity,
                     db::buy_stock(database, *login.username, *number, symbol, *quantity), screen);
    } else {
        report_trade("Sold", symbol, *quantity,
                     db::sell_stock(database, *login.username, *number, symbol, *quantity), screen);
    }
}

} // namespace

void create_portfolio(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string title = input::trim(prompt_line("Portfolio name: ", input, screen));
    if (title.empty()) {
        screen << "Portfolio name is required.\n";
        return;
    }
    const auto number = db::create_portfolio(database, *login.username, title);
    if (!number) {
        screen << "Could not create portfolio (duplicate name or invalid input).\n";
        return;
    }
    screen << "Created portfolio #" << *number << ".\n";
}

void show_portfolios(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto items = db::list_portfolios(database, *login.username);
    if (items.empty()) {
        screen << "No portfolios.\n";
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

    const auto number = prompt_portfolio_id("Portfolio ID: ", input, screen);
    if (!number) return;
    const auto holdings = db::get_holdings(database, *login.username, *number);
    if (!holdings) {
        screen << describe(db::TxStatus::NotFound) << '\n';
        return;
    }
    if (holdings->empty()) {
        screen << "No holdings.\n";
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

    const auto number = prompt_portfolio_id("Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string amount = input::trim(prompt_line("Amount to deposit: ", input, screen));
    const auto status = db::deposit_cash(database, *login.username, *number, amount);
    screen << (status == db::TxStatus::Ok ? "Deposited." : describe(status)) << '\n';
}

void withdraw(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_portfolio_id("Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string amount = input::trim(prompt_line("Amount to withdraw: ", input, screen));
    const auto status = db::withdraw_cash(database, *login.username, *number, amount);
    screen << (status == db::TxStatus::Ok ? "Withdrew." : describe(status)) << '\n';
}

void transfer(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto from = prompt_portfolio_id("From portfolio ID: ", input, screen);
    if (!from) return;
    const auto to = prompt_portfolio_id("To portfolio ID: ", input, screen);
    if (!to) return;
    const std::string amount = input::trim(prompt_line("Amount to transfer: ", input, screen));
    const auto status = db::transfer_cash(database, *login.username, *from, *to, amount);
    screen << (status == db::TxStatus::Ok ? "Transferred." : describe(status)) << '\n';
}

void buy(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    trade(database, login, input, screen, true);
}

void sell(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    trade(database, login, input, screen, false);
}

void show_history(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_portfolio_id("Portfolio ID: ", input, screen);
    if (!number) return;
    const std::string limit_text = input::trim(prompt_line("How many (blank = 20): ", input, screen));
    int limit = 20;
    if (!limit_text.empty()) {
        const auto parsed = input::parse_positive_int(limit_text);
        if (!parsed) {
            screen << "Invalid count.\n";
            return;
        }
        limit = *parsed;
    }

    const auto rows = db::list_transactions(database, *login.username, *number, limit);
    if (!rows) {
        screen << describe(db::TxStatus::NotFound) << '\n';
        return;
    }
    if (rows->empty()) {
        screen << "No transactions.\n";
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
