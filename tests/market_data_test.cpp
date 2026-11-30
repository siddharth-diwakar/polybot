#include "market_data.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>

using nlohmann::json;
using namespace std;

namespace {

void check(bool condition, const string &message) {
    if (!condition) {
        throw runtime_error(message);
    }
}

template <typename Function> void expect_error(Function function, const string &message) {
    try {
        function();
    } catch (const exception &) {
        return;
    }
    throw runtime_error(message);
}

json market_details(const string &version) {
    return {{"slug", "test-market"},
            {"question", "A \"quoted\" question?"},
            {"version", version},
            {"enableOrderBook", true},
            {"outcomes", json::array({"Yes", "No"}).dump()},
            {"clobTokenIds", json::array({"v1-yes", "v1-no"}).dump()},
            {"positionIds", json::array({"v2-yes", "v2-no"})}};
}

} // namespace

int main() {
    try {
        const auto v1 = parse_market(market_details("v1"));
        const auto v2 = parse_market(market_details("v2"));
        check(v1.order_book_enabled && v1.outcomes[0].asset_id == "v1-yes" &&
                  v1.outcomes[1].asset_id == "v1-no",
              "V1 token IDs were not mapped to outcome labels");
        check(v2.outcomes[0].asset_id == "v2-yes" && v2.outcomes[1].asset_id == "v2-no",
              "V2 position IDs were not mapped to outcome labels");
        auto unavailable_book = market_details("v2");
        unavailable_book["enableOrderBook"] = nullptr;
        check(!parse_market(unavailable_book).order_book_enabled,
              "Null order-book status must be treated as disabled");
        expect_error([&] { parse_market(market_details("v3")); },
                     "Unknown market versions must fail");

        auto missing_ids = market_details("v2");
        missing_ids["positionIds"] = nullptr;
        expect_error([&] { parse_market(missing_ids); }, "Missing asset IDs must fail");

        const json book = {{"asset_id", "v1-yes"},
                           {"hash", "book-1"},
                           {"bids", json::array({{{"price", "0.1"}, {"size", "10"}},
                                                 {{"price", "0.2"}, {"size", "5"}}})},
                           {"asks", json::array({{{"price", "0.9"}, {"size", "3"}},
                                                 {{"price", "0.8"}, {"size", "7"}}})}};
        const auto quote = parse_quote(book, "v1-yes");
        check(quote.best_bid && quote.best_bid->price == "0.2" && quote.best_bid->size == "5" &&
                  quote.best_ask && quote.best_ask->price == "0.8" &&
                  quote.best_ask->size == "7",
              "Best bid and ask must use the last price levels");
        expect_error([&] { parse_quote(book, "v1-no"); },
                     "A book for a different outcome must fail");

        auto empty_book = book;
        empty_book["bids"] = json::array();
        empty_book["asks"] = json::array();
        const auto empty_quote = parse_quote(empty_book, "v1-yes");
        check(!empty_quote.best_bid && !empty_quote.best_ask,
              "Empty books must have no best quote");

        const array<Quote, 2> quotes{quote, empty_quote};
        const auto csv = csv_snapshot(v1, quotes, "2026-11-30T12:00:00Z");
        check(csv ==
                  "\"2026-11-30T12:00:00Z\",\"test-market\",\"A \"\"quoted\"\" question?\",\"v1\",\"Yes\",\"v1-yes\",\"0.2\",\"5\",\"0.8\",\"7\",\"book-1\"\n"
                  "\"2026-11-30T12:00:00Z\",\"test-market\",\"A \"\"quoted\"\" question?\",\"v1\",\"No\",\"v1-no\",\"\",\"\",\"\",\"\",\"book-1\"\n",
              "CSV snapshot must escape text and preserve absent quotes");
    } catch (const exception &error) {
        cerr << "Test failed: " << error.what() << '\n';
        return 1;
    }
    cout << "Market data tests passed\n";
}
