#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"

namespace stocknet::ui::reviews {

namespace {

std::optional<int> prompt_list_id(std::istream& input, std::ostream& screen) {
    const auto number = input::parse_int(input::trim(prompt_line("List ID: ", input, screen)));
    if (!number) screen << "Invalid list ID.\n";
    return number;
}

} // namespace

void write_review(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id(input, screen);
    if (!number) return;
    const std::string text = prompt_line("Review (one line, max 4000 chars): ", input, screen);

    switch (db::write_review(database, *number, *login.username, text)) {
    case db::ReviewStatus::Created: screen << "Review posted.\n"; break;
    case db::ReviewStatus::Updated: screen << "Review updated.\n"; break;
    case db::ReviewStatus::NoAccess: screen << "List not found or not accessible to you.\n"; break;
    case db::ReviewStatus::OwnList: screen << "You can't review your own list.\n"; break;
    case db::ReviewStatus::Invalid: screen << "Review must be 1 to 4000 characters.\n"; break;
    }
}

void delete_review(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id(input, screen);
    if (!number) return;
    std::string reviewer = input::trim(prompt_line("Reviewer username (blank = you): ", input, screen));
    if (reviewer.empty()) reviewer = *login.username;

    const bool worked = db::delete_review(database, *number, *login.username, reviewer);
    screen << (worked ? "Review deleted.\n"
               : "No such review, or you are neither its author nor the list's creator.\n");
}

void show_reviews(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id(input, screen);
    if (!number) return;

    const auto rows = db::list_visible_reviews(database, *number, *login.username);
    if (!rows) {
        screen << "List not found or not accessible to you.\n";
        return;
    }
    if (rows->empty()) {
        screen << "No reviews visible to you.\n";
        return;
    }
    screen << "Reviews:\n";
    for (const auto& row : *rows) {
        screen << "- " << row.username << " (" << row.updated_at;
        if (row.updated_at != row.created_at) screen << ", edited";
        screen << "): " << row.review_text << '\n';
    }
}

} // namespace stocknet::ui::reviews
