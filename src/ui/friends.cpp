#include "ui/ui.hpp"

#include <iostream>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

namespace stocknet::ui::friends {

void send_request(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const std::string friend_name = input::trim(prompt_line("Send request to username: ", input, screen));
    if (friend_name.empty()) {
        style::fail(screen, "Username is required.");
        return;
    }

    const auto result = db::send_friend_request(database, *login.username, friend_name);
    switch (result.status) {
    case db::FriendRequestStatus::Sent:
        style::ok(screen, "Friend request sent.");
        break;
    case db::FriendRequestStatus::ToSelf:
        style::fail(screen, "You can't send a friend request to yourself.");
        break;
    case db::FriendRequestStatus::UnknownUser:
        style::fail(screen, "No user named " + friend_name + ".");
        break;
    case db::FriendRequestStatus::AlreadySent:
        style::info(screen, "You already sent " + friend_name + " a friend request. It's still pending.");
        break;
    case db::FriendRequestStatus::AlreadyReceived:
        style::info(screen, friend_name + " already sent you a friend request. Accept it with option 5.");
        break;
    case db::FriendRequestStatus::AlreadyFriends:
        style::info(screen, "You and " + friend_name + " are already friends.");
        break;
    case db::FriendRequestStatus::RejectedCooldown:
    case db::FriendRequestStatus::RemovedCooldown: {
        const int minutes = (result.wait_seconds + 59) / 60;  // round up
        style::fail(screen, friend_name +
                                (result.status == db::FriendRequestStatus::RejectedCooldown
                                     ? " rejected your last request."
                                     : " removed you as a friend.") +
                                " You can send another in " + std::to_string(minutes) +
                                (minutes == 1 ? " minute" : " minutes") + ".");
        break;
    }
    }
}

void respond_request(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    if (style::interactive()) {
        const auto pending = db::list_incoming_requests(database, *login.username);
        if (pending.empty()) {
            style::info(screen, "No incoming requests.");
            return;
        }
        std::string names;
        for (const auto& entry : pending) names += (names.empty() ? "" : ", ") + style::bold(entry.other_user);
        style::info(screen, "Waiting for your answer: " + names);
    }
    const std::string sender = input::trim(prompt_line("Respond to requester username: ", input, screen));
    const bool said_yes = input::parse_yes(prompt_line("Accept? (y/n): ", input, screen));

    const bool worked = db::respond_friend_request(database, *login.username, sender, said_yes);
    if (!worked) {
        style::fail(screen, "No matching pending request found.");
    } else {
        style::ok(screen, said_yes ? "Request accepted." : "Request rejected.");
    }
}

void remove_friend(pqxx::connection& database, const Session& login, std::istream& input, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    if (style::interactive()) {
        const auto entries = db::list_friends(database, *login.username);
        if (entries.empty()) {
            style::info(screen, "No friends yet.");
            return;
        }
        std::string names;
        for (const auto& entry : entries) names += (names.empty() ? "" : ", ") + style::bold(entry.other_user);
        style::info(screen, "Your friends: " + names);
    }
    const std::string friend_name = input::trim(prompt_line("Remove friend username: ", input, screen));
    const bool worked = db::remove_friendship(database, *login.username, friend_name);
    worked ? style::ok(screen, "Friend removed.") : style::fail(screen, "No accepted friendship found.");
}

void show_friends(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto entries = db::list_friends(database, *login.username);
    if (entries.empty()) {
        style::info(screen, "No friends yet.");
        return;
    }

    screen << "Friends:\n";
    for (const auto& entry : entries) {
        screen << "- " << style::bold(entry.other_user) << " (" << entry.updated_at << ")\n";
    }
}

void show_incoming(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto entries = db::list_incoming_requests(database, *login.username);
    if (entries.empty()) {
        style::info(screen, "No incoming requests.");
        return;
    }

    screen << "Incoming requests:\n";
    for (const auto& entry : entries) {
        screen << "- from " << style::bold(entry.other_user) << " at " << entry.updated_at << "\n";
    }
}

void show_outgoing(pqxx::connection& database, const Session& login, std::ostream& screen) {
    if (!require_login(login, screen)) return;

    const auto entries = db::list_outgoing_requests(database, *login.username);
    if (entries.empty()) {
        style::info(screen, "No outgoing requests.");
        return;
    }

    screen << "Outgoing requests (not yet answered):\n";
    for (const auto& entry : entries) {
        screen << "- to " << style::bold(entry.other_user) << " at " << entry.updated_at << "\n";
    }
}

}
