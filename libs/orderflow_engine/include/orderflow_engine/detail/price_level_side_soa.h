//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "orderflow_engine/order.h"
#include "orderflow_engine/price_level.h"

namespace orderflow_engine::detail {

    /**
     * @brief Sorted Structure-of-Arrays price-level container with best price at back().
     *
     * Bid side stores prices ascending (best_bid at back());
     * Ask side stores prices descending (best_ask at back()).
     */
    template <bool IsBid>
    class PriceLevelSide {
    public:
        using value_type = std::pair<int64_t, const PriceLevel&>;

        class const_iterator {
        public:
            using difference_type = std::ptrdiff_t;
            using value_type = std::pair<int64_t, const PriceLevel&>;

            const_iterator() = default;
            const_iterator(const PriceLevelSide* side, size_t rev_idx) noexcept
                : side_(side), rev_idx_(rev_idx) {}

            value_type operator*() const noexcept {
                const size_t idx = side_->prices_.size() - 1 - rev_idx_;
                return {side_->prices_[idx], side_->levels_[idx]};
            }

            const_iterator& operator++() noexcept {
                ++rev_idx_;
                return *this;
            }

            const_iterator operator++(int) noexcept {
                const_iterator tmp = *this;
                ++(*this);
                return tmp;
            }

            bool operator==(const const_iterator& other) const noexcept {
                return side_ == other.side_ && rev_idx_ == other.rev_idx_;
            }

            bool operator!=(const const_iterator& other) const noexcept {
                return !(*this == other);
            }

        private:
            const PriceLevelSide* side_ = nullptr;
            size_t rev_idx_ = 0;
        };

        explicit PriceLevelSide(int64_t /*tick_size*/ = 100) {
            prices_.reserve(64);
            levels_.reserve(64);
        }

        [[nodiscard]] bool empty() const noexcept { return prices_.empty(); }
        [[nodiscard]] size_t size() const noexcept { return prices_.size(); }

        [[nodiscard]] std::optional<int64_t> best_price() const noexcept {
            if (prices_.empty()) {
                return std::nullopt;
            }
            return prices_.back();
        }

        [[nodiscard]] std::optional<int64_t> volume_at(int64_t price) const noexcept {
            const size_t idx = find_index(price);
            if (idx == prices_.size()) {
                return std::nullopt;
            }
            return levels_[idx].total_volume();
        }

        [[nodiscard]] const PriceLevel* find_level(int64_t price) const noexcept {
            const size_t idx = find_index(price);
            if (idx == prices_.size()) {
                return nullptr;
            }
            return &levels_[idx];
        }

        [[nodiscard]] const PriceLevel& at(int64_t price) const {
            const size_t idx = find_index(price);
            if (idx == prices_.size()) {
                throw std::out_of_range("PriceLevelSide::at: price not found");
            }
            return levels_[idx];
        }

        [[nodiscard]] const_iterator begin() const noexcept {
            return const_iterator(this, 0);
        }

        [[nodiscard]] const_iterator end() const noexcept {
            return const_iterator(this, prices_.size());
        }

        PriceLevel* get_or_create(int64_t price) {
            if (!prices_.empty()) {
                if (prices_.back() == price) {
                    return &levels_.back();
                }
                if (is_better(price, prices_.back())) {
                    prices_.push_back(price);
                    levels_.emplace_back(price);
                    return &levels_.back();
                }
            } else {
                prices_.push_back(price);
                levels_.emplace_back(price);
                return &levels_.back();
            }

            const auto it = std::lower_bound(
                prices_.begin(), prices_.end(), price,
                [](int64_t a, int64_t b) { return is_worse(a, b); });
            const size_t pos = static_cast<size_t>(it - prices_.begin());
            if (it != prices_.end() && *it == price) {
                return &levels_[pos];
            }
            prices_.insert(it, price);
            levels_.insert(levels_.begin() + static_cast<std::ptrdiff_t>(pos), PriceLevel(price));
            return &levels_[pos];
        }

        void remove_order(Order* order) {
            const size_t idx = find_index(order->price);
            assert(idx < prices_.size());
            levels_[idx].remove_order(order);
            if (levels_[idx].is_empty()) {
                erase_at(idx);
            }
        }

        bool reduce_and_maybe_remove_order(Order* order, int64_t volume) {
            const size_t idx = find_index(order->price);
            assert(idx < prices_.size());
            levels_[idx].reduce_order(order, volume);
            if (order->volume == 0) {
                levels_[idx].remove_order(order);
                if (levels_[idx].is_empty()) {
                    erase_at(idx);
                }
                return true;
            }
            return false;
        }

        void reset(int64_t /*new_tick_size*/ = 0) noexcept {
            prices_.clear();
            levels_.clear();
        }

    private:
        static constexpr size_t kNearBestScan = 8;

        static constexpr bool is_worse(int64_t a, int64_t b) noexcept {
            if constexpr (IsBid) {
                return a < b;
            } else {
                return a > b;
            }
        }

        static constexpr bool is_better(int64_t a, int64_t b) noexcept {
            if constexpr (IsBid) {
                return a > b;
            } else {
                return a < b;
            }
        }

        [[nodiscard]] size_t find_index(int64_t price) const noexcept {
            const size_t n = prices_.size();
            if (n == 0) {
                return 0;
            }
            const size_t scan_start = (n > kNearBestScan) ? (n - kNearBestScan) : 0;
            for (size_t i = n; i > scan_start; --i) {
                const int64_t p = prices_[i - 1];
                if (p == price) {
                    return i - 1;
                }
                if (is_better(price, p)) {
                    return n;
                }
            }
            if (scan_start == 0) {
                return n;
            }
            const auto it = std::lower_bound(
                prices_.begin(),
                prices_.begin() + static_cast<std::ptrdiff_t>(scan_start),
                price,
                [](int64_t a, int64_t b) { return is_worse(a, b); });
            if (it != prices_.begin() + static_cast<std::ptrdiff_t>(scan_start) && *it == price) {
                return static_cast<size_t>(it - prices_.begin());
            }
            return n;
        }

        void erase_at(size_t idx) {
            if (idx + 1 == prices_.size()) {
                prices_.pop_back();
                levels_.pop_back();
            } else {
                const auto offset = static_cast<std::ptrdiff_t>(idx);
                prices_.erase(prices_.begin() + offset);
                levels_.erase(levels_.begin() + offset);
            }
        }

        std::vector<int64_t> prices_;
        std::vector<PriceLevel> levels_;
    };

} // namespace orderflow_engine::detail
