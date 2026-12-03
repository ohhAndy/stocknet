#include <exception>
#include <iostream>
#include <string>

#include "db.hpp"
#include "ui.hpp"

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
