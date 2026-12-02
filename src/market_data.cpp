#include "market_data.hpp"
#include "price.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>

using nlohmann::json;
using namespace std;

namespace {

json string_array(const json &value, const string &field) {
    const auto array = value.is_string() ? json::parse(value.get<string>()) : value;
    if (!array.is_array() || array.size() != 2) {
        throw runtime_error("Expected two entries in " + field);
    }
    for (const auto &entry : array) {
        if (!entry.is_string() || entry.get<string>().empty()) {
            throw runtime_error("Expected nonempty strings in " + field);
        }
    }
    return array;
}

optional<PriceLevel> best_level(const json &levels, bool is_bid) {
    if (!levels.is_array()) {
        throw runtime_error("Expected an order-book price array");
    }
    optional<PriceLevel> best;
    optional<DecimalPrice> best_price;
    for (const auto &level : levels) {
        const auto price = level.at("price").get<string>();
        const auto size = level.at("size").get<string>();
        if (price.empty() || size.empty()) {
            throw runtime_error("Empty order-book price or size");
        }
        const auto parsed = parse_price(price);
        if (!best_price || (is_bid ? compare_prices(parsed, *best_price) >= 0
                                  : compare_prices(parsed, *best_price) <= 0)) {
            best = PriceLevel{price, size};
            best_price = parsed;
        }
    }
    return best;
}

string csv_field(const string &value) {
    string escaped = "\"";
    for (const char character : value) {
        if (character == '"') {
            escaped += '"';
        }
        escaped += character;
    }
    escaped += '"';
    return escaped;
}

string book_timestamp(const json &book) {
    if (!book.contains("timestamp") || book.at("timestamp").is_null()) {
        return "";
    }
    const auto &value = book.at("timestamp");
    string timestamp;
    if (value.is_string()) {
        timestamp = value.get<string>();
    } else if (value.is_number_unsigned()) {
        timestamp = to_string(value.get<uint64_t>());
    } else if (value.is_number_integer() && value.get<int64_t>() >= 0) {
        timestamp = to_string(value.get<int64_t>());
    } else {
        throw runtime_error("Invalid order-book timestamp");
    }
    if (timestamp.empty() ||
        !all_of(timestamp.begin(), timestamp.end(), [](unsigned char character) {
            return character >= '0' && character <= '9';
        })) {
        throw runtime_error("Invalid order-book timestamp");
    }
    return timestamp;
}

} // namespace

Market parse_market(const json &details) {
    const auto version = details.at("version").get<string>();
    string asset_field;
    if (version == "v1") {
        asset_field = "clobTokenIds";
    } else if (version == "v2") {
        asset_field = "positionIds";
    } else {
        throw runtime_error("Unsupported market version: " + version);
    }

    const auto labels = string_array(details.at("outcomes"), "outcomes");
    const auto asset_ids = string_array(details.at(asset_field), asset_field);
    bool order_book_enabled = false;
    if (details.contains("enableOrderBook") && !details.at("enableOrderBook").is_null()) {
        order_book_enabled = details.at("enableOrderBook").get<bool>();
    }
    return Market{details.at("slug").get<string>(),
                  details.at("question").get<string>(),
                  version,
                  order_book_enabled,
                  {{{labels[0].get<string>(), asset_ids[0].get<string>()},
                    {labels[1].get<string>(), asset_ids[1].get<string>()}}}};
}

Quote parse_quote(const json &book, const string &asset_id) {
    if (book.at("asset_id").get<string>() != asset_id) {
        throw runtime_error("Order book asset ID does not match the market");
    }
    return Quote{best_level(book.at("bids"), true), best_level(book.at("asks"), false),
                 book.at("hash").get<string>(), book_timestamp(book)};
}

array<Quote, 2> parse_books(const json &books, const array<Outcome, 2> &outcomes) {
    if (!books.is_array() || books.size() != outcomes.size()) {
        throw runtime_error("Expected one order book per outcome");
    }
    array<optional<Quote>, 2> matched;
    for (const auto &book : books) {
        const auto asset_id = book.at("asset_id").get<string>();
        bool found = false;
        for (size_t i = 0; i < outcomes.size(); ++i) {
            if (asset_id == outcomes[i].asset_id) {
                if (matched[i]) {
                    throw runtime_error("Duplicate order book for asset ID: " + asset_id);
                }
                matched[i] = parse_quote(book, asset_id);
                found = true;
                break;
            }
        }
        if (!found) {
            throw runtime_error("Unexpected order book asset ID: " + asset_id);
        }
    }
    if (!matched[0] || !matched[1]) {
        throw runtime_error("Missing order book for a market outcome");
    }
    return {*matched[0], *matched[1]};
}

string csv_snapshot(const Market &market, const array<Quote, 2> &quotes,
                    const string &observed_at_utc, bool include_book_timestamp) {
    string rows;
    for (size_t i = 0; i < market.outcomes.size(); ++i) {
        const auto &outcome = market.outcomes[i];
        const auto &quote = quotes[i];
        const array<string, 10> fields = {
            observed_at_utc,
            market.slug,
            market.question,
            market.version,
            outcome.label,
            outcome.asset_id,
            quote.best_bid ? quote.best_bid->price : "",
            quote.best_bid ? quote.best_bid->size : "",
            quote.best_ask ? quote.best_ask->price : "",
            quote.best_ask ? quote.best_ask->size : ""};
        for (size_t column = 0; column < fields.size(); ++column) {
            if (column != 0) {
                rows += ',';
            }
            rows += csv_field(fields[column]);
        }
        rows += ',' + csv_field(quote.book_hash);
        if (include_book_timestamp) {
            rows += ',' + csv_field(quote.book_timestamp_ms);
        }
        rows += '\n';
    }
    return rows;
}
