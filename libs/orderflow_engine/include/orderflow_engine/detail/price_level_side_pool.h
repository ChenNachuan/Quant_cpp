//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

#include "orderflow_engine/order.h"
#include "orderflow_engine/price_level.h"

namespace orderflow_engine::detail {

    /**
     * @brief Chunked slab + free-list pool for pointer-stable PriceLevel nodes.
     */
    class PriceLevelPool {
    public:
        static constexpr size_t kBlockSize = 256;

        PriceLevelPool() = default;
        ~PriceLevelPool() = default;

        PriceLevelPool(const PriceLevelPool&) = delete;
        PriceLevelPool& operator=(const PriceLevelPool&) = delete;
        PriceLevelPool(PriceLevelPool&&) = delete;
        PriceLevelPool& operator=(PriceLevelPool&&) = delete;

        [[nodiscard]] PriceLevel* allocate(int64_t price) {
            Slot* slot = pop_free_or_bump();
            return std::construct_at(&slot->level, price);
        }

        void deallocate(PriceLevel* ptr) noexcept {
            if (ptr == nullptr) {
                return;
            }
            std::destroy_at(ptr);
            auto* slot = reinterpret_cast<Slot*>(ptr);
            slot->next_free = free_head_;
            free_head_ = slot;
        }

        void reset() noexcept {
            blocks_.clear();
            free_head_ = nullptr;
            bump_cur_ = nullptr;
            bump_end_ = nullptr;
        }

    private:
        static_assert(std::is_trivially_destructible_v<PriceLevel>,
                      "PriceLevel must be trivially destructible for PriceLevelPool");

        union Slot {
            Slot* next_free;
            PriceLevel level;

            Slot() noexcept {}
            ~Slot() noexcept {}
        };

        Slot* pop_free_or_bump() {
            if (free_head_ != nullptr) {
                Slot* slot = free_head_;
                free_head_ = slot->next_free;
                return slot;
            }
            if (bump_cur_ == bump_end_) {
                auto block = std::make_unique<Slot[]>(kBlockSize);
                bump_cur_ = block.get();
                bump_end_ = bump_cur_ + kBlockSize;
                blocks_.push_back(std::move(block));
            }
            return bump_cur_++;
        }

        std::vector<std::unique_ptr<Slot[]>> blocks_;
        Slot* free_head_ = nullptr;
        Slot* bump_cur_ = nullptr;
        Slot* bump_end_ = nullptr;
    };

    /**
     * @brief Sorted price-index vectors + pointer-stable PriceLevelPool.
     *
     * Preserves Order::level O(1) back-pointer while keeping sorted prices
     * contiguous in memory with best price at back().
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
                return {side_->prices_[idx], *side_->level_ptrs_[idx]};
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
            level_ptrs_.reserve(64);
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
            return level_ptrs_[idx]->total_volume();
        }

        [[nodiscard]] const PriceLevel* find_level(int64_t price) const noexcept {
            const size_t idx = find_index(price);
            if (idx == prices_.size()) {
                return nullptr;
            }
            return level_ptrs_[idx];
        }

        [[nodiscard]] const PriceLevel& at(int64_t price) const {
            const size_t idx = find_index(price);
            if (idx == prices_.size()) {
                throw std::out_of_range("PriceLevelSide::at: price not found");
            }
            return *level_ptrs_[idx];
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
                    return level_ptrs_.back();
                }
                if (is_better(price, prices_.back())) {
                    PriceLevel* lv = pool_.allocate(price);
                    prices_.push_back(price);
                    level_ptrs_.push_back(lv);
                    return lv;
                }
            } else {
                PriceLevel* lv = pool_.allocate(price);
                prices_.push_back(price);
                level_ptrs_.push_back(lv);
                return lv;
            }

            const auto it = std::lower_bound(
                prices_.begin(), prices_.end(), price,
                [](int64_t a, int64_t b) { return is_worse(a, b); });
            const size_t pos = static_cast<size_t>(it - prices_.begin());
            if (it != prices_.end() && *it == price) {
                return level_ptrs_[pos];
            }
            PriceLevel* lv = pool_.allocate(price);
            prices_.insert(it, price);
            level_ptrs_.insert(level_ptrs_.begin() + static_cast<std::ptrdiff_t>(pos), lv);
            return lv;
        }

        void remove_order(Order* order) {
            auto* level = static_cast<PriceLevel*>(order->level);
            level->remove_order(order);
            if (level->is_empty()) {
                erase_by_price(order->price);
                pool_.deallocate(level);
            }
        }

        bool reduce_and_maybe_remove_order(Order* order, int64_t volume) {
            auto* level = static_cast<PriceLevel*>(order->level);
            level->reduce_order(order, volume);
            if (order->volume == 0) {
                level->remove_order(order);
                if (level->is_empty()) {
                    erase_by_price(order->price);
                    pool_.deallocate(level);
                }
                return true;
            }
            return false;
        }

        void reset(int64_t /*new_tick_size*/ = 0) noexcept {
            prices_.clear();
            level_ptrs_.clear();
            pool_.reset();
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

        void erase_by_price(int64_t price) {
            const size_t idx = find_index(price);
            assert(idx < prices_.size());
            if (idx + 1 == prices_.size()) {
                prices_.pop_back();
                level_ptrs_.pop_back();
            } else {
                const auto offset = static_cast<std::ptrdiff_t>(idx);
                prices_.erase(prices_.begin() + offset);
                level_ptrs_.erase(level_ptrs_.begin() + offset);
            }
        }

        // Declared first so it outlives level_ptrs_
        PriceLevelPool pool_;
        std::vector<int64_t> prices_;
        std::vector<PriceLevel*> level_ptrs_;
    };

} // namespace orderflow_engine::detail
