#pragma once

#include "market_data.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

struct QuoteSummary {
    std::string market_slug;
    std::string outcome;
    std::string asset_id;
    std::size_t samples = 0;
    std::size_t book_changes = 0;
    std::size_t spread_samples = 0;
    std::size_t missing_side_samples = 0;
    std::size_t crossed_samples = 0;
    std::string first_observed_at_utc;
    std::string last_observed_at_utc;
    std::string last_best_bid;
    std::string last_best_ask;
    std::string last_book_timestamp_ms;
    std::string last_spread;
    std::string min_spread;
    std::string max_spread;
};

void append_csv(const std::string &path, const Market &market,
                const std::array<Quote, 2> &quotes, const std::string &observed_at_utc);
std::vector<QuoteSummary> summarize_csv(const std::string &path);
