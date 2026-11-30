#include "quote_log.hpp"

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

constexpr auto csv_header = "observed_at_utc,market_slug,question,version,outcome,asset_id,"
                            "best_bid,bid_size,best_ask,ask_size,book_hash";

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

vector<QuoteSummary> summarize_csv(const string &path) {
    ifstream input(path, ios::binary);
    if (!input) {
        throw runtime_error("Could not read CSV file: " + path);
    }
    const auto header = read_csv_record(input);
    if (!header || header->size() != 11 || header_text(*header) != csv_header) {
        throw runtime_error("CSV file has a different or missing header: " + path);
    }

    vector<QuoteSummary> summaries;
    vector<string> last_hashes;
    unordered_map<string, size_t> indices;
    size_t row = 1;
    while (const auto record = read_csv_record(input)) {
        ++row;
        if (record->size() != 11 || (*record)[0].empty() || (*record)[1].empty() ||
            (*record)[4].empty() || (*record)[5].empty() ||
            ((*record)[6].empty() != (*record)[7].empty()) ||
            ((*record)[8].empty() != (*record)[9].empty())) {
            throw runtime_error("Invalid quote CSV record " + to_string(row));
        }
        const auto &fields = *record;
        string key = fields[1] + '\0' + fields[5];
        const auto found = indices.find(key);
        if (found == indices.end()) {
            const auto index = summaries.size();
            indices.emplace(std::move(key), index);
            summaries.push_back(QuoteSummary{fields[1], fields[4], fields[5], 1, 0, fields[0],
                                             fields[0], fields[6], fields[8]});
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
        }
    }
    return summaries;
}
