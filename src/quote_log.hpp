#pragma once

#include "market_data.hpp"

#include <array>
#include <string>

void append_csv(const std::string &path, const Market &market,
                const std::array<Quote, 2> &quotes, const std::string &observed_at_utc);
