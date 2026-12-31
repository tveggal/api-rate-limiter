# API Rate Limiter (C++17)

A small, thread-safe API rate-limiting library implemented in modern C++. It uses the **Token Bucket** algorithm to enforce independent request limits for individual clients.

The repository includes a reusable library, a runnable example, deterministic unit tests, CMake build configuration, and a GitHub Actions workflow.

## Features

- **Token Bucket algorithm** with continuous token replenishment.
- **Per-client limits**: each client ID has an independent bucket.
- **Thread-safe operations**: concurrent calls cannot spend the same token twice.
- **Weighted requests**: callers can charge more than one token for expensive operations.
- **Retry guidance**: rejected requests include the estimated minimum wait in milliseconds.
- **Client cleanup**: remove a client explicitly or expire idle client buckets.
- **Deterministic tests**: the clock can be injected, avoiding timing-dependent tests.
- **No third-party dependencies**: only the C++ standard library and CMake are required.

## How the algorithm works

A bucket has a maximum capacity and stores a number of tokens. A new client starts with a full bucket.

1. When a request arrives, the limiter calculates how much time has passed since the last refill.
2. It adds `elapsed_time * refill_rate` tokens, without exceeding the configured capacity.
3. If the bucket has enough tokens for the request, the limiter deducts the requested cost and allows the request.
4. Otherwise, it rejects the request and calculates how long it should take to accumulate the missing tokens.

For example, with a capacity of 5 tokens and a refill rate of 1 token per second, a client can make 5 requests immediately. After that, one token becomes available per second.

```text
Capacity:      5 tokens
Refill rate:   1 token / second
Request cost:  1 token

Immediately:   5 requests allowed, next request rejected
After 1 sec:   1 additional request can be allowed
After 5 sec:   bucket can be full again (if no requests arrive)
```

The limiter uses `std::chrono::steady_clock` by default. A monotonic clock is used because wall-clock adjustments should not affect elapsed-time calculations.

## Repository layout

```text
api-rate-limiter/
├── .github/
│   └── workflows/
│       └── ci.yml
├── examples/
│   └── basic_usage.cpp
├── include/
│   └── rate_limiter/
│       ├── rate_limit_decision.hpp
│       ├── rate_limiter.hpp
│       └── token_bucket_rate_limiter.hpp
├── src/
│   └── token_bucket_rate_limiter.cpp
├── tests/
│   └── test_rate_limiter.cpp
├── .gitignore
├── CMakeLists.txt
├── LICENSE
└── README.md
```

## Requirements

- A C++17-compatible compiler (for example, GCC 8+, Clang 7+, or a recent MSVC toolchain).
- CMake 3.16 or newer.
- A standard threading library supported by the compiler/toolchain.

No external package manager or third-party testing framework is needed.

## Build

Run these commands from the repository root:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

CMake builds:

- `rate_limiter`: the reusable library.
- `rate_limiter_demo`: the example application.
- `rate_limiter_tests`: the test executable.

To build without the example or tests, set the corresponding option to `OFF`:

```bash
cmake -S . -B build \
  -DRATE_LIMITER_BUILD_EXAMPLE=OFF \
  -DRATE_LIMITER_BUILD_TESTS=OFF
cmake --build build --parallel
```

## Run the example

```bash
./build/rate_limiter_demo
```

On Windows, the executable is typically located at `build\Release\rate_limiter_demo.exe` when using a multi-configuration generator.

The example creates a limiter with a bucket capacity of 5 and a refill rate of 1 token per second. It sends requests for one client, prints allowed/rejected decisions, and demonstrates waiting before retrying.

## Run the tests

```bash
ctest --test-dir build --output-on-failure
```

The test suite covers:

- Initial burst capacity and rejection when the bucket is empty.
- Continuous token replenishment and retry-delay calculation.
- Enforcement of the bucket capacity ceiling.
- Independent limits for different clients.
- Weighted requests.
- Explicit client removal and idle-client cleanup.
- Invalid configuration and request arguments.
- Concurrent requests against a shared client bucket.

The GitHub Actions workflow configures, builds, and tests the project on pushes and pull requests.

## Library usage

```cpp
#include "rate_limiter/token_bucket_rate_limiter.hpp"

#include <iostream>

int main() {
    // Each client can burst up to 10 requests and then receives 2 tokens/sec.
    rate_limiter::TokenBucketRateLimiter limiter(
        /*capacity=*/10.0,
        /*refill_rate=*/2.0
    );

    const auto decision = limiter.consume("user-123");

    if (decision.allowed) {
        std::cout << "Request accepted\n";
    } else {
        std::cout << "Rate limit exceeded. Retry after "
                  << decision.retry_after.count() << " ms\n";
    }
}
```

### Configure a limiter

```cpp
rate_limiter::TokenBucketRateLimiter limiter(
    /*capacity=*/5.0,
    /*refill_rate=*/1.0
);
```

- `capacity`: maximum number of tokens a client can accumulate. Must be positive and finite.
- `refill_rate`: tokens replenished per second for each client. Must be positive and finite.

### Consume tokens

```cpp
// Ordinary request: consumes 1 token.
auto normal = limiter.consume("user-123");

// Expensive request: consumes 3 tokens.
auto expensive = limiter.consume("user-123", 3.0);
```

The request cost must be positive, finite, and no greater than the bucket capacity. A cost greater than capacity could never be satisfied, so the API reports it as invalid input.

### Inspect the decision

`consume()` returns a `RateLimitDecision`:

| Field | Meaning |
|---|---|
| `allowed` | `true` when the requested tokens were consumed; otherwise `false`. |
| `tokens_remaining` | Tokens remaining immediately after the decision. |
| `retry_after` | Minimum estimated wait, rounded up to whole milliseconds. Zero when allowed. |

A web server can translate a rejected decision into **HTTP 429 Too Many Requests**. It can also convert `retry_after` into an appropriate `Retry-After` response header. The library itself is transport-agnostic; it does not implement an HTTP server.

### Manage client state

```cpp
// Remove one client's bucket. Returns false if the client was not present.
const bool removed = limiter.forget_client("user-123");

// Remove buckets not accessed during the last 10 minutes.
const auto removed_count = limiter.remove_idle_clients(std::chrono::minutes(10));

// Number of client buckets currently in memory.
const auto active_clients = limiter.client_count();
```

Call `remove_idle_clients()` periodically if client IDs are unbounded. The cleanup method scans the in-memory client map, so its cost is O(number of tracked clients).

## Thread-safety and deployment scope

All state-changing operations and client-count reads are protected by a mutex. Calls made concurrently against the same limiter instance are serialized around the bucket update, so two threads cannot both consume the same remaining token.

This implementation is **in-memory and process-local**. If an application runs multiple server instances, each instance has its own buckets and the effective aggregate limit may be higher than the configured per-instance limit. For a distributed deployment, move bucket state to a shared system such as Redis and perform refill/check/deduct as one atomic operation (for example, with a Lua script). Do not assume that simply placing separate read and write commands around Redis makes the operation atomic.

The current implementation uses one mutex for the client map and all buckets. This favors a straightforward correctness model. A high-throughput deployment could consider sharded locks or per-client synchronization after measuring contention.

## Design notes

- **Why Token Bucket?** It is compact, supports controlled bursts, and models a sustained average request rate.
- **Why `steady_clock`?** Rate calculations depend on elapsed time, not calendar time.
- **Why inject a clock?** Tests can advance time deterministically without sleeping.
- **Why an interface?** `RateLimiter` separates the caller from a specific algorithm and provides a natural extension point for fixed-window or sliding-window implementations.

## Limitations

- No persistence: buckets are lost when the process restarts.
- No distributed coordination: instances do not share state.
- No HTTP middleware or API gateway integration is included.
- The current implementation uses one mutex, which may become a contention point under very high concurrency.
- The library tracks client IDs supplied by the caller. The application is responsible for choosing a trustworthy identity (for example, an authenticated account ID rather than an untrusted header).

## License

Released under the [MIT License](LICENSE).
