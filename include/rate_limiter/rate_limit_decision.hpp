#pragma once

#include <chrono>

namespace rate_limiter {

/**
 * The result of evaluating one rate-limited operation.
 *
 * retry_after is zero when the operation is allowed. When it is rejected,
 * retry_after is the minimum whole-millisecond delay before enough tokens
 * should be available for the requested cost.
 */
struct RateLimitDecision {
    bool allowed{false};
    double tokens_remaining{0.0};
    std::chrono::milliseconds retry_after{0};
};

}  // namespace rate_limiter
