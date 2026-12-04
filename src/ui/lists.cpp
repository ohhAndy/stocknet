#include "ui/ui.hpp"

#include <cstdio>
#include <iomanip>
#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

namespace stocknet::ui::lists {

namespace {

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
        style::fail(screen, "List name is required.");
        return;
    }
    const bool public_list = input::parse_yes(prompt_line("Public? (y/n): ", input, screen));

    const auto new_number = db::create_stock_list(database, *login.username, title, public_list);
    if (!new_number.has_value()) {
        style::fail(screen, "Could not create list (duplicate name or invalid input).");
        return;
    }

    style::ok(screen, "Created list #" + std::to_string(*new_number) + ".");
}

void set_visibility(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Owned, input, screen);
    if (!number) return;
    const bool public_list = input::parse_yes(prompt_line("Public? (y/n): ", input, screen));

    const bool worked = db::set_list_visibility(database, *number, *login.username, public_list);
    worked ? style::ok(screen, "Visibility updated.") : style::fail(screen, "List not found or not owned by you.");
}

void share_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID to share: ", ListScope::Owned, input, screen);
    if (!number) return;
    if (style::interactive()) {
        std::string names;
        for (const auto& entry : db::list_friends(database, *login.username)) {
            names += (names.empty() ? "" : ", ") + style::bold(entry.other_user);
        }
        style::info(screen, names.empty() ? "You have no friends yet; lists can only be shared with friends."
                                          : "Your friends: " + names);
    }
    const std::string person = input::trim(prompt_line("Share with username: ", input, screen));

    const bool worked = db::share_list_with_user(database, *number, *login.username, person);
    worked ? style::ok(screen, "List shared.")
           : style::fail(screen, "Share failed (owner mismatch, not friends, or user/list not found).");
}

void unshare_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID to unshare: ", ListScope::Owned, input, screen);
    if (!number) return;
    const std::string person = input::trim(prompt_line("Unshare with username: ", input, screen));

    const bool worked = db::unshare_list_with_user(database, *number, *login.username, person);
    worked ? style::ok(screen, "Unshared.") : style::fail(screen, "No matching share found or list not owned by you.");
}

void show_accessible_lists(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto lists = db::list_accessible_lists(database, *login.username);
    if (lists.empty()) {
        style::info(screen, "No accessible lists.");
        return;
    }

    if (style::fancy()) {
        style::heading(screen, "Stock lists you can see");
        style::Table table{{"#", "Owner", "Name", "Visibility", ""}, {true, false, false, false, false}, {}, {}};
        for (const auto& item : lists) {
            const bool mine = item.creator_username == *login.username;
            const std::string badge = item.visibility == "public"   ? style::green("public")
                                      : item.visibility == "shared" ? style::cyan("shared")
                                                                    : style::dim("private");
            table.rows.push_back({std::to_string(item.list_id), item.creator_username, style::bold(item.name), badge,
                                  mine ? style::dim("yours") : ""});
        }
        table.print(screen);
        return;
    }
    screen << "Accessible lists:\n";
    for (const auto& item : lists) {
        screen << "- #" << item.list_id << " " << item.creator_username << "/" << item.name
            << " [" << item.visibility << "]";
        if (item.creator_username == *login.username) screen << " (yours)";
        screen << '\n';
    }
}

void add_stock(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Owned, input, screen);
    if (!number) return;
    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const auto shares = input::parse_positive_int(input::trim(prompt_line("Shares: ", input, screen)));
    if (!shares) {
        style::fail(screen, describe(db::ListEditStatus::InvalidAmount));
        return;
    }

    const auto status = db::add_list_item(database, *login.username, *number, symbol, *shares);
    status == db::ListEditStatus::Ok ? style::ok(screen, "Added.") : style::fail(screen, describe(status));
}

void remove_stock(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Owned, input, screen);
    if (!number) return;
    const std::string symbol = input::normalize_symbol(prompt_line("Symbol: ", input, screen));
    const std::string shares_text = input::trim(prompt_line("Shares to remove (blank = all): ", input, screen));
    std::optional<int> shares;
    if (!shares_text.empty()) {
        shares = input::parse_positive_int(shares_text);
        if (!shares) {
            style::fail(screen, describe(db::ListEditStatus::InvalidAmount));
            return;
        }
    }

    const auto status = db::remove_list_item(database, *login.username, *number, symbol, shares);
    status == db::ListEditStatus::Ok ? style::ok(screen, "Removed.") : style::fail(screen, describe(status));
}

void show_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto number = pick_list(database, login, "List ID: ", ListScope::Accessible, input, screen);
    if (!number) return;
    const auto items = db::list_items(database, *login.username, *number);
    if (!items) {
        style::fail(screen, "List not found or not accessible to you.");
        return;
    }
    if (items->empty()) {
        style::info(screen, "The list is empty.");
        return;
    }
    if (style::fancy()) {
        style::Table table{{"Symbol", "Shares", "Last close", "As of", "Market value"},
                           {false, true, true, false, true}, {}, {}};
        double total = 0;
        for (const auto& row : *items) {
            table.rows.push_back({style::bold(row.symbol), std::to_string(row.shares), style::price(row.last_close),
                                  row.last_date.empty() ? "n/a" : row.last_date, style::money(row.market_value)});
            if (!row.market_value.empty()) total += std::stod(row.market_value);
        }
        char sum[32];
        std::snprintf(sum, sizeof sum, "%.2f", total);
        table.footer.push_back({style::bold("Total"), "", "", "", style::bold(style::money(sum))});
        table.print(screen);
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

    const auto number = pick_list(database, login, "List ID: ", ListScope::Owned, input, screen);
    if (!number) return;
    if (!input::parse_yes(prompt_line("Delete this list with its stocks, shares and reviews? (y/n): ", input, screen))) {
        style::info(screen, "Not deleted.");
        return;
    }

    const bool worked = db::delete_stock_list(database, *login.username, *number);
    worked ? style::ok(screen, "Deleted list.") : style::fail(screen, "List not found or not owned by you.");
}

} // namespace stocknet::ui::lists
