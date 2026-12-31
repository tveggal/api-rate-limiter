#include "rate_limiter/token_bucket_rate_limiter.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace rate_limiter {

TokenBucketRateLimiter::TokenBucketRateLimiter(double capacity,
                                               double refill_rate,
                                               NowFunction now)
    : capacity_(capacity),
      refill_rate_(refill_rate),
      now_(std::move(now)) {
    validate_positive_finite(capacity_, "capacity");
    validate_positive_finite(refill_rate_, "refill_rate");

    if (!now_) {
        throw std::invalid_argument("now function must not be empty");
    }
}

RateLimitDecision TokenBucketRateLimiter::consume(std::string_view client_id,
                                                  double cost) {
    if (client_id.empty()) {
        throw std::invalid_argument("client_id must not be empty");
    }
    validate_positive_finite(cost, "cost");
    if (cost > capacity_) {
        throw std::invalid_argument("cost must not exceed bucket capacity");
    }

    // Copy the string because the map owns its keys beyond this call.
    const std::string key(client_id);

    // The lock protects both the map and each bucket's read/modify/write cycle.
    // Getting the time under the same lock preserves operation ordering per bucket.
    std::lock_guard<std::mutex> lock(mutex_);
    const TimePoint now = now_();

    auto [it, inserted] = buckets_.try_emplace(
        key, Bucket{capacity_, now, now});
    Bucket& bucket = it->second;

    if (!inserted && now > bucket.last_refill) {
        const std::chrono::duration<double> elapsed = now - bucket.last_refill;
        const double replenished = elapsed.count() * refill_rate_;
        bucket.tokens = std::min(capacity_, bucket.tokens + replenished);
        bucket.last_refill = now;
    }

    // steady_clock is monotonic. max() also makes an injected test clock that
    // moves backwards harmless for idle-client bookkeeping.
    bucket.last_seen = std::max(bucket.last_seen, now);

    if (bucket.tokens >= cost) {
        bucket.tokens = std::max(0.0, bucket.tokens - cost);
        return RateLimitDecision{true, bucket.tokens, std::chrono::milliseconds{0}};
    }

    const double missing_tokens = cost - bucket.tokens;
    return RateLimitDecision{
        false,
        bucket.tokens,
        calculate_retry_after(missing_tokens, refill_rate_)};
}

bool TokenBucketRateLimiter::forget_client(std::string_view client_id) {
    if (client_id.empty()) {
        throw std::invalid_argument("client_id must not be empty");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    return buckets_.erase(std::string(client_id)) > 0;
}

std::size_t TokenBucketRateLimiter::remove_idle_clients(
    std::chrono::steady_clock::duration idle_time) {
    if (idle_time <= std::chrono::steady_clock::duration::zero()) {
        throw std::invalid_argument("idle_time must be positive");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const TimePoint now = now_();
    std::size_t removed = 0;

    for (auto it = buckets_.begin(); it != buckets_.end();) {
        if (now >= it->second.last_seen &&
            now - it->second.last_seen >= idle_time) {
            it = buckets_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }

    return removed;
}

std::size_t TokenBucketRateLimiter::client_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return buckets_.size();
}

void TokenBucketRateLimiter::validate_positive_finite(double value,
                                                      const char* name) {
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument(std::string(name) +
                                    " must be a positive finite number");
    }
}

std::chrono::milliseconds TokenBucketRateLimiter::calculate_retry_after(
    double missing_tokens,
    double refill_rate) {
    const double milliseconds = (missing_tokens / refill_rate) * 1000.0;
    const double rounded_up = std::ceil(milliseconds);
    const auto max_count = std::chrono::milliseconds::max().count();

    if (!std::isfinite(rounded_up) ||
        rounded_up >= static_cast<double>(max_count)) {
        return std::chrono::milliseconds::max();
    }

    // A rejected request always needs a positive retry delay.
    return std::chrono::milliseconds{
        std::max<std::chrono::milliseconds::rep>(
            1, static_cast<std::chrono::milliseconds::rep>(rounded_up))};
}

}  // namespace rate_limiter
