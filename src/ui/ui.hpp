#pragma once

#include <istream>
#include <optional>
#include <ostream>
#include <string>

#include <pqxx/pqxx>

namespace stocknet::ui {

struct Session {
    std::optional<std::string> username;

    bool logged_in() const {
        return username.has_value();
    }
};

bool require_login(const Session& session, std::ostream& out);
std::string prompt_line(const std::string& prompt, std::istream& in, std::ostream& out);

// Ask for a portfolio or list ID. In an interactive terminal these first show
// the choices and also accept a name; otherwise they read a bare ID as before.
std::optional<int> pick_portfolio(pqxx::connection& conn, const Session& session, const std::string& prompt,
                                  std::istream& in, std::ostream& out, bool show_choices = true);

enum class ListScope { Owned, Accessible };
std::optional<int> pick_list(pqxx::connection& conn, const Session& session, const std::string& prompt,
                             ListScope scope, std::istream& in, std::ostream& out);

namespace auth {
void register_user(pqxx::connection& conn, Session& session, std::istream& in, std::ostream& out);
void login_user(pqxx::connection& conn, Session& session, std::istream& in, std::ostream& out);
void logout_user(Session& session, std::ostream& out);
}

namespace friends {
void send_request(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void respond_request(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void remove_friend(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_friends(pqxx::connection& conn, const Session& session, std::ostream& out);
void show_incoming(pqxx::connection& conn, const Session& session, std::ostream& out);
void show_outgoing(pqxx::connection& conn, const Session& session, std::ostream& out);
}

namespace lists {
void create_list(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void set_visibility(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void share_list(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void unshare_list(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_accessible_lists(pqxx::connection& conn, const Session& session, std::ostream& out);
void add_stock(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void remove_stock(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_list(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void delete_list(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
}

namespace portfolio {
void create_portfolio(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_portfolios(pqxx::connection& conn, const Session& session, std::ostream& out);
void show_holdings(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void deposit(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void withdraw(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void transfer(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void buy(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void sell(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_history(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
}

namespace stocks {
void record_price(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_history(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void predict(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void portfolio_stats(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void list_stats(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
}

namespace reviews {
void write_review(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void delete_review(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
void show_reviews(pqxx::connection& conn, const Session& session, std::istream& in, std::ostream& out);
}

}
