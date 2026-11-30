# Polybot C++ starter

A small program that fetches public Polymarket market data. It needs no account or API key and cannot place an order. Its only optional write is a local CSV quote log.

## Build and run

Your Mac already has Apple Clang and CMake. macOS supplies libcurl for HTTPS. From this directory:

```sh
cmake -S . -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build
ctest --test-dir build --output-on-failure
./build/polybot
```

`cmake -S . -B build` creates the build instructions in `build/`. `cmake --build build` compiles the program, and `ctest` runs its offline parsing tests. The last command lists five markets, selects the first, and prints both outcomes' asset IDs, best bids, best asks, and available sizes. To inspect a specific market, copy a slug from the list and run `./build/polybot YOUR_SLUG`. The `compile_commands.json` file in `build/` lets C++ editor tools understand the project.

## Record a quote snapshot

```sh
./build/polybot YOUR_SLUG --csv build/quotes.csv
```

Each run appends one row per outcome to the CSV file, adding a header if the file is empty. The timestamp records when this program finished reading the books, in UTC; the two books are fetched in sequence, so the rows are not an atomic exchange snapshot. Empty bids or asks produce empty price and size fields. The book hash can help identify repeated reads of an unchanged book. Running the command again adds another pair of rows. Files under `build/` are ignored by Git.

## What is here

| File | Purpose |
| --- | --- |
| `CMakeLists.txt` | Defines the C++20 executable, market-data library, and offline test. |
| `src/main.cpp` | Fetches public market details and both order books, then prints or records the quotes. |
| `src/market_data.hpp`, `src/market_data.cpp` | Parse V1/V2 market data and order books, and format CSV rows. |
| `tests/market_data_test.cpp` | Checks the two market versions, book handling, and CSV output without network access. |
| `third_party/nlohmann/json.hpp` | Pinned JSON parser, version 3.12.0; included locally so builds work offline. |
| `.gitignore` | Keeps build output and local `.env` secrets out of Git. |

Gamma supplies `v1` outcome IDs as a JSON-encoded string and `v2` IDs as an array; the program handles both. The quote log can be used as input for a paper trading experiment.

This example reads the international [Gamma market API](https://docs.polymarket.com/market-data/discover-markets). Live trading has separate authentication, order handling, and geographic requirements; if you plan to trade from the US, consult the separate [Polymarket US docs](https://docs.polymarket.us/getting-started/welcome) before writing that part.
