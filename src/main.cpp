#include <exception>
#include <iostream>
#include <string>
#include <string_view>

#include "db/db.hpp"
#include "ui/ui.hpp"

namespace {

namespace ui = stocknet::ui;
using Db = pqxx::connection;
using Session = ui::Session;

// One menu entry: what the user types, what the menu shows, and what runs.
// Each action is a lambda with no captures, so it converts to a plain
// function pointer.
struct MenuItem {
    std::string_view key;
    std::string_view label;
    void (*action)(Db&, Session&);
};

// The menu, in display order. An entry with an empty key prints a blank line
// between groups. Options added later (31-35) keep the existing numbers
// unchanged but are shown with the other options of their group.
const MenuItem kMenu[] = {
    {"1", "Register", [](Db& db, Session& s) { ui::auth::register_user(db, s, std::cin, std::cout); }},
    {"2", "Login", [](Db& db, Session& s) { ui::auth::login_user(db, s, std::cin, std::cout); }},
    {"3", "Logout", [](Db&, Session& s) { ui::auth::logout_user(s, std::cout); }},
    {},
    {"4", "Send friend request", [](Db& db, Session& s) { ui::friends::send_request(db, s, std::cin, std::cout); }},
    {"5", "Respond to request", [](Db& db, Session& s) { ui::friends::respond_request(db, s, std::cin, std::cout); }},
    {"6", "Remove friend", [](Db& db, Session& s) { ui::friends::remove_friend(db, s, std::cin, std::cout); }},
    {"7", "List friends", [](Db& db, Session& s) { ui::friends::show_friends(db, s, std::cout); }},
    {"8", "List incoming requests", [](Db& db, Session& s) { ui::friends::show_incoming(db, s, std::cout); }},
    {"35", "List outgoing requests", [](Db& db, Session& s) { ui::friends::show_outgoing(db, s, std::cout); }},
    {},
    {"9", "Create stock list", [](Db& db, Session& s) { ui::lists::create_list(db, s, std::cin, std::cout); }},
    {"10", "Set list visibility", [](Db& db, Session& s) { ui::lists::set_visibility(db, s, std::cin, std::cout); }},
    {"11", "Share list", [](Db& db, Session& s) { ui::lists::share_list(db, s, std::cin, std::cout); }},
    {"12", "Unshare list", [](Db& db, Session& s) { ui::lists::unshare_list(db, s, std::cin, std::cout); }},
    {"13", "List accessible lists", [](Db& db, Session& s) { ui::lists::show_accessible_lists(db, s, std::cout); }},
    {"31", "Add stock to list", [](Db& db, Session& s) { ui::lists::add_stock(db, s, std::cin, std::cout); }},
    {"32", "Remove stock from list", [](Db& db, Session& s) { ui::lists::remove_stock(db, s, std::cin, std::cout); }},
    {"33", "View list contents", [](Db& db, Session& s) { ui::lists::show_list(db, s, std::cin, std::cout); }},
    {"34", "Delete list", [](Db& db, Session& s) { ui::lists::delete_list(db, s, std::cin, std::cout); }},
    {},
    {"14", "Create portfolio", [](Db& db, Session& s) { ui::portfolio::create_portfolio(db, s, std::cin, std::cout); }},
    {"15", "List portfolios", [](Db& db, Session& s) { ui::portfolio::show_portfolios(db, s, std::cout); }},
    {"16", "View portfolio holdings", [](Db& db, Session& s) { ui::portfolio::show_holdings(db, s, std::cin, std::cout); }},
    {"17", "Deposit cash", [](Db& db, Session& s) { ui::portfolio::deposit(db, s, std::cin, std::cout); }},
    {"18", "Withdraw cash", [](Db& db, Session& s) { ui::portfolio::withdraw(db, s, std::cin, std::cout); }},
    {"19", "Transfer cash between portfolios", [](Db& db, Session& s) { ui::portfolio::transfer(db, s, std::cin, std::cout); }},
    {"20", "Buy stock", [](Db& db, Session& s) { ui::portfolio::buy(db, s, std::cin, std::cout); }},
    {"21", "Sell stock", [](Db& db, Session& s) { ui::portfolio::sell(db, s, std::cin, std::cout); }},
    {"22", "Portfolio transaction history", [](Db& db, Session& s) { ui::portfolio::show_history(db, s, std::cin, std::cout); }},
    {},
    {"23", "Record daily stock price", [](Db& db, Session& s) { ui::stocks::record_price(db, s, std::cin, std::cout); }},
    {"24", "Stock price history", [](Db& db, Session& s) { ui::stocks::show_history(db, s, std::cin, std::cout); }},
    {"25", "Predict stock prices", [](Db& db, Session& s) { ui::stocks::predict(db, s, std::cin, std::cout); }},
    {"26", "Portfolio statistics", [](Db& db, Session& s) { ui::stocks::portfolio_stats(db, s, std::cin, std::cout); }},
    {"27", "Stock list statistics", [](Db& db, Session& s) { ui::stocks::list_stats(db, s, std::cin, std::cout); }},
    {},
    {"28", "Write or edit review", [](Db& db, Session& s) { ui::reviews::write_review(db, s, std::cin, std::cout); }},
    {"29", "Delete review", [](Db& db, Session& s) { ui::reviews::delete_review(db, s, std::cin, std::cout); }},
    {"30", "View reviews", [](Db& db, Session& s) { ui::reviews::show_reviews(db, s, std::cin, std::cout); }},
};

void print_menu(const Session& login) {
    std::cout << "\n=== stocknet ===\n"
              << "Session: " << (login.logged_in() ? *login.username : std::string{"(logged out)"}) << '\n';
    for (const auto& item : kMenu) {
        if (item.key.empty()) {
            std::cout << '\n';
        } else {
            std::cout << item.key << ") " << item.label << '\n';
        }
    }
    std::cout << "\n0) Quit\n> " << std::flush;
}

const MenuItem* find_item(std::string_view key) {
    for (const auto& item : kMenu) {
        if (!item.key.empty() && item.key == key) return &item;
    }
    return nullptr;
}

} // namespace

int main() {
    try {
        auto database = stocknet::db::connect();
        Session login;

        const int version = database.server_version();
        std::cout << "Connected to database \"" << database.dbname() << "\" as \""
                  << database.username() << "\"\n"
                  << "PostgreSQL server version " << version / 10000 << '.' << version % 10000
                  << " (" << version << ")\n";

        std::string choice;
        while (true) {
            print_menu(login);
            if (!std::getline(std::cin, choice)) break;
            if (choice == "0" || choice == "q") break;

            if (const MenuItem* item = find_item(choice)) {
                item->action(database, login);
            } else {
                std::cout << "Unknown option: " << choice << '\n';
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
