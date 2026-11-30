#include "market_data.hpp"
#include "quote_log.hpp"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <array>
#include <charconv>
#include <chrono>
#include <ctime>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

using namespace std;

namespace {

struct Options {
    string slug;
    string csv_path;
    size_t samples = 1;
    size_t interval_seconds = 0;
    bool help = false;
};

size_t parse_number(const string &text, const string &option, size_t maximum) {
    size_t number = 0;
    const auto [end, error] = from_chars(text.data(), text.data() + text.size(), number);
    if (error != errc{} || end != text.data() + text.size() || number == 0 || number > maximum) {
        throw runtime_error(option + " must be a whole number from 1 to " + to_string(maximum));
    }
    return number;
}

Options parse_options(int argc, char *argv[]) {
    Options options;
    bool saw_samples = false;
    bool saw_interval = false;
    for (int i = 1; i < argc; ++i) {
        const string argument = argv[i];
        if (argument == "--help" || argument == "-h") {
            options.help = true;
        } else if (argument == "--csv" && i + 1 < argc && options.csv_path.empty() &&
                   argv[i + 1][0] != '-') {
            options.csv_path = argv[++i];
            if (options.csv_path.empty()) {
                throw runtime_error("CSV path cannot be empty");
            }
        } else if (argument == "--samples" && i + 1 < argc && !saw_samples) {
            options.samples = parse_number(argv[++i], "--samples", 10000);
            saw_samples = true;
        } else if (argument == "--interval" && i + 1 < argc && !saw_interval) {
            options.interval_seconds = parse_number(argv[++i], "--interval", 86400);
            saw_interval = true;
        } else if (!argument.empty() && argument[0] != '-' && options.slug.empty()) {
            options.slug = argument;
        } else {
            throw runtime_error("Usage: polybot [market-slug] [--csv FILE] "
                                "[--samples N --interval SECONDS]");
        }
    }
    if (!options.slug.empty() && options.slug.find_first_not_of(
                                     "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") !=
                                     string::npos) {
        throw runtime_error("Market slug must contain only letters, digits, and hyphens");
    }
    if (options.samples > 1 &&
        (options.slug.empty() || options.csv_path.empty() || options.interval_seconds == 0)) {
        throw runtime_error("Repeated sampling requires a market slug, --csv, and --interval");
    }
    if (saw_interval && options.samples == 1) {
        throw runtime_error("--interval requires --samples greater than 1");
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

string request_url(const string &url, const string *post_body = nullptr) {
    unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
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
    if (post_body != nullptr) {
        headers.reset(curl_slist_append(nullptr, "Content-Type: application/json"));
        if (!headers) {
            throw runtime_error("Could not create HTTP headers");
        }
        curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, post_body->c_str());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(post_body->size()));
    }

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
        if (argc > 1 && string(argv[1]) == "summarize") {
            if (argc != 3) {
                throw runtime_error("Usage: polybot summarize FILE");
            }
            const auto summaries = summarize_csv(argv[2]);
            if (summaries.empty()) {
                cout << "No quote rows found.\n";
            }
            for (const auto &summary : summaries) {
                cout << summary.market_slug << " / " << summary.outcome << " (asset ID: "
                     << summary.asset_id << ")\n"
                     << "  Samples: " << summary.samples << ", book changes: "
                     << summary.book_changes << '\n'
                     << "  First observed: " << summary.first_observed_at_utc << '\n'
                     << "  Last observed:  " << summary.last_observed_at_utc << '\n'
                     << "  Last book time (epoch ms): "
                     << (summary.last_book_timestamp_ms.empty()
                             ? "unavailable"
                             : summary.last_book_timestamp_ms)
                     << '\n'
                     << "  Last best bid: "
                     << (summary.last_best_bid.empty() ? "none" : summary.last_best_bid) << '\n'
                     << "  Last best ask: "
                     << (summary.last_best_ask.empty() ? "none" : summary.last_best_ask) << '\n'
                     << "  Last spread: "
                     << (summary.last_spread.empty() ? "none" : summary.last_spread) << '\n'
                     << "  Spread range: ";
                if (summary.spread_samples == 0) {
                    cout << "none\n";
                } else {
                    cout << summary.min_spread << " to " << summary.max_spread << '\n';
                }
                cout << "  Spread samples: " << summary.spread_samples
                     << ", missing sides: " << summary.missing_side_samples
                     << ", crossed books: " << summary.crossed_samples << '\n';
            }
            return 0;
        }
        const auto options = parse_options(argc, argv);
        if (options.help) {
            cout << "Usage: polybot [market-slug] [--csv FILE] "
                    "[--samples N --interval SECONDS]\n"
                    "       polybot summarize FILE\n"
                    "Reads public quotes. Repeated samples require a slug and CSV file.\n";
            return 0;
        }

        string chosen_slug = options.slug;
        if (chosen_slug.empty()) {
            const auto response = nlohmann::json::parse(request_url(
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
            request_url("https://gamma-api.polymarket.com/markets/slug/" + chosen_slug));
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

        nlohmann::json book_request = nlohmann::json::array();
        for (const auto &outcome : market.outcomes) {
            book_request.push_back({{"token_id", outcome.asset_id}});
        }
        const string book_request_body = book_request.dump();
        for (size_t sample = 0; sample < options.samples; ++sample) {
            if (sample != 0) {
                this_thread::sleep_for(chrono::seconds(options.interval_seconds));
            }
            const auto books = nlohmann::json::parse(
                request_url("https://clob.polymarket.com/books", &book_request_body));
            const auto quotes = parse_books(books, market.outcomes);
            if (options.samples > 1) {
                cout << "\nSample " << sample + 1 << '/' << options.samples << '\n';
            }
            for (size_t i = 0; i < market.outcomes.size(); ++i) {
                print_quote(market.outcomes[i], quotes[i]);
            }
            if (!options.csv_path.empty()) {
                append_csv(options.csv_path, market, quotes, utc_now());
                cout << "Appended two quote rows to " << options.csv_path << '\n';
            }
        }
    } catch (const exception &error) {
        cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
