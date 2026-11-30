#pragma once

#include <nlohmann/json.hpp>

#include <array>
#include <optional>
#include <string>

struct Outcome {
    std::string label;
    std::string asset_id;
};

struct Market {
    std::string slug;
    std::string question;
    std::string version;
    bool order_book_enabled;
    std::array<Outcome, 2> outcomes;
};

struct PriceLevel {
    std::string price;
    std::string size;
};

struct Quote {
    std::optional<PriceLevel> best_bid;
    std::optional<PriceLevel> best_ask;
    std::string book_hash;
    std::string book_timestamp_ms;
};

Market parse_market(const nlohmann::json &details);
Quote parse_quote(const nlohmann::json &book, const std::string &asset_id);
std::array<Quote, 2> parse_books(const nlohmann::json &books,
                                 const std::array<Outcome, 2> &outcomes);
std::string csv_snapshot(const Market &market, const std::array<Quote, 2> &quotes,
                         const std::string &observed_at_utc,
                         bool include_book_timestamp = true);
