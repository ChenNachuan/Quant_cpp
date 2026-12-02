//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "orderflow_engine/order.h"
#include "orderflow_engine/price_level.h"

namespace orderflow_engine::detail {

    /**
     * @brief Direct price-tick array + 2-level 64-bit bitset with std::map overflow fallback.
     *
     * Lazy-anchors a contiguous 8192-tick window (default tick = 100 for 0.01 RMB stocks,
     * configurable to 10 for 0.001 RMB ETFs) centered on the first inserted price.
     * Out-of-window or non-aligned prices transparently fall back to overflow_.
     */
    template <bool IsBid>
    class PriceLevelSide {
    public:
        static constexpr int64_t kDefaultTickSize = 100;
        static constexpr size_t kWindowTicks = 8192;
        static constexpr size_t kBitmapWords = kWindowTicks / 64; // 128
        static constexpr size_t kSummaryWords = kBitmapWords / 64; // 2

        using OverflowMap = std::map<
            int64_t, PriceLevel, std::conditional_t<IsBid, std::greater<>, std::less<>>>;
        using value_type = std::pair<int64_t, const PriceLevel&>;

        class const_iterator {
        public:
            using difference_type = std::ptrdiff_t;
            using value_type = std::pair<int64_t, const PriceLevel&>;

            const_iterator() = default;

            static const_iterator make_begin(const PriceLevelSide* side) noexcept {
                const_iterator it;
                it.side_ = side;
                it.win_idx_ = side->best_idx_;
                it.ov_it_ = side->overflow_.begin();
                it.pick_source();
                return it;
            }

            static const_iterator make_end(const PriceLevelSide* side) noexcept {
                const_iterator it;
                it.side_ = side;
                it.win_idx_ = -1;
                it.ov_it_ = side->overflow_.end();
                it.cur_from_win_ = false;
                return it;
            }

            value_type operator*() const noexcept {
                if (cur_from_win_) {
                    const int64_t price = side_->index_to_price(static_cast<size_t>(win_idx_));
                    return {price, side_->levels_[static_cast<size_t>(win_idx_)]};
                }
                return {ov_it_->first, ov_it_->second};
            }

            const_iterator& operator++() noexcept {
                if (cur_from_win_) {
                    win_idx_ = side_->next_active_idx(win_idx_);
                } else {
                    ++ov_it_;
                }
                pick_source();
                return *this;
            }

            const_iterator operator++(int) noexcept {
                const_iterator tmp = *this;
                ++(*this);
                return tmp;
            }

            bool operator==(const const_iterator& other) const noexcept {
                return side_ == other.side_ &&
                       win_idx_ == other.win_idx_ &&
                       ov_it_ == other.ov_it_;
            }

            bool operator!=(const const_iterator& other) const noexcept {
                return !(*this == other);
            }

        private:
            void pick_source() noexcept {
                const bool has_win = (win_idx_ >= 0);
                const bool has_ov = (ov_it_ != side_->overflow_.end());
                if (has_win && !has_ov) {
                    cur_from_win_ = true;
                } else if (!has_win) {
                    cur_from_win_ = false;
                } else {
                    const int64_t win_p = side_->index_to_price(static_cast<size_t>(win_idx_));
                    cur_from_win_ = is_better(win_p, ov_it_->first);
                }
            }

            const PriceLevelSide* side_ = nullptr;
            int32_t win_idx_ = -1;
            typename OverflowMap::const_iterator ov_it_{};
            bool cur_from_win_ = false;
        };

        explicit PriceLevelSide(int64_t tick_size = kDefaultTickSize)
            : tick_size_(tick_size > 0 ? tick_size : kDefaultTickSize) {
            bitmap_.fill(0);
            summary_.fill(0);
        }

        [[nodiscard]] int64_t tick_size() const noexcept { return tick_size_; }

        [[nodiscard]] bool empty() const noexcept {
            return in_window_count_ == 0 && overflow_.empty();
        }

        [[nodiscard]] size_t size() const noexcept {
            return in_window_count_ + overflow_.size();
        }

        [[nodiscard]] std::optional<int64_t> best_price() const noexcept {
            if (best_idx_ >= 0) {
                const int64_t win_best = index_to_price(static_cast<size_t>(best_idx_));
                if (overflow_.empty()) [[likely]] {
                    return win_best;
                }
                const int64_t ov_best = overflow_.begin()->first;
                return is_better(win_best, ov_best) ? win_best : ov_best;
            }
            if (!overflow_.empty()) {
                return overflow_.begin()->first;
            }
            return std::nullopt;
        }

        [[nodiscard]] std::optional<int64_t> volume_at(int64_t price) const noexcept {
            if (const PriceLevel* lv = find_level(price)) {
                return lv->total_volume();
            }
            return std::nullopt;
        }

        [[nodiscard]] const PriceLevel* find_level(int64_t price) const noexcept {
            if (anchored_) {
                if (const auto idx = try_price_to_index(price)) {
                    if (test_bit(*idx)) {
                        return &levels_[*idx];
                    }
                    return nullptr;
                }
            }
            if (overflow_.empty()) [[likely]] {
                return nullptr;
            }
            const auto it = overflow_.find(price);
            return (it == overflow_.end()) ? nullptr : &it->second;
        }

        [[nodiscard]] const PriceLevel& at(int64_t price) const {
            if (const PriceLevel* lv = find_level(price)) {
                return *lv;
            }
            throw std::out_of_range("PriceLevelSide::at: price not found");
        }

        [[nodiscard]] const_iterator begin() const noexcept {
            return const_iterator::make_begin(this);
        }

        [[nodiscard]] const_iterator end() const noexcept {
            return const_iterator::make_end(this);
        }

        PriceLevel* get_or_create(int64_t price) {
            if (!anchored_) [[unlikely]] {
                if (price % tick_size_ == 0) {
                    anchor_at(price);
                }
            }
            if (anchored_) [[likely]] {
                if (const auto idx = try_price_to_index(price)) {
                    PriceLevel* lv = &levels_[*idx];
                    if (!test_bit(*idx)) {
                        *lv = PriceLevel(price);
                        set_bit(*idx);
                        ++in_window_count_;
                    }
                    return lv;
                }
            }
            return &overflow_.try_emplace(price, price).first->second;
        }

        void remove_order(Order* order) {
            auto* level = static_cast<PriceLevel*>(order->level);
            level->remove_order(order);
            if (level->is_empty()) {
                erase_empty_level(level, order->price);
            }
        }

        bool reduce_and_maybe_remove_order(Order* order, int64_t volume) {
            auto* level = static_cast<PriceLevel*>(order->level);
            level->reduce_order(order, volume);
            if (order->volume == 0) {
                level->remove_order(order);
                if (level->is_empty()) {
                    erase_empty_level(level, order->price);
                }
                return true;
            }
            return false;
        }

        void reset(int64_t new_tick_size = 0) noexcept {
            for (size_t sw = 0; sw < kSummaryWords; ++sw) {
                uint64_t sm = summary_[sw];
                while (sm != 0) {
                    const unsigned sb = static_cast<unsigned>(std::countr_zero(sm));
                    bitmap_[sw * 64 + sb] = 0;
                    sm &= sm - 1;
                }
                summary_[sw] = 0;
            }
            overflow_.clear();
            in_window_count_ = 0;
            best_idx_ = -1;
            anchored_ = false;
            if (new_tick_size > 0) {
                tick_size_ = new_tick_size;
            }
        }

    private:
        static constexpr bool is_better(int64_t a, int64_t b) noexcept {
            if constexpr (IsBid) {
                return a > b;
            } else {
                return a < b;
            }
        }

        void anchor_at(int64_t center_price) {
            base_price_ = center_price - static_cast<int64_t>(kWindowTicks / 2) * tick_size_;
            if (levels_.size() < kWindowTicks) {
                levels_.resize(kWindowTicks);
            }
            anchored_ = true;
        }

        [[nodiscard]] int64_t index_to_price(size_t idx) const noexcept {
            return base_price_ + static_cast<int64_t>(idx) * tick_size_;
        }

        [[nodiscard]] std::optional<size_t> try_price_to_index(int64_t price) const noexcept {
            const int64_t delta = price - base_price_;
            if (delta < 0 || (delta % tick_size_) != 0) {
                return std::nullopt;
            }
            const int64_t tick = delta / tick_size_;
            if (tick >= static_cast<int64_t>(kWindowTicks)) {
                return std::nullopt;
            }
            return static_cast<size_t>(tick);
        }

        [[nodiscard]] bool test_bit(size_t idx) const noexcept {
            return (bitmap_[idx >> 6] & (uint64_t{1} << (idx & 63))) != 0;
        }

        void set_bit(size_t idx) noexcept {
            const size_t w = idx >> 6;
            bitmap_[w] |= (uint64_t{1} << (idx & 63));
            summary_[w >> 6] |= (uint64_t{1} << (w & 63));
            const int32_t sidx = static_cast<int32_t>(idx);
            if (best_idx_ < 0 || (IsBid ? (sidx > best_idx_) : (sidx < best_idx_))) {
                best_idx_ = sidx;
            }
        }

        void clear_bit(size_t idx) noexcept {
            const size_t w = idx >> 6;
            bitmap_[w] &= ~(uint64_t{1} << (idx & 63));
            if (bitmap_[w] == 0) {
                summary_[w >> 6] &= ~(uint64_t{1} << (w & 63));
            }
            if (static_cast<int32_t>(idx) == best_idx_) {
                best_idx_ = find_best_idx();
            }
        }

        [[nodiscard]] int32_t find_best_idx() const noexcept {
            if constexpr (IsBid) {
                for (int sw = static_cast<int>(kSummaryWords) - 1; sw >= 0; --sw) {
                    const uint64_t sm = summary_[static_cast<size_t>(sw)];
                    if (sm != 0) {
                        const int sb = 63 - std::countl_zero(sm);
                        const size_t w = static_cast<size_t>(sw * 64 + sb);
                        const int bit = 63 - std::countl_zero(bitmap_[w]);
                        return static_cast<int32_t>(w * 64 + static_cast<size_t>(bit));
                    }
                }
            } else {
                for (size_t sw = 0; sw < kSummaryWords; ++sw) {
                    const uint64_t sm = summary_[sw];
                    if (sm != 0) {
                        const int sb = std::countr_zero(sm);
                        const size_t w = sw * 64 + static_cast<size_t>(sb);
                        const int bit = std::countr_zero(bitmap_[w]);
                        return static_cast<int32_t>(w * 64 + static_cast<size_t>(bit));
                    }
                }
            }
            return -1;
        }

        [[nodiscard]] int32_t next_active_idx(int32_t cur) const noexcept {
            const size_t idx = static_cast<size_t>(cur);
            const size_t w = idx >> 6;
            const unsigned bit = static_cast<unsigned>(idx & 63);

            if constexpr (IsBid) {
                const uint64_t mask = (bit == 0) ? 0ULL : ((uint64_t{1} << bit) - 1);
                const uint64_t rem = bitmap_[w] & mask;
                if (rem != 0) {
                    const int nb = 63 - std::countl_zero(rem);
                    return static_cast<int32_t>(w * 64 + static_cast<size_t>(nb));
                }
                const size_t sw = w >> 6;
                const unsigned sb = static_cast<unsigned>(w & 63);
                const uint64_t sm_mask = (sb == 0) ? 0ULL : ((uint64_t{1} << sb) - 1);
                const uint64_t sm_rem = summary_[sw] & sm_mask;
                if (sm_rem != 0) {
                    const int nsb = 63 - std::countl_zero(sm_rem);
                    const size_t nw = sw * 64 + static_cast<size_t>(nsb);
                    const int nb = 63 - std::countl_zero(bitmap_[nw]);
                    return static_cast<int32_t>(nw * 64 + static_cast<size_t>(nb));
                }
                for (int s = static_cast<int>(sw) - 1; s >= 0; --s) {
                    const uint64_t sm = summary_[static_cast<size_t>(s)];
                    if (sm != 0) {
                        const int nsb = 63 - std::countl_zero(sm);
                        const size_t nw = static_cast<size_t>(s) * 64 + static_cast<size_t>(nsb);
                        const int nb = 63 - std::countl_zero(bitmap_[nw]);
                        return static_cast<int32_t>(nw * 64 + static_cast<size_t>(nb));
                    }
                }
            } else {
                const uint64_t mask = (bit == 63) ? 0ULL : (~uint64_t{0} << (bit + 1));
                const uint64_t rem = bitmap_[w] & mask;
                if (rem != 0) {
                    const int nb = std::countr_zero(rem);
                    return static_cast<int32_t>(w * 64 + static_cast<size_t>(nb));
                }
                const size_t sw = w >> 6;
                const unsigned sb = static_cast<unsigned>(w & 63);
                const uint64_t sm_mask = (sb == 63) ? 0ULL : (~uint64_t{0} << (sb + 1));
                const uint64_t sm_rem = summary_[sw] & sm_mask;
                if (sm_rem != 0) {
                    const int nsb = std::countr_zero(sm_rem);
                    const size_t nw = sw * 64 + static_cast<size_t>(nsb);
                    const int nb = std::countr_zero(bitmap_[nw]);
                    return static_cast<int32_t>(nw * 64 + static_cast<size_t>(nb));
                }
                for (size_t s = sw + 1; s < kSummaryWords; ++s) {
                    const uint64_t sm = summary_[s];
                    if (sm != 0) {
                        const int nsb = std::countr_zero(sm);
                        const size_t nw = s * 64 + static_cast<size_t>(nsb);
                        const int nb = std::countr_zero(bitmap_[nw]);
                        return static_cast<int32_t>(nw * 64 + static_cast<size_t>(nb));
                    }
                }
            }
            return -1;
        }

        void erase_empty_level(PriceLevel* level, int64_t price) {
            if (anchored_ &&
                level >= levels_.data() &&
                level < levels_.data() + levels_.size()) [[likely]] {
                const size_t idx = static_cast<size_t>(level - levels_.data());
                clear_bit(idx);
                --in_window_count_;
            } else {
                overflow_.erase(price);
            }
        }

        bool anchored_ = false;
        int64_t tick_size_ = kDefaultTickSize;
        int64_t base_price_ = 0;
        int32_t best_idx_ = -1;
        size_t in_window_count_ = 0;
        std::vector<PriceLevel> levels_;
        std::array<uint64_t, kBitmapWords> bitmap_{};
        std::array<uint64_t, kSummaryWords> summary_{};
        OverflowMap overflow_;
    };

} // namespace orderflow_engine::detail
