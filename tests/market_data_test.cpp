#include "market_data.hpp"
#include "quote_log.hpp"
#include "utc_time.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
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
        const auto sample_time = chrono::sys_days{chrono::year{2026} / 12 / 2} +
                                 chrono::hours{15} + chrono::minutes{4} +
                                 chrono::seconds{5} + chrono::milliseconds{7};
        check(format_utc(sample_time) == "2026-12-02T15:04:05.007Z" &&
                  format_utc(sample_time + chrono::milliseconds{992}) ==
                      "2026-12-02T15:04:05.999Z" &&
                  format_utc(sample_time + chrono::milliseconds{993}) ==
                      "2026-12-02T15:04:06.000Z",
              "UTC observation times must retain milliseconds across second boundaries");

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
                           {"timestamp", "1782753357257"},
                           {"bids", json::array({{{"price", "0.1"}, {"size", "10"}},
                                                 {{"price", "0.2"}, {"size", "5"}}})},
                           {"asks", json::array({{{"price", "0.9"}, {"size", "3"}},
                                                 {{"price", "0.8"}, {"size", "7"}}})}};
        const auto quote = parse_quote(book, "v1-yes");
        check(quote.best_bid && quote.best_bid->price == "0.2" && quote.best_bid->size == "5" &&
                  quote.best_ask && quote.best_ask->price == "0.8" &&
                  quote.best_ask->size == "7" &&
                  quote.book_timestamp_ms == "1782753357257",
              "Best bid and ask must select the highest bid and lowest ask");
        auto unsorted_book = book;
        unsorted_book["bids"] = json::array({{{"price", "0.3"}, {"size", "1"}},
                                                {{"price", "0.3000000000000001"}, {"size", "2"}},
                                                {{"price", "0.2"}, {"size", "3"}}});
        unsorted_book["asks"] = json::array({{{"price", "0.8"}, {"size", "4"}},
                                                {{"price", "0.8000000000000001"}, {"size", "5"}},
                                                {{"price", "0.9"}, {"size", "6"}}});
        const auto unsorted_quote = parse_quote(unsorted_book, "v1-yes");
        check(unsorted_quote.best_bid &&
                  unsorted_quote.best_bid->price == "0.3000000000000001" &&
                  unsorted_quote.best_bid->size == "2" && unsorted_quote.best_ask &&
                  unsorted_quote.best_ask->price == "0.8" &&
                  unsorted_quote.best_ask->size == "4",
              "Best prices must be selected exactly, regardless of level order");
        unsorted_book["bids"][2]["price"] = "1.0001";
        expect_error([&] { parse_quote(unsorted_book, "v1-yes"); },
                     "Invalid order-book prices must fail during quote parsing");
        auto numeric_timestamp_book = book;
        numeric_timestamp_book["timestamp"] = 1782753357257ULL;
        check(parse_quote(numeric_timestamp_book, "v1-yes").book_timestamp_ms ==
                  "1782753357257",
              "Numeric book timestamps must be preserved as epoch milliseconds");
        numeric_timestamp_book["timestamp"] = nullptr;
        check(parse_quote(numeric_timestamp_book, "v1-yes").book_timestamp_ms.empty(),
              "Missing book timestamps must remain optional");
        numeric_timestamp_book["timestamp"] = "bad-time";
        expect_error([&] { parse_quote(numeric_timestamp_book, "v1-yes"); },
                     "Invalid book timestamps must fail");
        expect_error([&] { parse_quote(book, "v1-no"); },
                     "A book for a different outcome must fail");

        auto other_book = book;
        other_book["asset_id"] = "v1-no";
        other_book["hash"] = "book-2";
        const auto reversed_books = parse_books(json::array({other_book, book}), v1.outcomes);
        check(reversed_books[0].book_hash == "book-1" &&
                  reversed_books[1].book_hash == "book-2",
              "Batch books must be matched by asset ID, regardless of response order");
        expect_error([&] { parse_books(json::array({book, book}), v1.outcomes); },
                     "Duplicate batch books must fail");
        other_book["asset_id"] = "unknown";
        expect_error([&] { parse_books(json::array({book, other_book}), v1.outcomes); },
                     "Unexpected batch books must fail");

        auto empty_book = book;
        empty_book["bids"] = json::array();
        empty_book["asks"] = json::array();
        const auto empty_quote = parse_quote(empty_book, "v1-yes");
        check(!empty_quote.best_bid && !empty_quote.best_ask,
              "Empty books must have no best quote");

        const array<Quote, 2> quotes{quote, empty_quote};
        const auto csv = csv_snapshot(v1, quotes, "2026-11-30T12:00:00Z", false);
        check(csv ==
                  "\"2026-11-30T12:00:00Z\",\"test-market\",\"A \"\"quoted\"\" question?\",\"v1\",\"Yes\",\"v1-yes\",\"0.2\",\"5\",\"0.8\",\"7\",\"book-1\"\n"
                  "\"2026-11-30T12:00:00Z\",\"test-market\",\"A \"\"quoted\"\" question?\",\"v1\",\"No\",\"v1-no\",\"\",\"\",\"\",\"\",\"book-1\"\n",
              "CSV snapshot must escape text and preserve absent quotes");
        check(csv_snapshot(v1, quotes, "2026-11-30T12:00:00Z").find(
                  "\"book-1\",\"1782753357257\"\n") != string::npos,
              "New CSV snapshots must include the source book timestamp");

        const auto unique_suffix = chrono::steady_clock::now().time_since_epoch().count();
        const auto log_path =
            filesystem::temp_directory_path() / ("polybot-quote-log-" + to_string(unique_suffix));
        auto log_market = v1;
        log_market.question = "A,\n\"quoted\" question?";
        append_csv(log_path.string(), log_market, quotes, "2026-11-30T12:00:00Z");
        append_csv(log_path.string(), log_market, quotes, "2026-11-30T12:01:00Z");
        auto changed_quotes = quotes;
        changed_quotes[0].book_hash = "book-3";
        changed_quotes[0].best_bid = PriceLevel{"0.3", "4"};
        append_csv(log_path.string(), log_market, changed_quotes, "2026-11-30T12:02:00Z");
        ifstream logged(log_path);
        string header;
        getline(logged, header);
        check(header == "observed_at_utc,market_slug,question,version,outcome,asset_id,"
                        "best_bid,bid_size,best_ask,ask_size,book_hash,book_timestamp_ms",
              "The CSV header must be written once");
        logged.close();
        const auto summaries = summarize_csv(log_path.string());
        check(summaries.size() == 2 && summaries[0].samples == 3 &&
                  summaries[0].book_changes == 1 && summaries[0].last_best_bid == "0.3" &&
                  summaries[0].first_observed_at_utc == "2026-11-30T12:00:00Z" &&
                  summaries[0].last_observed_at_utc == "2026-11-30T12:02:00Z" &&
                  summaries[0].last_book_timestamp_ms == "1782753357257" &&
                  summaries[0].spread_samples == 3 && summaries[0].min_spread == "0.5" &&
                  summaries[0].max_spread == "0.6" && summaries[0].last_spread == "0.5" &&
                  summaries[1].samples == 3 && summaries[1].book_changes == 0 &&
                  summaries[1].last_best_bid.empty() &&
                  summaries[1].missing_side_samples == 3 && summaries[1].spread_samples == 0,
              "Summary must handle multiline CSV fields and track book changes per outcome");

        changed_quotes[0].best_bid = PriceLevel{"0.0010", "4"};
        changed_quotes[0].best_ask = PriceLevel{"0.01050", "6"};
        append_csv(log_path.string(), log_market, changed_quotes, "2026-11-30T12:03:00Z");
        auto with_precision = summarize_csv(log_path.string());
        check(with_precision[0].min_spread == "0.0095" &&
                  with_precision[0].max_spread == "0.6" &&
                  with_precision[0].last_spread == "0.0095",
              "Spread subtraction must preserve decimal precision");

        changed_quotes[0].best_bid = PriceLevel{"0.9", "4"};
        changed_quotes[0].best_ask = PriceLevel{"0.8", "6"};
        append_csv(log_path.string(), log_market, changed_quotes, "2026-11-30T12:04:00Z");
        const auto crossed = summarize_csv(log_path.string());
        check(crossed[0].crossed_samples == 1 && crossed[0].spread_samples == 4 &&
                  crossed[0].last_spread == "crossed",
              "Crossed books must be reported outside the spread range");

        changed_quotes[0].best_bid = PriceLevel{"1.0001", "4"};
        append_csv(log_path.string(), log_market, changed_quotes, "2026-11-30T12:05:00Z");
        expect_error([&] { summarize_csv(log_path.string()); },
                     "Out-of-range quote prices must fail");

        const auto legacy_path = filesystem::temp_directory_path() /
                                 ("polybot-legacy-log-" + to_string(unique_suffix));
        const string legacy_header =
            "observed_at_utc,market_slug,question,version,outcome,asset_id,"
            "best_bid,bid_size,best_ask,ask_size,book_hash";
        {
            ofstream legacy(legacy_path);
            legacy << legacy_header << '\n'
                   << csv_snapshot(v1, quotes, "2026-11-30T12:00:00Z", false);
        }
        append_csv(legacy_path.string(), v1, quotes, "2026-11-30T12:01:00Z");
        const auto legacy_summaries = summarize_csv(legacy_path.string());
        check(legacy_summaries.size() == 2 && legacy_summaries[0].samples == 2 &&
                  legacy_summaries[0].last_book_timestamp_ms.empty(),
              "Existing CSV logs must remain appendable and readable");
        filesystem::remove(legacy_path);

        const auto no_newline_path = filesystem::temp_directory_path() /
                                     ("polybot-no-newline-log-" + to_string(unique_suffix));
        auto first_rows = csv_snapshot(log_market, quotes, "2026-11-30T12:00:00Z");
        first_rows.pop_back();
        {
            ofstream no_newline(no_newline_path);
            no_newline << header << '\n' << first_rows;
        }
        append_csv(no_newline_path.string(), log_market, quotes, "2026-11-30T12:01:00Z");
        const auto repaired = summarize_csv(no_newline_path.string());
        check(repaired.size() == 2 && repaired[0].samples == 2 && repaired[1].samples == 2,
              "Appending must separate a complete final row without a newline");
        {
            ofstream incomplete(no_newline_path, ios::trunc);
            incomplete << header << '\n' << "\"2026-11-30T12:00:00Z\",\"test-market\"";
        }
        expect_error([&] {
            append_csv(no_newline_path.string(), log_market, quotes, "2026-11-30T12:01:00Z");
        }, "Appending must reject an incomplete final row");
        {
            ifstream unchanged(no_newline_path);
            const string contents((istreambuf_iterator<char>(unchanged)), istreambuf_iterator<char>());
            check(contents == header + "\n\"2026-11-30T12:00:00Z\",\"test-market\"",
                  "Rejecting an incomplete row must leave the CSV unchanged");
        }
        {
            ofstream header_only(no_newline_path, ios::trunc);
            header_only << header << '\n';
        }
        append_csv(no_newline_path.string(), v1, quotes, "2026-11-30T12:00:00Z");
        check(summarize_csv(no_newline_path.string())[0].samples == 1,
              "Appending to a header-only CSV must write the first snapshot");
        filesystem::remove(no_newline_path);

        changed_quotes[0].best_bid = PriceLevel{"0.3", "4"};
        changed_quotes[0].book_timestamp_ms = "bad-time";
        {
            ofstream invalid_time(log_path, ios::trunc);
            invalid_time << header << '\n'
                         << csv_snapshot(v1, changed_quotes, "2026-11-30T12:05:00Z");
        }
        expect_error([&] { summarize_csv(log_path.string()); },
                     "Invalid source timestamps in new CSV logs must fail");

        {
            ofstream wrong_header(log_path, ios::trunc);
            wrong_header << "some,other,format\n";
        }
        expect_error([&] { append_csv(log_path.string(), v1, quotes, "2026-11-30T12:02:00Z"); },
                     "Appending to a CSV with a different header must fail");
        expect_error([&] { summarize_csv(log_path.string()); },
                     "Summarizing a CSV with a different header must fail");
        {
            ofstream malformed(log_path, ios::trunc);
            malformed << header << "\n\"unfinished";
        }
        expect_error([&] { summarize_csv(log_path.string()); },
                     "Summarizing a malformed quoted CSV row must fail");
        filesystem::remove(log_path);
    } catch (const exception &error) {
        cerr << "Test failed: " << error.what() << '\n';
        return 1;
    }
    cout << "Market data tests passed\n";
}
