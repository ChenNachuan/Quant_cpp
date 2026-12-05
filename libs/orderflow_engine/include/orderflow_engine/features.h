#pragma once

#include <cstdint>
#include <type_traits>
#include "orderflow_engine/order_book.h"

namespace orderflow_engine {

    /**
     * @brief 19-dimensional LOB microstructure snapshot (160B zero-padding POD).
     *
     * Sentinel convention:
     * - best_bid == 0 / best_ask == 0 indicates an empty bid / ask side.
     * - mid_price == 0.0 and spread == 0 indicate an empty or one-sided book.
     *
     * Physical field layout is locked to 160 bytes; do not reorder fields.
     */
    struct BookSnapshot {
        // Identifiers (2)
        uint64_t timestamp = 0;
        uint64_t seq = 0;

        // Top-of-book prices (1-4)
        int64_t best_bid = 0;
        int64_t best_ask = 0;
        double mid_price = 0.0;
        int64_t spread = 0;

        // Depth features (5-10)
        int64_t bid_depth_1 = 0;
        int64_t ask_depth_1 = 0;
        int64_t bid_depth_5 = 0;
        int64_t ask_depth_5 = 0;
        int64_t bid_depth_10 = 0;
        int64_t ask_depth_10 = 0;

        // Order book imbalance (11-13), range [-1.0, 1.0]
        double imbalance_1 = 0.0;
        double imbalance_5 = 0.0;
        double imbalance_10 = 0.0;

        // Level counts (14-15), packed as adjacent 4-byte integers
        int32_t bid_levels = 0;
        int32_t ask_levels = 0;

        // Top-5 VWAP and OLS depth slope (16-19)
        double bid_vwap_5 = 0.0;
        double ask_vwap_5 = 0.0;
        double slope_bid_5 = 0.0;
        double slope_ask_5 = 0.0;
    };

    static_assert(std::is_trivially_copyable_v<BookSnapshot>);
    static_assert(std::is_standard_layout_v<BookSnapshot>);
    static_assert(sizeof(BookSnapshot) == 160);

    class FeatureExtractor {
    public:
        static constexpr uint64_t kOpenAuctionEndNs = 93'000'000ULL * 1'000'000ULL;
        static constexpr uint64_t kCloseAuctionStartNs = 145'700'000ULL * 1'000'000ULL;

        FeatureExtractor() = delete;

        [[nodiscard]] static BookSnapshot extract(
            const OrderBook& book, uint64_t ts, uint64_t seq) noexcept;

        [[nodiscard]] static int64_t sum_depth(const OrderBook::BidSide& side, int max_levels) noexcept;
        [[nodiscard]] static int64_t sum_depth(const OrderBook::AskSide& side, int max_levels) noexcept;

        [[nodiscard]] static double vwap(const OrderBook::BidSide& side, int max_levels) noexcept;
        [[nodiscard]] static double vwap(const OrderBook::AskSide& side, int max_levels) noexcept;

        [[nodiscard]] static double depth_slope(const OrderBook::BidSide& side, int max_levels) noexcept;
        [[nodiscard]] static double depth_slope(const OrderBook::AskSide& side, int max_levels) noexcept;

        /**
         * @brief Convert HHMMSSmmm * 1e6 intraday nanoseconds to milliseconds since midnight.
         */
        [[nodiscard]] static constexpr uint64_t timestamp_ns_to_day_ms(uint64_t ts_ns) noexcept {
            const uint64_t hhmmssmmm = ts_ns / 1'000'000ULL;
            const uint64_t ms = hhmmssmmm % 1000ULL;
            const uint64_t hhmmss = hhmmssmmm / 1000ULL;
            const uint64_t sec = hhmmss % 100ULL;
            const uint64_t hhmm = hhmmss / 100ULL;
            const uint64_t min = hhmm % 100ULL;
            const uint64_t hour = hhmm / 100ULL;
            return ((hour * 60ULL + min) * 60ULL + sec) * 1000ULL + ms;
        }
    };

} // namespace orderflow_engine
