#pragma once

#include <string>

struct DecimalPrice {
    int whole;
    std::string fraction;
};

DecimalPrice parse_price(const std::string &text);
int compare_prices(const DecimalPrice &left, const DecimalPrice &right);
