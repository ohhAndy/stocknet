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
    std::string visibility;  // "private", "shared" or "public"
};

struct ReviewRow {
    int list_id;
    std::string username;
    std::string review_text;
    std::string created_at;
    std::string updated_at;
};

// For Auth (db/auth.cpp)
bool create_user(pqxx::connection& conn,
                 const std::string& username,
                 const std::string& plain_password);

bool authenticate_user(pqxx::connection& conn,
                       const std::string& username,
                       const std::string& plain_password);

// For Friends (db/friends.cpp)
enum class FriendRequestStatus {
    Sent,
    ToSelf,
    UnknownUser,
    AlreadySent,       // requester's earlier request is still pending
    AlreadyReceived,   // the other user already sent one; respond to it instead
    AlreadyFriends,
    RejectedCooldown,  // requester was rejected less than 5 minutes ago
    RemovedCooldown,   // requester was unfriended less than 5 minutes ago
};

struct FriendRequestResult {
    FriendRequestStatus status;
    int wait_seconds = 0;  // set for the cooldowns: time left before a resend
};

FriendRequestResult send_friend_request(pqxx::connection& conn,
                                        const std::string& requester,
                                        const std::string& requestee);

bool respond_friend_request(pqxx::connection& conn,
                            const std::string& requestee,
                            const std::string& requester,
                            bool accept);

// remover unfriends removed_user; removed_user then waits 5 minutes before
// sending remover a new request.
bool remove_friendship(pqxx::connection& conn,
                       const std::string& remover,
                       const std::string& removed_user);

std::vector<FriendRow> list_friends(pqxx::connection& conn,
                                    const std::string& username);

std::vector<FriendRow> list_incoming_requests(pqxx::connection& conn,
                                              const std::string& username);

std::vector<FriendRow> list_outgoing_requests(pqxx::connection& conn,
                                              const std::string& username);

// For Lists and sharing (db/lists.cpp)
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

// List contents. Only the creator may change or delete a list; anyone who can
// access it may view it.
enum class ListEditStatus {
    Ok,
    NotFound,
    UnknownSymbol,
    InvalidAmount,
    NotInList,
    InsufficientShares,
};

struct ListItemRow {
    std::string symbol;
    int shares;
    std::string last_close;
    std::string last_date;
    std::string market_value;
};

ListEditStatus add_list_item(pqxx::connection& conn,
                             const std::string& owner_username,
                             int list_id,
                             const std::string& symbol,
                             int shares);

// shares = nullopt removes the whole position.
ListEditStatus remove_list_item(pqxx::connection& conn,
                                const std::string& owner_username,
                                int list_id,
                                const std::string& symbol,
                                std::optional<int> shares);

// nullopt when the list does not exist or the viewer cannot access it.
std::optional<std::vector<ListItemRow>> list_items(pqxx::connection& conn,
                                                   const std::string& viewer_username,
                                                   int list_id);

// Also deletes the list's items, shares and reviews (ON DELETE CASCADE).
bool delete_stock_list(pqxx::connection& conn,
                       const std::string& owner_username,
                       int list_id);

// For Portfolios (db/portfolio.cpp)
enum class TxStatus {
    Ok,
    NotFound,
    InvalidAmount,
    InsufficientCash,
    InsufficientShares,
    UnknownSymbol,
    NoPrice,
    SamePortfolio,
};

struct PortfolioRow {
    int portfolio_id;
    std::string name;
    std::string cash;
    std::string stock_value;
    std::string total_value;
};

struct HoldingRow {
    std::string symbol;
    int shares;
    std::string last_close;
    std::string last_date;
    std::string market_value;
};

struct TransactionRow {
    long long transaction_id;
    std::string created_at;
    std::string action;
    std::string symbol;
    int quantity;
    std::string price;
    std::string cash_delta;
    std::optional<int> other_portfolio_id;
};

struct TradeResult {
    TxStatus status;
    std::string price;
    std::string total;
    std::string price_date;
};

std::optional<int> create_portfolio(pqxx::connection& conn,
                                    const std::string& owner_username,
                                    const std::string& name);

std::vector<PortfolioRow> list_portfolios(pqxx::connection& conn,
                                          const std::string& owner_username);

std::optional<std::vector<HoldingRow>> get_holdings(pqxx::connection& conn,
                                                    const std::string& owner_username,
                                                    int portfolio_id);

TxStatus deposit_cash(pqxx::connection& conn,
                      const std::string& owner_username,
                      int portfolio_id,
                      const std::string& amount);

TxStatus withdraw_cash(pqxx::connection& conn,
                       const std::string& owner_username,
                       int portfolio_id,
                       const std::string& amount);

TxStatus transfer_cash(pqxx::connection& conn,
                       const std::string& owner_username,
                       int from_portfolio_id,
                       int to_portfolio_id,
                       const std::string& amount);

TradeResult buy_stock(pqxx::connection& conn,
                      const std::string& owner_username,
                      int portfolio_id,
                      const std::string& symbol,
                      int quantity);

TradeResult sell_stock(pqxx::connection& conn,
                       const std::string& owner_username,
                       int portfolio_id,
                       const std::string& symbol,
                       int quantity);

std::optional<std::vector<TransactionRow>> list_transactions(pqxx::connection& conn,
                                                             const std::string& owner_username,
                                                             int portfolio_id,
                                                             int limit);
// For Market data (db/stocks.cpp)
enum class PriceWriteStatus {
    Inserted,
    Updated,
    HistoricalReadOnly,
    Invalid,
};

struct PricePoint {
    std::string trade_date;
    std::string open;
    std::string high;
    std::string low;
    std::string close;
    std::string volume;
};

PriceWriteStatus record_daily_price(pqxx::connection& conn,
                                    const std::string& symbol,
                                    const std::string& trade_date,
                                    const std::string& open,
                                    const std::string& high,
                                    const std::string& low,
                                    const std::string& close,
                                    const std::string& volume);

std::vector<PricePoint> price_history(pqxx::connection& conn,
                                      const std::string& symbol,
                                      const std::string& period);

struct Prediction {
    std::string trade_date;
    std::string predicted_close;
};

std::vector<Prediction> predict_prices(pqxx::connection& conn,
                                       const std::string& symbol,
                                       int days_ahead);
// For Stats (db/stocks.cpp)
struct DateRange {
    std::string start;
    std::string end;
};

std::optional<DateRange> resolve_date_range(pqxx::connection& conn,
                                            const std::string& start_text,
                                            const std::string& end_text);

struct StockStatRow {
    std::string symbol;
    int shares;
    std::optional<double> cov;
    std::optional<double> beta;
    bool from_cache;
};

struct PairStatRow {
    std::string symbol_a;
    std::string symbol_b;
    std::optional<double> covariance;
    std::optional<double> correlation;
    bool from_cache;
};

struct StatsReport {
    DateRange range;
    std::vector<StockStatRow> stocks;
    std::vector<PairStatRow> pairs;
};

std::optional<StatsReport> portfolio_stats(pqxx::connection& conn,
                                           const std::string& owner_username,
                                           int portfolio_id,
                                           const DateRange& range);

std::optional<StatsReport> list_stats(pqxx::connection& conn,
                                      const std::string& viewer_username,
                                      int list_id,
                                      const DateRange& range);
// For Reviews (db/reviews.cpp)
enum class ReviewStatus {
    Created,
    Updated,
    NoAccess,
    OwnList,
    Invalid,
};

ReviewStatus write_review(pqxx::connection& conn,
                          int list_id,
                          const std::string& username,
                          const std::string& review_text);

bool delete_review(pqxx::connection& conn,
                   int list_id,
                   const std::string& actor_username,
                   const std::string& reviewer_username);

std::optional<std::vector<ReviewRow>> list_visible_reviews(pqxx::connection& conn,
                                                           int list_id,
                                                           const std::string& viewer_username);

} // namespace stocknet::db
