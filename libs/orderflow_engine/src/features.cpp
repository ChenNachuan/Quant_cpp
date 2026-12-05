#include "orderflow_engine/features.h"

#include <array>
#include <cstddef>
#include <vector>

namespace orderflow_engine {

    namespace {

        struct SideStats {
            int64_t best_price = 0;
            int64_t depth_1 = 0;
            int64_t depth_5 = 0;
            int64_t depth_10 = 0;
            double vwap_5 = 0.0;
            double slope_5 = 0.0;
        };

        [[nodiscard]] double compute_centered_ols_slope(const int64_t* vols, int count) noexcept {
            if (count < 2) {
                return 0.0;
            }
            const double x_bar = static_cast<double>(count + 1) * 0.5;
            double num = 0.0;
            double den = 0.0;
            for (int i = 0; i < count; ++i) {
                const double dx = static_cast<double>(i + 1) - x_bar;
                num += dx * static_cast<double>(vols[i]);
                den += dx * dx;
            }
            return (den > 0.0) ? (num / den) : 0.0;
        }

        template <typename SideType>
        [[nodiscard]] SideStats extract_side_stats(const SideType& side) noexcept {
            SideStats stats;
            std::array<int64_t, 5> top5_vols{};
            double price_vol_sum_5 = 0.0;
            int top5_count = 0;
            int level_idx = 0;

            for (const auto& [price, level] : side) {
                if (level_idx >= 10) {
                    break;
                }
                const int64_t vol = level.total_volume();
                if (level_idx == 0) {
                    stats.best_price = price;
                    stats.depth_1 = vol;
                }
                if (level_idx < 5) {
                    stats.depth_5 += vol;
                    price_vol_sum_5 += static_cast<double>(price) * static_cast<double>(vol);
                    top5_vols[static_cast<size_t>(top5_count)] = vol;
                    ++top5_count;
                }
                stats.depth_10 += vol;
                ++level_idx;
            }

            if (stats.depth_5 > 0) {
                stats.vwap_5 = price_vol_sum_5 / static_cast<double>(stats.depth_5);
            }
            stats.slope_5 = compute_centered_ols_slope(top5_vols.data(), top5_count);
            return stats;
        }

        [[nodiscard]] double compute_imbalance(int64_t bid_depth, int64_t ask_depth) noexcept {
            const int64_t denom = bid_depth + ask_depth;
            if (denom <= 0) {
                return 0.0;
            }
            return static_cast<double>(bid_depth - ask_depth) / static_cast<double>(denom);
        }

        template <typename SideType>
        [[nodiscard]] int64_t sum_depth_impl(const SideType& side, int max_levels) noexcept {
            if (max_levels <= 0) {
                return 0;
            }
            int64_t total = 0;
            int count = 0;
            for (const auto& [price, level] : side) {
                (void)price;
                if (count >= max_levels) {
                    break;
                }
                total += level.total_volume();
                ++count;
            }
            return total;
        }

        template <typename SideType>
        [[nodiscard]] double vwap_impl(const SideType& side, int max_levels) noexcept {
            if (max_levels <= 0) {
                return 0.0;
            }
            int64_t total_vol = 0;
            double price_vol_sum = 0.0;
            int count = 0;
            for (const auto& [price, level] : side) {
                if (count >= max_levels) {
                    break;
                }
                const int64_t vol = level.total_volume();
                total_vol += vol;
                price_vol_sum += static_cast<double>(price) * static_cast<double>(vol);
                ++count;
            }
            return (total_vol > 0) ? (price_vol_sum / static_cast<double>(total_vol)) : 0.0;
        }

        template <typename SideType>
        [[nodiscard]] double depth_slope_impl(const SideType& side, int max_levels) noexcept {
            if (max_levels < 2) {
                return 0.0;
            }
            if (max_levels <= 16) {
                std::array<int64_t, 16> vols{};
                int count = 0;
                for (const auto& [price, level] : side) {
                    (void)price;
                    if (count >= max_levels) {
                        break;
                    }
                    vols[static_cast<size_t>(count)] = level.total_volume();
                    ++count;
                }
                return compute_centered_ols_slope(vols.data(), count);
            }

            std::vector<int64_t> vols;
            vols.reserve(static_cast<size_t>(max_levels));
            for (const auto& [price, level] : side) {
                (void)price;
                if (static_cast<int>(vols.size()) >= max_levels) {
                    break;
                }
                vols.push_back(level.total_volume());
            }
            return compute_centered_ols_slope(vols.data(), static_cast<int>(vols.size()));
        }

    } // namespace

    BookSnapshot FeatureExtractor::extract(
        const OrderBook& book, uint64_t ts, uint64_t seq) noexcept {
        BookSnapshot snap;
        snap.timestamp = ts;
        snap.seq = seq;

        const SideStats bid_stats = extract_side_stats(*book.bid());
        const SideStats ask_stats = extract_side_stats(*book.ask());

        snap.best_bid = bid_stats.best_price;
        snap.best_ask = ask_stats.best_price;
        if (snap.best_bid > 0 && snap.best_ask > 0) {
            snap.mid_price = static_cast<double>(snap.best_bid + snap.best_ask) * 0.5;
            snap.spread = snap.best_ask - snap.best_bid;
        }

        snap.bid_depth_1 = bid_stats.depth_1;
        snap.ask_depth_1 = ask_stats.depth_1;
        snap.bid_depth_5 = bid_stats.depth_5;
        snap.ask_depth_5 = ask_stats.depth_5;
        snap.bid_depth_10 = bid_stats.depth_10;
        snap.ask_depth_10 = ask_stats.depth_10;

        snap.imbalance_1 = compute_imbalance(snap.bid_depth_1, snap.ask_depth_1);
        snap.imbalance_5 = compute_imbalance(snap.bid_depth_5, snap.ask_depth_5);
        snap.imbalance_10 = compute_imbalance(snap.bid_depth_10, snap.ask_depth_10);

        snap.bid_levels = static_cast<int32_t>(book.bid_level_count());
        snap.ask_levels = static_cast<int32_t>(book.ask_level_count());

        snap.bid_vwap_5 = bid_stats.vwap_5;
        snap.ask_vwap_5 = ask_stats.vwap_5;
        snap.slope_bid_5 = bid_stats.slope_5;
        snap.slope_ask_5 = ask_stats.slope_5;

        return snap;
    }

    int64_t FeatureExtractor::sum_depth(const OrderBook::BidSide& side, int max_levels) noexcept {
        return sum_depth_impl(side, max_levels);
    }

    int64_t FeatureExtractor::sum_depth(const OrderBook::AskSide& side, int max_levels) noexcept {
        return sum_depth_impl(side, max_levels);
    }

    double FeatureExtractor::vwap(const OrderBook::BidSide& side, int max_levels) noexcept {
        return vwap_impl(side, max_levels);
    }

    double FeatureExtractor::vwap(const OrderBook::AskSide& side, int max_levels) noexcept {
        return vwap_impl(side, max_levels);
    }

    double FeatureExtractor::depth_slope(const OrderBook::BidSide& side, int max_levels) noexcept {
        return depth_slope_impl(side, max_levels);
    }

    double FeatureExtractor::depth_slope(const OrderBook::AskSide& side, int max_levels) noexcept {
        return depth_slope_impl(side, max_levels);
    }

} // namespace orderflow_engine
