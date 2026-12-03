#include "ui/ui.hpp"

#include <iomanip>
#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"

namespace stocknet::ui::lists {

namespace {

std::optional<int> prompt_list_id(const std::string& message, std::istream& input, std::ostream& screen) {
    const auto number = input::parse_int(input::trim(prompt_line(message, input, screen)));
    if (!number) screen << "Invalid list ID.\n";
    return number;
}

const char* describe(db::ListEditStatus status) {
    switch (status) {
    case db::ListEditStatus::Ok: return "Done.";
    case db::ListEditStatus::NotFound: return "List not found or not owned by you.";
    case db::ListEditStatus::UnknownSymbol: return "Unknown symbol.";
    case db::ListEditStatus::InvalidAmount: return "Shares must be a positive whole number.";
    case db::ListEditStatus::NotInList: return "That stock is not in the list.";
    case db::ListEditStatus::InsufficientShares: return "The list has fewer shares than that.";
    }
    return "Failed.";
}

} // namespace

void create_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string title = input::trim(prompt_line("List name: ", input, screen));
    if (title.empty()) {
        screen << "List name is required.\n";
        return;
    }
    const bool public_list = input::parse_yes(prompt_line("Public? (y/n): ", input, screen));

    const auto new_number = db::create_stock_list(database, *login.username, title, public_list);
    if (!new_number.has_value()) {
        screen << "Could not create list (duplicate name or invalid input).\n";
        return;
    }

    screen << "Created list #" << *new_number << ".\n";
}

void set_visibility(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID: ", input, screen);
    if (!number) return;
    const bool public_list = input::parse_yes(prompt_line("Public? (y/n): ", input, screen));

    const bool worked = db::set_list_visibility(database, *number, *login.username, public_list);
    screen << (worked ? "Visibility updated.\n" : "List not found or not owned by you.\n");
}

void share_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID to share: ", input, screen);
    if (!number) return;
    const std::string person = input::trim(prompt_line("Share with username: ", input, screen));

    const bool worked = db::share_list_with_user(database, *number, *login.username, person);
    screen << (worked ? "List shared.\n"
               : "Share failed (owner mismatch, not friends, or user/list not found).\n");
}

void unshare_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID to unshare: ", input, screen);
    if (!number) return;
    const std::string person = input::trim(prompt_line("Unshare with username: ", input, screen));

    const bool worked = db::unshare_list_with_user(database, *number, *login.username, person);
    screen << (worked ? "Unshared.\n" : "No matching share found or list not owned by you.\n");
}

void show_accessible_lists(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto lists = db::list_accessible_lists(database, *login.username);
    if (lists.empty()) {
        screen << "No accessible lists.\n";
        return;
    }

    screen << "Accessible lists:\n";
    for (const auto& item : lists) {
        std::string label = "private";
        if (item.creator_username == *login.username) {
            label = item.is_public ? "your-public" : "your-private";
        } else if (item.is_public) {
            label = "public";
        } else if (item.is_shared_with_me) {
            label = "shared";
        }

        screen << "- #" << item.list_id << " " << item.creator_username << "/" << item.name
            << " [" << label << "]\n";
    }
}

void add_stock(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID: ", input, screen);
    if (!number) return;
    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const auto shares = input::parse_positive_int(input::trim(prompt_line("Shares: ", input, screen)));
    if (!shares) {
        screen << describe(db::ListEditStatus::InvalidAmount) << '\n';
        return;
    }

    const auto status = db::add_list_item(database, *login.username, *number, symbol, *shares);
    screen << (status == db::ListEditStatus::Ok ? "Added." : describe(status)) << '\n';
}

void remove_stock(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID: ", input, screen);
    if (!number) return;
    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const std::string shares_text = input::trim(prompt_line("Shares to remove (blank = all): ", input, screen));
    std::optional<int> shares;
    if (!shares_text.empty()) {
        shares = input::parse_positive_int(shares_text);
        if (!shares) {
            screen << describe(db::ListEditStatus::InvalidAmount) << '\n';
            return;
        }
    }

    const auto status = db::remove_list_item(database, *login.username, *number, symbol, shares);
    screen << (status == db::ListEditStatus::Ok ? "Removed." : describe(status)) << '\n';
}

void show_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID: ", input, screen);
    if (!number) return;
    const auto items = db::list_items(database, *login.username, *number);
    if (!items) {
        screen << "List not found or not accessible to you.\n";
        return;
    }
    if (items->empty()) {
        screen << "The list is empty.\n";
        return;
    }
    screen << std::left << std::setw(8) << "Symbol" << std::right << std::setw(10) << "Shares"
           << std::setw(14) << "Last close" << std::setw(13) << "Close date"
           << std::setw(16) << "Market value" << '\n';
    for (const auto& row : *items) {
        screen << std::left << std::setw(8) << row.symbol << std::right << std::setw(10) << row.shares
               << std::setw(14) << (row.last_close.empty() ? "n/a" : row.last_close)
               << std::setw(13) << (row.last_date.empty() ? "n/a" : row.last_date)
               << std::setw(16) << (row.market_value.empty() ? "n/a" : row.market_value) << '\n';
    }
}

void delete_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = prompt_list_id("List ID: ", input, screen);
    if (!number) return;
    if (!input::parse_yes(prompt_line("Delete this list with its stocks, shares and reviews? (y/n): ", input, screen))) {
        screen << "Not deleted.\n";
        return;
    }

    const bool worked = db::delete_stock_list(database, *login.username, *number);
    screen << (worked ? "Deleted list.\n" : "List not found or not owned by you.\n");
}

} // namespace stocknet::ui::lists
