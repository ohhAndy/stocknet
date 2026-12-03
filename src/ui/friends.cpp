#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"

namespace stocknet::ui::friends {

void send_request(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string friend_name = input::trim(prompt_line("Send request to username: ", input, screen));
    if (friend_name.empty()) {
        screen << "Username is required.\n";
        return;
    }

    const auto result = db::send_friend_request(database, *login.username, friend_name);
    switch (result.status) {
    case db::FriendRequestStatus::Sent:
        screen << "Friend request sent.\n";
        break;
    case db::FriendRequestStatus::ToSelf:
        screen << "You can't send a friend request to yourself.\n";
        break;
    case db::FriendRequestStatus::UnknownUser:
        screen << "No user named " << friend_name << ".\n";
        break;
    case db::FriendRequestStatus::AlreadySent:
        screen << "You already sent " << friend_name << " a friend request. It's still pending.\n";
        break;
    case db::FriendRequestStatus::AlreadyReceived:
        screen << friend_name << " already sent you a friend request. Accept it with option 5.\n";
        break;
    case db::FriendRequestStatus::AlreadyFriends:
        screen << "You and " << friend_name << " are already friends.\n";
        break;
    case db::FriendRequestStatus::RejectedCooldown:
    case db::FriendRequestStatus::RemovedCooldown: {
        const int minutes = (result.wait_seconds + 59) / 60;  // round up
        screen << friend_name
               << (result.status == db::FriendRequestStatus::RejectedCooldown
                       ? " rejected your last request."
                       : " removed you as a friend.")
               << " You can send another in " << minutes << (minutes == 1 ? " minute" : " minutes") << ".\n";
        break;
    }
    }
}

void respond_request(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string sender = input::trim(prompt_line("Respond to requester username: ", input, screen));
    const bool said_yes = input::parse_yes(prompt_line("Accept? (y/n): ", input, screen));

    const bool worked = db::respond_friend_request(database, *login.username, sender, said_yes);
    screen << (worked ? (said_yes ? "Request accepted.\n" : "Request rejected.\n")
               : "No matching pending request found.\n");
}

void remove_friend(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string friend_name = input::trim(prompt_line("Remove friend username: ", input, screen));
    const bool worked = db::remove_friendship(database, *login.username, friend_name);
    screen << (worked ? "Friend removed.\n" : "No accepted friendship found.\n");
}

void show_friends(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto entries = db::list_friends(database, *login.username);
    if (entries.empty()) {
        screen << "No friends yet.\n";
        return;
    }

    screen << "Friends:\n";
    for (const auto& entry : entries) {
        screen << "- " << entry.other_user << " (" << entry.updated_at << ")\n";
    }
}

void show_incoming(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto entries = db::list_incoming_requests(database, *login.username);
    if (entries.empty()) {
        screen << "No incoming requests.\n";
        return;
    }

    screen << "Incoming requests:\n";
    for (const auto& entry : entries) {
        screen << "- from " << entry.other_user << " at " << entry.updated_at << "\n";
    }
}

void show_outgoing(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto entries = db::list_outgoing_requests(database, *login.username);
    if (entries.empty()) {
        screen << "No outgoing requests.\n";
        return;
    }

    screen << "Outgoing requests (not yet answered):\n";
    for (const auto& entry : entries) {
        screen << "- to " << entry.other_user << " at " << entry.updated_at << "\n";
    }
}

}
