#include "market_data.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

using namespace std;

namespace {

constexpr auto csv_header = "observed_at_utc,market_slug,question,version,outcome,asset_id,"
                            "best_bid,bid_size,best_ask,ask_size,book_hash\n";

struct Options {
    string slug;
    string csv_path;
    bool help = false;
};

Options parse_options(int argc, char *argv[]) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const string argument = argv[i];
        if (argument == "--help" || argument == "-h") {
            options.help = true;
        } else if (argument == "--csv" && i + 1 < argc) {
            options.csv_path = argv[++i];
            if (options.csv_path.empty()) {
                throw runtime_error("CSV path cannot be empty");
            }
        } else if (!argument.empty() && argument[0] != '-' && options.slug.empty()) {
            options.slug = argument;
        } else {
            throw runtime_error("Usage: polybot [market-slug] [--csv FILE]");
        }
    }
    if (!options.slug.empty() && options.slug.find_first_not_of(
                                     "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") !=
                                     string::npos) {
        throw runtime_error("Market slug must contain only letters, digits, and hyphens");
    }
    return options;
}

// libcurl calls this function for each chunk of the HTTP response.
size_t append_response(char *data, size_t size, size_t count, void *user_data) {
    const auto bytes = size * count;
    auto *body = static_cast<string *>(user_data);
    body->append(data, bytes);
    return bytes;
}

string get_url(const string &url) {
    unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        throw runtime_error("Could not initialize libcurl");
    }

    string body;
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, append_response);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, "polybot-learning/0.2");

    const CURLcode result = curl_easy_perform(curl.get());
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if (result != CURLE_OK) {
        throw runtime_error(string("HTTP request failed: ") + curl_easy_strerror(result));
    }
    if (status != 200) {
        throw runtime_error("Polymarket returned HTTP " + to_string(status));
    }
    return body;
}

string utc_now() {
    const auto now = chrono::system_clock::to_time_t(chrono::system_clock::now());
    tm utc{};
    if (gmtime_r(&now, &utc) == nullptr) {
        throw runtime_error("Could not format UTC timestamp");
    }
    char timestamp[21];
    if (strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%SZ", &utc) == 0) {
        throw runtime_error("Could not format UTC timestamp");
    }
    return timestamp;
}

void append_csv(const string &path, const Market &market, const array<Quote, 2> &quotes) {
    ifstream existing(path, ios::binary | ios::ate);
    const bool needs_header = !existing || existing.tellg() == 0;
    ofstream output(path, ios::app);
    if (!output) {
        throw runtime_error("Could not open CSV file: " + path);
    }
    if (needs_header) {
        output << csv_header;
    }
    output << csv_snapshot(market, quotes, utc_now());
    output.flush();
    if (!output) {
        throw runtime_error("Could not write CSV file: " + path);
    }
}

void print_quote(const Outcome &outcome, const Quote &quote) {
    cout << "\nOrder book for " << outcome.label << ":\n";
    cout << "Best bid: " << (quote.best_bid ? quote.best_bid->price : "none");
    if (quote.best_bid) {
        cout << " (size " << quote.best_bid->size << ')';
    }
    cout << '\n';
    cout << "Best ask: " << (quote.best_ask ? quote.best_ask->price : "none");
    if (quote.best_ask) {
        cout << " (size " << quote.best_ask->size << ')';
    }
    cout << '\n';
}

} // namespace

int main(int argc, char *argv[]) {
    try {
        const auto options = parse_options(argc, argv);
        if (options.help) {
            cout << "Usage: polybot [market-slug] [--csv FILE]\n"
                    "Reads public market details and quotes; --csv appends one snapshot.\n";
            return 0;
        }

        string chosen_slug = options.slug;
        if (chosen_slug.empty()) {
            const auto response = nlohmann::json::parse(get_url(
                "https://gamma-api.polymarket.com/markets/keyset?closed=false&limit=5"));
            for (const auto &market : response.at("markets")) {
                const auto slug = market.at("slug").get<string>();
                if (chosen_slug.empty()) {
                    chosen_slug = slug;
                }
                cout << market.at("question").get<string>() << " " << slug
                     << " (market ID: " << market.at("id").get<string>() << ")\n";
            }
        }
        if (chosen_slug.empty()) {
            throw runtime_error("No open markets were returned");
        }

        const auto details = nlohmann::json::parse(
            get_url("https://gamma-api.polymarket.com/markets/slug/" + chosen_slug));
        const auto market = parse_market(details);
        cout << "\nSelected market: " << market.question << '\n';
        cout << "Version: " << market.version << '\n';
        for (const auto &outcome : market.outcomes) {
            cout << outcome.label << " asset ID: " << outcome.asset_id << '\n';
        }

        if (!market.order_book_enabled) {
            if (!options.csv_path.empty()) {
                throw runtime_error("Order book is not enabled; no CSV snapshot was recorded");
            }
            cout << "Order book is not enabled for this market.\n";
            return 0;
        }

        array<Quote, 2> quotes;
        for (size_t i = 0; i < market.outcomes.size(); ++i) {
            const auto &outcome = market.outcomes[i];
            const auto book = nlohmann::json::parse(
                get_url("https://clob.polymarket.com/book?token_id=" + outcome.asset_id));
            quotes[i] = parse_quote(book, outcome.asset_id);
            print_quote(outcome, quotes[i]);
        }
        if (!options.csv_path.empty()) {
            append_csv(options.csv_path, market, quotes);
            cout << "Appended two quote rows to " << options.csv_path << '\n';
        }
    } catch (const exception &error) {
        cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
