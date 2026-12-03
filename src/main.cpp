#include <exception>
#include <iostream>
#include <string>

#include "db/db.hpp"
#include "ui/ui.hpp"

namespace {

void print_menu(const stocknet::ui::Session& login) {
    std::cout << "\n=== stocknet ===\n"
              << "Session: "
              << (login.logged_in() ? *login.username : std::string{"(logged out)"})
              << "\n"
              << "1) Register\n"
              << "2) Login\n"
              << "3) Logout\n"
              << "\n"
              << "4) Send friend request\n"
              << "5) Respond to request\n"
              << "6) Remove friend\n"
              << "7) List friends\n"
              << "8) List incoming requests\n"
              << "\n"
              << "9) Create stock list\n"
              << "10) Set list visibility\n"
              << "11) Share list\n"
              << "12) Unshare list\n"
              << "13) List accessible lists\n"
              << "31) Add stock to list\n"
              << "32) Remove stock from list\n"
              << "33) View list contents\n"
              << "34) Delete list\n"
              << "\n"
              << "14) Create portfolio\n"
              << "15) List portfolios\n"
              << "16) View portfolio holdings\n"
              << "17) Deposit cash\n"
              << "18) Withdraw cash\n"
              << "19) Transfer cash between portfolios\n"
              << "20) Buy stock\n"
              << "21) Sell stock\n"
              << "22) Portfolio transaction history\n"
              << "\n"
              << "23) Record daily stock price\n"
              << "24) Stock price history\n"
              << "25) Predict stock prices\n"
              << "26) Portfolio statistics\n"
              << "27) Stock list statistics\n"
              << "\n"
              << "28) Write or edit review\n"
              << "29) Delete review\n"
              << "30) View reviews\n"
              << "\n"
              << "0) Quit\n"
              << "> " << std::flush;
}

} // namespace

int main() {
    try {
        auto database = stocknet::db::connect();
        stocknet::ui::Session login;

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

            if (choice == "1") {
                stocknet::ui::auth::register_user(database, login, std::cin, std::cout);
            } else if (choice == "2") {
                stocknet::ui::auth::login_user(database, login, std::cin, std::cout);
            } else if (choice == "3") {
                stocknet::ui::auth::logout_user(login, std::cout);
            } else if (choice == "4") {
                stocknet::ui::friends::send_request(database, login, std::cin, std::cout);
            } else if (choice == "5") {
                stocknet::ui::friends::respond_request(database, login, std::cin, std::cout);
            } else if (choice == "6") {
                stocknet::ui::friends::remove_friend(database, login, std::cin, std::cout);
            } else if (choice == "7") {
                stocknet::ui::friends::show_friends(database, login, std::cout);
            } else if (choice == "8") {
                stocknet::ui::friends::show_incoming(database, login, std::cout);
            } else if (choice == "9") {
                stocknet::ui::lists::create_list(database, login, std::cin, std::cout);
            } else if (choice == "10") {
                stocknet::ui::lists::set_visibility(database, login, std::cin, std::cout);
            } else if (choice == "11") {
                stocknet::ui::lists::share_list(database, login, std::cin, std::cout);
            } else if (choice == "12") {
                stocknet::ui::lists::unshare_list(database, login, std::cin, std::cout);
            } else if (choice == "13") {
                stocknet::ui::lists::show_accessible_lists(database, login, std::cout);
            } else if (choice == "31") {
                stocknet::ui::lists::add_stock(database, login, std::cin, std::cout);
            } else if (choice == "32") {
                stocknet::ui::lists::remove_stock(database, login, std::cin, std::cout);
            } else if (choice == "33") {
                stocknet::ui::lists::show_list(database, login, std::cin, std::cout);
            } else if (choice == "34") {
                stocknet::ui::lists::delete_list(database, login, std::cin, std::cout);
            } else if (choice == "14") {
                stocknet::ui::portfolio::create_portfolio(database, login, std::cin, std::cout);
            } else if (choice == "15") {
                stocknet::ui::portfolio::show_portfolios(database, login, std::cout);
            } else if (choice == "16") {
                stocknet::ui::portfolio::show_holdings(database, login, std::cin, std::cout);
            } else if (choice == "17") {
                stocknet::ui::portfolio::deposit(database, login, std::cin, std::cout);
            } else if (choice == "18") {
                stocknet::ui::portfolio::withdraw(database, login, std::cin, std::cout);
            } else if (choice == "19") {
                stocknet::ui::portfolio::transfer(database, login, std::cin, std::cout);
            } else if (choice == "20") {
                stocknet::ui::portfolio::buy(database, login, std::cin, std::cout);
            } else if (choice == "21") {
                stocknet::ui::portfolio::sell(database, login, std::cin, std::cout);
            } else if (choice == "22") {
                stocknet::ui::portfolio::show_history(database, login, std::cin, std::cout);
            } else if (choice == "23") {
                stocknet::ui::stocks::record_price(database, login, std::cin, std::cout);
            } else if (choice == "24") {
                stocknet::ui::stocks::show_history(database, login, std::cin, std::cout);
            } else if (choice == "25") {
                stocknet::ui::stocks::predict(database, login, std::cin, std::cout);
            } else if (choice == "26") {
                stocknet::ui::stocks::portfolio_stats(database, login, std::cin, std::cout);
            } else if (choice == "27") {
                stocknet::ui::stocks::list_stats(database, login, std::cin, std::cout);
            } else if (choice == "28") {
                stocknet::ui::reviews::write_review(database, login, std::cin, std::cout);
            } else if (choice == "29") {
                stocknet::ui::reviews::delete_review(database, login, std::cin, std::cout);
            } else if (choice == "30") {
                stocknet::ui::reviews::show_reviews(database, login, std::cin, std::cout);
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
