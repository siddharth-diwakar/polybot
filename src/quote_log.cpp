#include "quote_log.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace std;

namespace {

constexpr auto csv_header_v1 = "observed_at_utc,market_slug,question,version,outcome,asset_id,"
                               "best_bid,bid_size,best_ask,ask_size,book_hash";
constexpr auto csv_header_v2 = "observed_at_utc,market_slug,question,version,outcome,asset_id,"
                               "best_bid,bid_size,best_ask,ask_size,book_hash,book_timestamp_ms";

enum class FieldState { Start, Plain, Quoted, Closed };

optional<vector<string>> read_csv_record(istream &input) {
    vector<string> fields;
    string field;
    FieldState state = FieldState::Start;
    bool read_anything = false;
    char character;
    while (input.get(character)) {
        read_anything = true;
        if (state == FieldState::Quoted) {
            if (character == '"') {
                state = FieldState::Closed;
            } else {
                field += character;
            }
            continue;
        }
        if (character == ',' || character == '\n' || character == '\r') {
            fields.push_back(field);
            field.clear();
            state = FieldState::Start;
            if (character == ',') {
                continue;
            }
            if (character == '\r' && input.get() != '\n') {
                throw runtime_error("Invalid CSV line ending");
            }
            return fields;
        }
        if (state == FieldState::Start && character == '"') {
            state = FieldState::Quoted;
        } else if (state == FieldState::Closed && character == '"') {
            field += '"';
            state = FieldState::Quoted;
        } else if (state == FieldState::Closed || character == '"') {
            throw runtime_error("Invalid CSV quoting");
        } else {
            field += character;
            state = FieldState::Plain;
        }
    }
    if (input.bad()) {
        throw runtime_error("Could not read CSV data");
    }
    if (!read_anything) {
        return nullopt;
    }
    if (state == FieldState::Quoted) {
        throw runtime_error("Incomplete quoted CSV field");
    }
    fields.push_back(field);
    return fields;
}

string header_text(const vector<string> &fields) {
    string header;
    for (const auto &field : fields) {
        if (!header.empty()) {
            header += ',';
        }
        header += field;
    }
    return header;
}

struct DecimalPrice {
    int whole;
    string fraction;
};

DecimalPrice parse_price(const string &text) {
    const auto dot = text.find('.');
    const auto whole_text = text.substr(0, dot);
    string fraction = dot == string::npos ? "" : text.substr(dot + 1);
    if (whole_text.empty() || (dot != string::npos && fraction.empty())) {
        throw runtime_error("Invalid quote price: " + text);
    }
    for (const char digit : text) {
        if ((digit < '0' || digit > '9') && digit != '.') {
            throw runtime_error("Invalid quote price: " + text);
        }
    }
    if (dot != string::npos && text.find('.', dot + 1) != string::npos) {
        throw runtime_error("Invalid quote price: " + text);
    }
    const auto first_digit = whole_text.find_first_not_of('0');
    const auto whole = first_digit == string::npos ? "0" : whole_text.substr(first_digit);
    if ((whole != "0" && whole != "1") ||
        (whole == "1" && fraction.find_first_not_of('0') != string::npos)) {
        throw runtime_error("Quote price must be between 0 and 1: " + text);
    }
    while (!fraction.empty() && fraction.back() == '0') {
        fraction.pop_back();
    }
    return DecimalPrice{whole == "1" ? 1 : 0, std::move(fraction)};
}

int compare_prices(const DecimalPrice &left, const DecimalPrice &right) {
    if (left.whole != right.whole) {
        return left.whole < right.whole ? -1 : 1;
    }
    const auto places = max(left.fraction.size(), right.fraction.size());
    for (size_t i = 0; i < places; ++i) {
        const char left_digit = i < left.fraction.size() ? left.fraction[i] : '0';
        const char right_digit = i < right.fraction.size() ? right.fraction[i] : '0';
        if (left_digit != right_digit) {
            return left_digit < right_digit ? -1 : 1;
        }
    }
    return 0;
}

string subtract_prices(const DecimalPrice &ask, const DecimalPrice &bid) {
    const auto places = max(ask.fraction.size(), bid.fraction.size());
    string ask_digits(1, static_cast<char>('0' + ask.whole));
    ask_digits += ask.fraction;
    ask_digits.append(places - ask.fraction.size(), '0');
    string bid_digits(1, static_cast<char>('0' + bid.whole));
    bid_digits += bid.fraction;
    bid_digits.append(places - bid.fraction.size(), '0');

    string difference(places + 1, '0');
    int borrow = 0;
    for (size_t i = difference.size(); i-- > 0;) {
        int digit = (ask_digits[i] - '0') - (bid_digits[i] - '0') - borrow;
        borrow = digit < 0 ? 1 : 0;
        if (borrow) {
            digit += 10;
        }
        difference[i] = static_cast<char>('0' + digit);
    }
    string fraction = difference.substr(1);
    while (!fraction.empty() && fraction.back() == '0') {
        fraction.pop_back();
    }
    return difference.substr(0, 1) + (fraction.empty() ? "" : "." + fraction);
}

void record_spread(QuoteSummary &summary, const optional<DecimalPrice> &bid,
                   const optional<DecimalPrice> &ask) {
    if (!bid || !ask) {
        ++summary.missing_side_samples;
        summary.last_spread.clear();
        return;
    }
    if (compare_prices(*ask, *bid) < 0) {
        ++summary.crossed_samples;
        summary.last_spread = "crossed";
        return;
    }
    const auto spread = subtract_prices(*ask, *bid);
    const auto parsed_spread = parse_price(spread);
    if (summary.spread_samples == 0 ||
        compare_prices(parsed_spread, parse_price(summary.min_spread)) < 0) {
        summary.min_spread = spread;
    }
    if (summary.spread_samples == 0 ||
        compare_prices(parsed_spread, parse_price(summary.max_spread)) > 0) {
        summary.max_spread = spread;
    }
    ++summary.spread_samples;
    summary.last_spread = spread;
}

} // namespace

void append_csv(const string &path, const Market &market, const array<Quote, 2> &quotes,
                const string &observed_at_utc) {
    error_code filesystem_error;
    const bool exists = filesystem::exists(path, filesystem_error);
    if (filesystem_error) {
        throw runtime_error("Could not inspect CSV file: " + path);
    }

    bool needs_header = true;
    bool include_book_timestamp = true;
    bool needs_record_separator = false;
    if (exists) {
        ifstream input(path, ios::binary);
        if (!input) {
            throw runtime_error("Could not read CSV file: " + path);
        }
        string header;
        if (getline(input, header)) {
            if (input.eof() || (header != csv_header_v1 && header != csv_header_v2)) {
                throw runtime_error("CSV file has a different or incomplete header: " + path);
            }
            needs_header = false;
            include_book_timestamp = header == csv_header_v2;
            input.seekg(-1, ios::end);
            char last_character;
            if (!input.get(last_character)) {
                throw runtime_error("Could not inspect end of CSV file: " + path);
            }
            needs_record_separator = last_character != '\n';
        } else if (!input.eof()) {
            throw runtime_error("Could not read CSV file: " + path);
        }
    }

    // A complete final CSV record may omit its newline. Validate the log before
    // inserting a separator so an incomplete trailing row is not extended.
    if (needs_record_separator) {
        summarize_csv(path);
    }

    const auto rows = csv_snapshot(market, quotes, observed_at_utc, include_book_timestamp);
    ofstream output(path, ios::app | ios::binary);
    if (!output) {
        throw runtime_error("Could not open CSV file: " + path);
    }
    if (needs_header) {
        output << csv_header_v2 << '\n';
    }
    if (needs_record_separator) {
        output << '\n';
    }
    output << rows;
    output.flush();
    if (!output) {
        throw runtime_error("Could not write CSV file: " + path);
    }
}

vector<QuoteSummary> summarize_csv(const string &path) {
    ifstream input(path, ios::binary);
    if (!input) {
        throw runtime_error("Could not read CSV file: " + path);
    }
    const auto header = read_csv_record(input);
    if (!header || (header_text(*header) != csv_header_v1 &&
                    header_text(*header) != csv_header_v2)) {
        throw runtime_error("CSV file has a different or missing header: " + path);
    }
    const bool has_book_timestamp = header_text(*header) == csv_header_v2;
    if (header->size() != (has_book_timestamp ? 12 : 11)) {
        throw runtime_error("CSV file has a different or missing header: " + path);
    }

    vector<QuoteSummary> summaries;
    vector<string> last_hashes;
    unordered_map<string, size_t> indices;
    size_t row = 1;
    while (const auto record = read_csv_record(input)) {
        ++row;
        if (record->size() != (has_book_timestamp ? 12 : 11) || (*record)[0].empty() ||
            (*record)[1].empty() ||
            (*record)[4].empty() || (*record)[5].empty() ||
            ((*record)[6].empty() != (*record)[7].empty()) ||
            ((*record)[8].empty() != (*record)[9].empty())) {
            throw runtime_error("Invalid quote CSV record " + to_string(row));
        }
        const auto &fields = *record;
        const auto book_time = has_book_timestamp ? fields[11] : "";
        if (!book_time.empty() &&
            !all_of(book_time.begin(), book_time.end(), [](unsigned char character) {
                return character >= '0' && character <= '9';
            })) {
            throw runtime_error("Invalid book timestamp in quote CSV record " + to_string(row));
        }
        const optional<DecimalPrice> bid =
            fields[6].empty() ? nullopt : optional<DecimalPrice>(parse_price(fields[6]));
        const optional<DecimalPrice> ask =
            fields[8].empty() ? nullopt : optional<DecimalPrice>(parse_price(fields[8]));
        string key = fields[1] + '\0' + fields[5];
        const auto found = indices.find(key);
        if (found == indices.end()) {
            const auto index = summaries.size();
            indices.emplace(std::move(key), index);
            QuoteSummary summary;
            summary.market_slug = fields[1];
            summary.outcome = fields[4];
            summary.asset_id = fields[5];
            summary.samples = 1;
            summary.first_observed_at_utc = fields[0];
            summary.last_observed_at_utc = fields[0];
            summary.last_best_bid = fields[6];
            summary.last_best_ask = fields[8];
            summary.last_book_timestamp_ms = book_time;
            record_spread(summary, bid, ask);
            summaries.push_back(std::move(summary));
            last_hashes.push_back(fields[10]);
        } else {
            const auto index = found->second;
            auto &summary = summaries[index];
            if (summary.outcome != fields[4]) {
                throw runtime_error("Outcome label changed in quote CSV record " +
                                    to_string(row));
            }
            ++summary.samples;
            if (last_hashes[index] != fields[10]) {
                ++summary.book_changes;
            }
            last_hashes[index] = fields[10];
            summary.last_observed_at_utc = fields[0];
            summary.last_best_bid = fields[6];
            summary.last_best_ask = fields[8];
            summary.last_book_timestamp_ms = book_time;
            record_spread(summary, bid, ask);
        }
    }
    return summaries;
}
