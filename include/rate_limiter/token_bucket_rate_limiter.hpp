#pragma once

#include "rate_limiter/rate_limiter.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace rate_limiter {

/**
 * A thread-safe, per-client token-bucket rate limiter.
 *
 * Each client starts with a full bucket. A successful operation consumes
 * `cost` tokens. Tokens are replenished continuously at `refill_rate` tokens
 * per second, up to `capacity`.
 *
 * The default clock is std::chrono::steady_clock. A custom monotonic clock can
 * be injected to make behavior deterministic in tests.
 *
 * This class is process-local: multiple application instances do not share
 * state. Use a shared store and atomic operations (for example, Redis with a
 * Lua script) when a deployment needs a single limit across multiple servers.
 */
class TokenBucketRateLimiter final : public RateLimiter {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using NowFunction = std::function<TimePoint()>;

    /**
     * @param capacity Maximum number of tokens held by one client's bucket.
     * @param refill_rate Tokens added per second for each client.
     * @param now Function returning a monotonic time point; defaults to
     *            std::chrono::steady_clock::now.
     * @throws std::invalid_argument if capacity/refill_rate is not positive
     *         and finite, or now is empty.
     */
    TokenBucketRateLimiter(double capacity,
                           double refill_rate,
                           NowFunction now = [] { return Clock::now(); });

    RateLimitDecision consume(std::string_view client_id,
                              double cost = 1.0) override;

    /** Remove a client's bucket. Returns true if a bucket was present. */
    bool forget_client(std::string_view client_id);

    /**
     * Remove buckets that have not been accessed for at least idle_time.
     * Returns the number of removed buckets. Intended for periodic maintenance.
     * @throws std::invalid_argument if idle_time is zero or negative.
     */
    std::size_t remove_idle_clients(std::chrono::steady_clock::duration idle_time);

    /** Number of client buckets currently held in memory. */
    std::size_t client_count() const;

    double capacity() const noexcept { return capacity_; }
    double refill_rate() const noexcept { return refill_rate_; }

private:
    struct Bucket {
        double tokens;
        TimePoint last_refill;
        TimePoint last_seen;
    };

    static void validate_positive_finite(double value, const char* name);
    static std::chrono::milliseconds calculate_retry_after(double missing_tokens,
                                                            double refill_rate);

    const double capacity_;
    const double refill_rate_;
    const NowFunction now_;

    mutable std::mutex mutex_;
    std::unordered_map<std::string, Bucket> buckets_;
};

}  // namespace rate_limiter
