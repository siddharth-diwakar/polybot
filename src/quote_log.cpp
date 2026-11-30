#include "quote_log.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

using namespace std;

namespace {

constexpr auto csv_header = "observed_at_utc,market_slug,question,version,outcome,asset_id,"
                            "best_bid,bid_size,best_ask,ask_size,book_hash";

} // namespace

void append_csv(const string &path, const Market &market, const array<Quote, 2> &quotes,
                const string &observed_at_utc) {
    const auto rows = csv_snapshot(market, quotes, observed_at_utc);
    error_code filesystem_error;
    const bool exists = filesystem::exists(path, filesystem_error);
    if (filesystem_error) {
        throw runtime_error("Could not inspect CSV file: " + path);
    }

    bool needs_header = true;
    if (exists) {
        ifstream input(path, ios::binary);
        if (!input) {
            throw runtime_error("Could not read CSV file: " + path);
        }
        string header;
        if (getline(input, header)) {
            if (header != csv_header || input.eof()) {
                throw runtime_error("CSV file has a different or incomplete header: " + path);
            }
            needs_header = false;
        } else if (!input.eof()) {
            throw runtime_error("Could not read CSV file: " + path);
        }
    }

    ofstream output(path, ios::app | ios::binary);
    if (!output) {
        throw runtime_error("Could not open CSV file: " + path);
    }
    if (needs_header) {
        output << csv_header << '\n';
    }
    output << rows;
    output.flush();
    if (!output) {
        throw runtime_error("Could not write CSV file: " + path);
    }
}
