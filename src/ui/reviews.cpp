#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

namespace stocknet::ui::reviews {

void write_review(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Accessible, input, screen);
    if (!number) return;
    const std::string text = prompt_line("Review (one line, max 4000 chars): ", input, screen);

    switch (db::write_review(database, *number, *login.username, text)) {
    case db::ReviewStatus::Created: style::ok(screen, "Review posted."); break;
    case db::ReviewStatus::Updated: style::ok(screen, "Review updated."); break;
    case db::ReviewStatus::NoAccess: style::fail(screen, "List not found or not accessible to you."); break;
    case db::ReviewStatus::OwnList: style::fail(screen, "You can't review your own list."); break;
    case db::ReviewStatus::Invalid: style::fail(screen, "Review must be 1 to 4000 characters."); break;
    }
}

void delete_review(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Accessible, input, screen);
    if (!number) return;
    std::string reviewer = input::trim(prompt_line("Reviewer username (blank = you): ", input, screen));
    if (reviewer.empty()) reviewer = *login.username;

    const bool worked = db::delete_review(database, *number, *login.username, reviewer);
    worked ? style::ok(screen, "Review deleted.")
           : style::fail(screen, "No such review, or you are neither its author nor the list's creator.");
}

void show_reviews(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Accessible, input, screen);
    if (!number) return;

    const auto rows = db::list_visible_reviews(database, *number, *login.username);
    if (!rows) {
        style::fail(screen, "List not found or not accessible to you.");
        return;
    }
    if (rows->empty()) {
        style::info(screen, "No reviews visible to you.");
        return;
    }
    if (style::fancy()) {
        style::heading(screen, "Reviews", "newest first");
        for (const auto& row : *rows) {
            screen << "  " << style::bold(row.username) << style::dim("  " + row.updated_at.substr(0, 16));
            if (row.updated_at != row.created_at) screen << style::dim(" (edited)");
            screen << "\n  " << style::dim("│") << ' ' << row.review_text << "\n\n";
        }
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
