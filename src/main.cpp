#include <exception>
#include <iostream>
#include <string>
#include <string_view>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"
#include "ui/ui.hpp"

namespace {

namespace ui = stocknet::ui;
using Db = pqxx::connection;
using Session = ui::Session;

// One menu entry: the key the user types, its label, and its action.
struct MenuItem {
    std::string_view key;
    std::string_view label;
    void (*action)(Db&, Session&);
};

// The menu in display order. An empty entry prints a blank line between groups.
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

// Headings for the groups above, in order (the fancy menu only).
const std::string_view kGroups[] = {"Account", "Friends", "Stock lists", "Portfolios", "Stocks & statistics", "Reviews"};

constexpr std::size_t kMenuWidth = 76;

bool needs_login(std::string_view key) {
    return key != "1" && key != "2";
}

void print_fancy_menu(const Session& login) {
    namespace style = ui::style;
    const std::string title = style::paint("1;36", "stocknet") + style::dim("  ·  portfolios, stock lists & friends");
    const std::string who = login.logged_in() ? style::green("● ") + style::bold(*login.username)
                                              : style::dim("○ not logged in");
    const std::size_t gap = kMenuWidth - 4 - style::width_of(title) - style::width_of(who);

    std::string rule;
    for (std::size_t i = 0; i < kMenuWidth - 2; ++i) rule += "─";
    std::cout << '\n' << style::dim("╭" + rule + "╮") << '\n'
              << style::dim("│") << ' ' << title << std::string(gap, ' ') << who << ' ' << style::dim("│") << '\n'
              << style::dim("╰" + rule + "╯") << '\n';

    // Two columns per group; options that need a login are greyed out until then.
    std::size_t group = 0, column = 0;
    auto heading = [&](std::size_t index) {
        if (column == 1) std::cout << '\n';
        column = 0;
        std::cout << ' ' << style::paint("1;33", std::string{kGroups[index]}) << '\n';
    };
    heading(group);
    for (const auto& item : kMenu) {
        if (item.key.empty()) {
            heading(++group);
            continue;
        }
        const bool disabled = !login.logged_in() && needs_login(item.key);
        const std::string key = style::pad(std::string{item.key}, 4, true);
        const std::string cell = disabled ? style::dim(key + "  " + std::string{item.label})
                                          : style::bold(key) + "  " + std::string{item.label};
        std::cout << style::pad(cell, (kMenuWidth - 2) / 2, false);
        if (++column == 2) {
            std::cout << '\n';
            column = 0;
        }
    }
    if (column == 1) std::cout << '\n';
    std::cout << '\n' << style::bold(style::pad("0", 4, true)) << "  Quit"
              << style::dim("        Type a number. Press Enter on its own to see this menu again.") << '\n';
}

void print_prompt(const Session& login) {
    namespace style = ui::style;
    std::cout << '\n' << (login.logged_in() ? style::green(*login.username) : style::dim("guest"))
              << style::dim(" (Enter = menu)") << ' ' << style::paint("1;36", "›") << ' ' << std::flush;
}

void print_menu(const Session& login) {
    if (ui::style::fancy()) {
        print_fancy_menu(login);
        print_prompt(login);
        return;
    }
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
        if (ui::style::fancy()) {
            std::cout << ui::style::dim("Connected to \"" + std::string{database.dbname()} + "\" as \"" +
                                        std::string{database.username()} + "\", PostgreSQL " +
                                        std::to_string(version / 10000) + "." + std::to_string(version % 10000))
                      << '\n';
        } else {
            std::cout << "Connected to database \"" << database.dbname() << "\" as \""
                  << database.username() << "\"\n"
                  << "PostgreSQL server version " << version / 10000 << '.' << version % 10000
                  << " (" << version << ")\n";
        }

        // In an interactive terminal the full menu shows only at the start and
        // when asked for (Enter), so each result stays on screen.
        const bool interactive = ui::style::interactive();
        bool show_menu = true;
        std::string choice;
        while (true) {
            if (show_menu) {
                print_menu(login);
            } else {
                print_prompt(login);
            }
            if (!std::getline(std::cin, choice)) break;
            if (interactive) choice = ui::input::trim(choice);
            if (choice == "0" || choice == "q") break;
            if (interactive && choice.empty()) {
                show_menu = true;
                continue;
            }

            show_menu = !interactive;
            if (const MenuItem* item = find_item(choice)) {
                if (interactive) std::cout << ui::style::dim("── " + std::string{item->label} + " ──") << '\n';
                item->action(database, login);
            } else {
                ui::style::fail(std::cout, "Unknown option: " + choice);
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
