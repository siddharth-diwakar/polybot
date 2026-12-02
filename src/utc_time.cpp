#include "utc_time.hpp"

#include <chrono>
#include <ctime>
#include <stdexcept>
#include <string>

using namespace std;

string format_utc(chrono::system_clock::time_point time) {
    const auto whole_second = chrono::floor<chrono::seconds>(time);
    const auto epoch_second = chrono::system_clock::to_time_t(whole_second);
    const auto millisecond =
        chrono::duration_cast<chrono::milliseconds>(time - whole_second).count();
    tm utc{};
    if (gmtime_r(&epoch_second, &utc) == nullptr) {
        throw runtime_error("Could not format UTC timestamp");
    }
    char timestamp[20];
    if (strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%S", &utc) == 0) {
        throw runtime_error("Could not format UTC timestamp");
    }
    string result = timestamp;
    result += '.';
    result += static_cast<char>('0' + millisecond / 100);
    result += static_cast<char>('0' + millisecond / 10 % 10);
    result += static_cast<char>('0' + millisecond % 10);
    result += 'Z';
    return result;
}
