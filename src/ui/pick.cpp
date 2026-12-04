#include "ui/ui.hpp"

#include <algorithm>
#include <cctype>

#include "db/db.hpp"
#include "ui/input.hpp"
#include "ui/style.hpp"

namespace stocknet::ui {

namespace {

struct Choice {
    int id;
    std::string label;                 // shown, and accepted as a name
    std::vector<std::string> aliases;  // other names that pick it
    std::string detail;
};

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// The ID prompt used outside an interactive terminal, unchanged from before.
std::optional<int> read_id(const std::string& prompt, const char* invalid, std::istream& input, std::ostream& screen) {
    const auto number = input::parse_int(input::trim(prompt_line(prompt, input, screen)));
    if (!number) screen << invalid << '\n';
    return number;
}

std::optional<int> choose(const std::vector<Choice>& choices, const std::string& prompt, const std::string& noun,
                          bool show_choices, std::istream& input, std::ostream& screen) {
    if (show_choices) {
        std::size_t id_width = 0, label_width = 0;
        for (const auto& choice : choices) {
            id_width = std::max(id_width, std::to_string(choice.id).size() + 1);
            label_width = std::max(label_width, style::width_of(choice.label));
        }
        for (const auto& choice : choices) {
            screen << "  " << style::paint("1;36", style::pad("#" + std::to_string(choice.id), id_width, true))
                   << "  " << style::pad(choice.label, label_width, false) << "  " << choice.detail << '\n';
        }
    }

    std::string base = prompt;
    while (!base.empty() && (base.back() == ' ' || base.back() == ':')) base.pop_back();
    const std::string ask = base + style::dim(" (# or name, Enter = cancel)") + ": ";

    while (true) {
        const std::string answer = input::trim(prompt_line(ask, input, screen));
        if (!input) return std::nullopt;
        if (answer.empty()) {
            style::info(screen, "Cancelled.");
            return std::nullopt;
        }
        const std::string digits = answer.front() == '#' ? answer.substr(1) : answer;
        if (const auto number = input::parse_int(digits)) {
            for (const auto& choice : choices) {
                if (choice.id == *number) return choice.id;
            }
        }
        const std::string wanted = lowercase(answer);
        for (const auto& choice : choices) {
            if (lowercase(choice.label) == wanted) return choice.id;
            for (const auto& alias : choice.aliases) {
                if (lowercase(alias) == wanted) return choice.id;
            }
        }
        style::fail(screen, "That isn't one of the " + noun + " above. Type its # or its name.");
    }
}

std::string visibility_badge(const std::string& visibility) {
    if (visibility == "public") return style::green("public");
    if (visibility == "shared") return style::cyan("shared");
    return style::dim("private");
}

} // namespace

std::optional<int> pick_portfolio(pqxx::connection& database, const Session& login, const std::string& prompt,
                                  std::istream& input, std::ostream& screen, bool show_choices) {
    if (!style::interactive()) return read_id(prompt, "Invalid portfolio ID.", input, screen);

    std::vector<Choice> choices;
    for (const auto& row : db::list_portfolios(database, *login.username)) {
        choices.push_back({row.portfolio_id, row.name, {},
                           style::dim("cash ") + style::money(row.cash) + style::dim("  ·  total ") +
                               style::money(row.total_value)});
    }
    if (choices.empty()) {
        style::fail(screen, "You have no portfolios yet. Create one with option 14.");
        return std::nullopt;
    }
    return choose(choices, prompt, "portfolios", show_choices, input, screen);
}

std::optional<int> pick_list(pqxx::connection& database, const Session& login, const std::string& prompt,
                             ListScope scope, std::istream& input, std::ostream& screen) {
    if (!style::interactive()) return read_id(prompt, "Invalid list ID.", input, screen);

    std::vector<Choice> choices;
    for (const auto& row : db::list_accessible_lists(database, *login.username)) {
        const bool mine = row.creator_username == *login.username;
        if (scope == ListScope::Owned && !mine) continue;
        const std::string full = row.creator_username + "/" + row.name;
        choices.push_back({row.list_id, mine ? row.name : full, {full, row.name},
                           style::pad(visibility_badge(row.visibility), 7, false) + (mine ? style::dim("  (yours)") : "")});
    }
    if (choices.empty()) {
        style::fail(screen, scope == ListScope::Owned ? "You have no stock lists yet. Create one with option 9."
                                                      : "No stock lists are visible to you yet.");
        return std::nullopt;
    }
    return choose(choices, prompt, "lists", true, input, screen);
}

} // namespace stocknet::ui
