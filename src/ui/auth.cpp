#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

namespace stocknet::ui {

bool require_login(const Session& login, std::ostream& screen) {
    if (login.logged_in()) return true;
    style::fail(screen, style::fancy() ? "You must log in first: option 2 (Login) or 1 (Register)."
                                       : "You must log in first.");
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
        style::fail(screen, "Username and password can't be empty.");
        return;
    }

    if (!db::create_user(database, user, pass_text)) {
        style::fail(screen, "Registration failed.");
        return;
    }

    login.username = user;
    style::ok(screen, "Registered and logged in as " + style::bold(user) + ".");
}

void login_user(pqxx::connection& database, Session& login, std::istream& input, std::ostream& screen) {
    const std::string user = input::trim(prompt_line("Username: ", input, screen));
    const std::string pass_text = prompt_line("Password: ", input, screen);

    if (!db::authenticate_user(database, user, pass_text)) {
        style::fail(screen, "Login failed.");
        return;
    }

    login.username = user;
    style::ok(screen, "Logged in as " + style::bold(user) + ".");
}

void logout_user(Session& login, std::ostream& screen) {
    if (!login.logged_in()) {
        style::info(screen, "No active session.");
        return;
    }

    style::ok(screen, "Logged out from " + *login.username + ".");
    login.username.reset();
}

}

}
