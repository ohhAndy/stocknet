#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"

namespace stocknet::ui::lists {

void create_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
	if (!require_login(login, screen)) return;

	const std::string title = prompt_line("List name: ", input, screen);
	const std::string answer = prompt_line("Public? (y/n): ", input, screen);
	const bool public_list = (answer == "y" || answer == "Y" || answer == "yes" || answer == "YES");

	const auto new_number = db::create_stock_list(database, *login.username, title, public_list);
	if (!new_number.has_value()) {
		screen << "Could not create list (duplicate name or invalid input).\n";
		return;
	}

	screen << "Created list #" << *new_number << ".\n";
}

void set_visibility(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
	if (!require_login(login, screen)) return;

	const std::string number_text = prompt_line("List ID: ", input, screen);
	const std::string answer = prompt_line("Public? (y/n): ", input, screen);
	int list_number = 0;
	try {
		list_number = std::stoi(number_text);
	} catch (...) {
		screen << "Invalid list ID.\n";
		return;
	}
	const bool public_list = (answer == "y" || answer == "Y" || answer == "yes" || answer == "YES");

	const bool worked = db::set_list_visibility(database, list_number, *login.username, public_list);
	screen << (worked ? "Visibility updated.\n" : "List not found or not owned by you.\n");
}

void share_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
	if (!require_login(login, screen)) return;

	const std::string number_text = prompt_line("List ID to share: ", input, screen);
	const std::string person = prompt_line("Share with username: ", input, screen);

	int list_number = 0;
	try {
		list_number = std::stoi(number_text);
	} catch (...) {
		screen << "Invalid list ID.\n";
		return;
	}

	const bool worked = db::share_list_with_user(database, list_number, *login.username, person);
	screen << (worked ? "List shared.\n"
			   : "Share failed (owner mismatch, not friends, or user/list not found).\n");
}

void unshare_list(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
	if (!require_login(login, screen)) return;

	const std::string number_text = prompt_line("List ID to unshare: ", input, screen);
	const std::string person = prompt_line("Unshare with username: ", input, screen);

	int list_number = 0;
	try {
		list_number = std::stoi(number_text);
	} catch (...) {
		screen << "Invalid list ID.\n";
		return;
	}

	const bool worked = db::unshare_list_with_user(database, list_number, *login.username, person);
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

}
