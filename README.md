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

`cmake -S . -B build` creates the build instructions in `build/`. `cmake --build build` compiles the program, and `ctest` runs its offline parsing tests. The last command lists five markets, selects the first, and prints both outcomes' asset IDs, best bids, best asks, and available sizes. It selects the highest bid and lowest ask by exact decimal value, regardless of the order of levels in the response. To inspect a specific market, copy a slug from the list and run `./build/polybot YOUR_SLUG`. The `compile_commands.json` file in `build/` lets C++ editor tools understand the project.

## Collect quotes

```sh
./build/polybot YOUR_SLUG --csv build/quotes.csv
```

Each run appends one row per outcome to the CSV file, adding a header if the file is empty. The program requests both order books together through Polymarket's [batch order-book endpoint](https://docs.polymarket.com/market-data/prices-order-books). The shared `observed_at_utc` value is captured as soon as the response is read, with millisecond precision; it does not claim an atomic exchange snapshot. New logs also include each outcome's `book_timestamp_ms` from the API, when available, as Unix epoch milliseconds. This lets you compare the book's source time with the program's observation time. Earlier logs with second-precision observation times remain readable and appendable. Empty bids or asks produce empty price and size fields. The book hash can help identify repeated reads of an unchanged book. Running the command again adds another pair of rows. Files under `build/` are ignored by Git.

Logs made before `book_timestamp_ms` was added remain readable and appendable. The program keeps their original 11-column format; use a new CSV file to start recording the source timestamp.

To collect a fixed series of snapshots, provide the market slug, CSV path, sample count, and interval in seconds:

```sh
./build/polybot YOUR_SLUG --csv build/quotes.csv --samples 10 --interval 60
```

The first sample runs immediately. Each later sample starts after the requested interval from the previous completed sample, so network time adds to the cadence. The interval must be at least one second. Each completed sample is flushed to disk; if a later request fails or you stop the program, earlier rows remain. The program rejects an existing file whose CSV header does not match its quote format.

If an existing log's final row is complete but lacks a trailing newline, the next append adds one. An incomplete final row is rejected so the log can be repaired before more samples are recorded.

## Inspect a quote log

```sh
./build/polybot summarize build/quotes.csv
```

This command reads the CSV without making API requests. For each market outcome it reports the number of rows, changes between consecutive book hashes, the first and last recorded UTC times, the last source book time if recorded, and the last recorded best bid and ask. It also shows the last bid-ask spread and the smallest and largest spreads in the log. A spread is the best ask minus the best bid; the calculation uses decimal digits without floating-point rounding. Rows missing either side have no spread, while crossed books (best bid above best ask) are counted separately and excluded from the spread range. The command rejects malformed CSV rows, including broken quoting and invalid prices. See Polymarket's [price and order-book explanation](https://docs.polymarket.com/concepts/prices-orderbook) for how bid, ask, and spread relate.

## What is here

| File | Purpose |
| --- | --- |
| `CMakeLists.txt` | Defines the C++20 executable, market-data library, and offline test. |
| `src/main.cpp` | Fetches public market details and repeated batch order books, then prints or records the quotes. |
| `src/market_data.hpp`, `src/market_data.cpp` | Parse V1/V2 market data and batch order books, and format CSV rows. |
| `src/price.hpp`, `src/price.cpp` | Validate and compare quote prices without floating-point rounding. |
| `src/quote_log.hpp`, `src/quote_log.cpp` | Append compatible quote rows and summarize a local CSV file. |
| `src/utc_time.hpp`, `src/utc_time.cpp` | Format response observation times in UTC with milliseconds. |
| `tests/market_data_test.cpp` | Checks market versions, batch books, CSV logging, and offline summaries. |
| `third_party/nlohmann/json.hpp` | Pinned JSON parser, version 3.12.0; included locally so builds work offline. |
| `.gitignore` | Keeps build output and local `.env` secrets out of Git. |

Gamma supplies `v1` outcome IDs as a JSON-encoded string and `v2` IDs as an array; the program handles both. The quote log can be used as input for a paper trading experiment.

This example reads the international [Gamma market API](https://docs.polymarket.com/market-data/discover-markets). Live trading has separate authentication, order handling, and geographic requirements; if you plan to trade from the US, consult the separate [Polymarket US docs](https://docs.polymarket.us/getting-started/welcome) before writing that part.
