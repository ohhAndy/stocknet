#include <exception>
#include <iostream>
#include <string>

#include "db.hpp"

namespace {

void print_menu() {
    std::cout << "\n=== stocknet ===\n"
              << "0) Quit\n"
              << "> " << std::flush;
}

} // namespace

int main() {
    try {
        auto conn = stocknet::db::connect();

        const int v = conn.server_version();
        std::cout << "Connected to database \"" << conn.dbname() << "\" as \""
                  << conn.username() << "\"\n"
                  << "PostgreSQL server version " << v / 10000 << '.' << v % 10000
                  << " (" << v << ")\n";

        std::string line;
        while (true) {
            print_menu();
            if (!std::getline(std::cin, line)) break;  // EOF
            if (line == "0" || line == "q") break;
            std::cout << "Unknown option: " << line << '\n';
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
