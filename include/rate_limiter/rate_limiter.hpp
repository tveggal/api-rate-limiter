#pragma once

#include "rate_limiter/rate_limit_decision.hpp"

#include <string_view>

namespace rate_limiter {

/** Common interface for rate-limiting algorithms. */
class RateLimiter {
public:
    virtual ~RateLimiter() = default;

    /**
     * Attempt to consume cost tokens for client_id.
     *
     * Implementations should be safe to call concurrently unless documented
     * otherwise. A cost of 1.0 represents one ordinary API request.
     */
    virtual RateLimitDecision consume(std::string_view client_id,
                                      double cost = 1.0) = 0;
};

}  // namespace rate_limiter
