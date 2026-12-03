#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"

namespace stocknet::ui {

bool require_login(const Session& login, std::ostream& screen) {
    if (login.logged_in()) return true;
    screen << "You must log in first.\n";
    return false;
}

std::string prompt_line(const std::string& message, std::istream& input, std::ostream& screen) {
    screen << message << std::flush;
    std::string answer;
    std::getline(input, answer);
    return answer;
}

namespace auth {

void register_user(pqxx::connection& database, Session& login, std::istream& input, std::ostream& screen) {
    // Usernames are trimmed; passwords are used exactly as typed.
    const std::string user = input::trim(prompt_line("New username: ", input, screen));
    const std::string pass_text = prompt_line("New password: ", input, screen);

    if (user.empty() || pass_text.empty()) {
        screen << "Username and password can't be empty.\n";
        return;
    }

    if (!db::create_user(database, user, pass_text)) {
        screen << "Registration failed.\n";
        return;
    }

    login.username = user;
    screen << "Registered and logged in as " << user << ".\n";
}

void login_user(pqxx::connection& database, Session& login, std::istream& input, std::ostream& screen) {
    const std::string user = input::trim(prompt_line("Username: ", input, screen));
    const std::string pass_text = prompt_line("Password: ", input, screen);

    if (!db::authenticate_user(database, user, pass_text)) {
        screen << "Login failed.\n";
        return;
    }

    login.username = user;
    screen << "Logged in as " << user << ".\n";
}

void logout_user(Session& login, std::ostream& screen) {
    if (!login.logged_in()) {
        screen << "No active session.\n";
        return;
    }

    screen << "Logged out from " << *login.username << ".\n";
    login.username.reset();
}

}

}
