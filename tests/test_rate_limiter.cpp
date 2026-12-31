#include "rate_limiter/token_bucket_rate_limiter.hpp"

#include <atomic>
#include <cmath>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using rate_limiter::RateLimitDecision;
using rate_limiter::TokenBucketRateLimiter;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            throw std::runtime_error(std::string("CHECK failed: ") + #condition + \
                                     " at " + __FILE__ + ":" +                \
                                     std::to_string(__LINE__));                 \
        }                                                                       \
    } while (false)

struct FakeClock {
    TokenBucketRateLimiter::TimePoint current{};

    TokenBucketRateLimiter::TimePoint now() const { return current; }
    void advance(std::chrono::steady_clock::duration amount) { current += amount; }
};

TokenBucketRateLimiter make_limiter(FakeClock& clock,
                                    double capacity,
                                    double refill_rate) {
    return TokenBucketRateLimiter(
        capacity, refill_rate, [&clock] { return clock.now(); });
}

void test_bucket_allows_initial_burst_then_rejects() {
    FakeClock clock;
    auto limiter = make_limiter(clock, 3.0, 1.0);

    CHECK(limiter.consume("alice").allowed);
    CHECK(limiter.consume("alice").allowed);
    const auto third = limiter.consume("alice");
    CHECK(third.allowed);
    CHECK(third.tokens_remaining == 0.0);

    const auto fourth = limiter.consume("alice");
    CHECK(!fourth.allowed);
    CHECK(fourth.tokens_remaining == 0.0);
    CHECK(fourth.retry_after == 1000ms);
}

void test_tokens_refill_continuously() {
    FakeClock clock;
    auto limiter = make_limiter(clock, 2.0, 2.0);

    CHECK(limiter.consume("alice").allowed);
    CHECK(limiter.consume("alice").allowed);
    CHECK(!limiter.consume("alice").allowed);

    clock.advance(250ms);
    const auto half_token = limiter.consume("alice");
    CHECK(!half_token.allowed);
    CHECK(std::abs(half_token.tokens_remaining - 0.5) < 1e-9);
    CHECK(half_token.retry_after == 250ms);

    clock.advance(250ms);
    const auto full_token = limiter.consume("alice");
    CHECK(full_token.allowed);
    CHECK(std::abs(full_token.tokens_remaining) < 1e-9);
}

void test_refill_never_exceeds_capacity() {
    FakeClock clock;
    auto limiter = make_limiter(clock, 2.0, 10.0);

    CHECK(limiter.consume("alice").allowed);
    CHECK(limiter.consume("alice").allowed);
    clock.advance(10s);

    CHECK(limiter.consume("alice").allowed);
    CHECK(limiter.consume("alice").allowed);
    CHECK(!limiter.consume("alice").allowed);
}

void test_clients_have_independent_buckets() {
    FakeClock clock;
    auto limiter = make_limiter(clock, 1.0, 1.0);

    CHECK(limiter.consume("alice").allowed);
    CHECK(!limiter.consume("alice").allowed);
    CHECK(limiter.consume("bob").allowed);
    CHECK(limiter.client_count() == 2);
}

void test_weighted_requests() {
    FakeClock clock;
    auto limiter = make_limiter(clock, 5.0, 1.0);

    const auto first = limiter.consume("service-A", 3.0);
    CHECK(first.allowed);
    CHECK(first.tokens_remaining == 2.0);

    const auto second = limiter.consume("service-A", 2.5);
    CHECK(!second.allowed);
    CHECK(second.retry_after == 500ms);

    clock.advance(500ms);
    CHECK(limiter.consume("service-A", 2.5).allowed);
}

void test_forget_and_idle_cleanup() {
    FakeClock clock;
    auto limiter = make_limiter(clock, 2.0, 1.0);

    CHECK(limiter.consume("alice").allowed);
    CHECK(limiter.consume("bob").allowed);
    CHECK(limiter.client_count() == 2);

    CHECK(limiter.forget_client("alice"));
    CHECK(!limiter.forget_client("alice"));
    CHECK(limiter.client_count() == 1);

    clock.advance(5s);
    CHECK(limiter.remove_idle_clients(5s) == 1);
    CHECK(limiter.client_count() == 0);
}

void test_invalid_arguments_are_rejected() {
    FakeClock clock;
    auto expect_invalid_argument = [](const std::function<void()>& operation) {
        bool threw = false;
        try {
            operation();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        CHECK(threw);
    };

    expect_invalid_argument([] { TokenBucketRateLimiter(0.0, 1.0); });
    expect_invalid_argument([] { TokenBucketRateLimiter(1.0, 0.0); });
    expect_invalid_argument([] {
        TokenBucketRateLimiter(std::numeric_limits<double>::infinity(), 1.0);
    });
    expect_invalid_argument([] {
        TokenBucketRateLimiter(1.0, std::numeric_limits<double>::quiet_NaN());
    });

    auto limiter = make_limiter(clock, 2.0, 1.0);
    expect_invalid_argument([&] { (void)limiter.consume(""); });
    expect_invalid_argument([&] { (void)limiter.consume("alice", 0.0); });
    expect_invalid_argument([&] { (void)limiter.consume("alice", -1.0); });
    expect_invalid_argument([&] { (void)limiter.consume("alice", 3.0); });
    expect_invalid_argument([&] { (void)limiter.remove_idle_clients(0s); });
}

void test_concurrent_requests_do_not_overspend_tokens() {
    constexpr int thread_count = 12;
    constexpr int requests_per_thread = 100;
    constexpr int capacity = 500;

    const auto fixed_time = TokenBucketRateLimiter::TimePoint{};
    TokenBucketRateLimiter limiter(
        capacity, std::numeric_limits<double>::min(), [fixed_time] {
            return fixed_time;
        });

    std::atomic<int> allowed{0};
    std::vector<std::thread> workers;
    workers.reserve(thread_count);

    for (int i = 0; i < thread_count; ++i) {
        workers.emplace_back([&] {
            for (int request = 0; request < requests_per_thread; ++request) {
                if (limiter.consume("shared-client").allowed) {
                    ++allowed;
                }
            }
        });
    }

    for (auto& worker : workers) {
        worker.join();
    }

    CHECK(allowed.load() == capacity);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"initial burst and rejection", test_bucket_allows_initial_burst_then_rejects},
        {"continuous token refill", test_tokens_refill_continuously},
        {"capacity ceiling", test_refill_never_exceeds_capacity},
        {"independent clients", test_clients_have_independent_buckets},
        {"weighted requests", test_weighted_requests},
        {"client cleanup", test_forget_and_idle_cleanup},
        {"input validation", test_invalid_arguments_are_rejected},
        {"concurrent access", test_concurrent_requests_do_not_overspend_tokens},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }

    std::cout << '\n' << (tests.size() - static_cast<std::size_t>(failures))
              << '/' << tests.size() << " tests passed.\n";
    return failures == 0 ? 0 : 1;
}
