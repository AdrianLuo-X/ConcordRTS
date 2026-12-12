#include <atomic>
#include <bit>
#include <cfenv>
#include <climits>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <thread>

#if !defined(__linux__) || !defined(__x86_64__) || !defined(__SSE2__) || defined(__AVX__)
#error "This check requires the generic Linux x86-64 SSE2 target"
#endif

static_assert(CHAR_BIT == 8 && sizeof(long) == 8 && sizeof(void*) == 8);
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

int main() {
    // (1 + 2^-27)(1 - 2^-27) rounds to 1 before the subtraction.
    volatile double x = 1.0 + 0x1p-27;
    volatile double y = 1.0 - 0x1p-27;
    const double separate = x * y - 1.0;
    const double fused = std::fma(x, y, -1.0);
    if (std::fegetround() != FE_TONEAREST || separate != 0.0 || fused != -0x1p-54) {
        std::cerr << "Unexpected rounding or contraction: " << std::hexfloat
                  << separate << " vs " << fused << '\n';
        return 1;
    }

    std::atomic<std::uint64_t> counter{0};
    constexpr unsigned iterations = 4096;
    const auto worker = [&counter] {
        for (unsigned i = 0; i < iterations; ++i) {
            counter.fetch_add(1, std::memory_order_relaxed);
        }
    };
    {
        std::jthread first(worker);
        std::jthread second(worker);
    }
    if (!counter.is_lock_free() || counter.load() != 2 * iterations) {
        std::cerr << "Unexpected 64-bit atomic behavior\n";
        return 1;
    }
    std::cout << "Linux x86-64 LP64 little-endian SSE2, floating point and "
              << counter.load() << " atomic increments passed\n";
}
