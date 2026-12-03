#pragma once

#include <pqxx/pqxx>

#include <optional>
#include <string>
#include <vector>

namespace stocknet::db {

// Opens a connection using an empty connection string, so libpq picks up
// PGDATABASE, PGUSER, PGHOST, PGPORT, etc. from the environment.
pqxx::connection connect();

struct FriendRow {
	std::string other_user;
	std::string status;
	std::string updated_at;
};

struct ListRow {
	int list_id;
	std::string creator_username;
	std::string name;
	bool is_public;
	bool is_shared_with_me;
};

struct ReviewRow {
	int list_id;
	std::string username;
	std::string review_text;
	std::string created_at;
	std::string updated_at;
};

// Auth tables
bool create_user(pqxx::connection& conn,
				 const std::string& username,
				 const std::string& plain_password);

bool authenticate_user(pqxx::connection& conn,
					   const std::string& username,
					   const std::string& plain_password);

bool user_exists(pqxx::connection& conn, const std::string& username);

// Friends tables
bool send_friend_request(pqxx::connection& conn,
						 const std::string& requester,
						 const std::string& requestee);

bool respond_friend_request(pqxx::connection& conn,
							const std::string& requestee,
							const std::string& requester,
							bool accept);

bool remove_friendship(pqxx::connection& conn,
					   const std::string& user_a,
					   const std::string& user_b);

std::vector<FriendRow> list_friends(pqxx::connection& conn,
									const std::string& username);

std::vector<FriendRow> list_incoming_requests(pqxx::connection& conn,
											  const std::string& username);

// Lists and sharing tables
std::optional<int> create_stock_list(pqxx::connection& conn,
									 const std::string& creator_username,
									 const std::string& name,
									 bool is_public);

bool set_list_visibility(pqxx::connection& conn,
						 int list_id,
						 const std::string& owner_username,
						 bool is_public);

bool share_list_with_user(pqxx::connection& conn,
						  int list_id,
						  const std::string& owner_username,
						  const std::string& sharee_username);

bool unshare_list_with_user(pqxx::connection& conn,
							int list_id,
							const std::string& owner_username,
							const std::string& sharee_username);

std::vector<ListRow> list_accessible_lists(pqxx::connection& conn,
										   const std::string& username);

bool can_user_access_list(pqxx::connection& conn,
						  int list_id,
						  const std::string& username);

bool can_user_review_list(pqxx::connection& conn,
						  int list_id,
						  const std::string& username);

std::vector<ReviewRow> list_reviews_for_list(pqxx::connection& conn, int list_id);

} // namespace stocknet::db
