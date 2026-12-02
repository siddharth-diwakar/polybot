cmake_minimum_required(VERSION 3.20)
project(polybot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(CURL REQUIRED)

add_library(polybot_market_data src/market_data.cpp src/price.cpp src/quote_log.cpp
                                src/utc_time.cpp)
target_include_directories(polybot_market_data PUBLIC src third_party)
target_compile_options(polybot_market_data PRIVATE -Wall -Wextra -Wpedantic)

add_executable(polybot src/main.cpp)
target_link_libraries(polybot PRIVATE polybot_market_data CURL::libcurl)
target_compile_options(polybot PRIVATE -Wall -Wextra -Wpedantic)

include(CTest)
if(BUILD_TESTING)
    add_executable(polybot_tests tests/market_data_test.cpp)
    target_link_libraries(polybot_tests PRIVATE polybot_market_data)
    target_compile_options(polybot_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME market_data COMMAND polybot_tests)
endif()
