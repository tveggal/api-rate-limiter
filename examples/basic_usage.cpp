#include "rate_limiter/token_bucket_rate_limiter.hpp"

#include <chrono>
#include <iostream>
#include <thread>

int main() {
    using namespace std::chrono_literals;
    using rate_limiter::RateLimiter;
    using rate_limiter::TokenBucketRateLimiter;

    // Each client can spend up to 5 tokens immediately and then receives
    // 1 token every second.
    TokenBucketRateLimiter token_bucket(/*capacity=*/5.0,
                                        /*refill_rate=*/1.0);
    RateLimiter& limiter = token_bucket;

    const std::string client_id = "user-101";

    for (int request = 1; request <= 7; ++request) {
        const auto decision = limiter.consume(client_id);

        std::cout << "Request " << request << ": ";
        if (decision.allowed) {
            std::cout << "ALLOWED (tokens remaining: "
                      << decision.tokens_remaining << ")\n";
        } else {
            std::cout << "REJECTED (retry after approximately "
                      << decision.retry_after.count() << " ms)\n";

            // Demonstrate a client waiting for enough tokens before retrying.
            std::this_thread::sleep_for(decision.retry_after);
            const auto retry = limiter.consume(client_id);
            std::cout << "  Retry: "
                      << (retry.allowed ? "ALLOWED" : "REJECTED") << '\n';
        }
    }

    return 0;
}
