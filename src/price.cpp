#include "price.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

using namespace std;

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
