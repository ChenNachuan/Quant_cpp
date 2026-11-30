//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <cstddef>
#include <memory>
#include <type_traits>
#include <vector>

#include "orderflow_engine/order.h"

namespace orderflow_engine {

    /**
     * @brief Chunked slab + intrusive free-list object pool for Order nodes.
     *
     * Allocates fixed-size contiguous blocks of Slots so that existing Order*
     * pointers remain valid across pool growth, while reusing freed slots in
     * O(1) LIFO order.
     */
    class OrderPool {
    public:
        static constexpr size_t kDefaultBlockSize = 4096;

        explicit OrderPool(size_t block_size = kDefaultBlockSize) noexcept
            : block_size_(block_size == 0 ? kDefaultBlockSize : block_size) {}

        ~OrderPool() = default;

        OrderPool(const OrderPool&) = delete;
        OrderPool& operator=(const OrderPool&) = delete;
        OrderPool(OrderPool&&) = delete;
        OrderPool& operator=(OrderPool&&) = delete;

        /**
         * @brief Allocate and construct an Order initialized from @p init.
         */
        [[nodiscard]] Order* allocate(const Order& init) {
            Slot* slot = pop_free_or_bump();
            ++active_count_;
            return std::construct_at(&slot->order, init);
        }

        /**
         * @brief Destroy @p ptr and return its slot to the free-list.
         */
        void deallocate(Order* ptr) noexcept {
            if (ptr == nullptr) {
                return;
            }
            std::destroy_at(ptr);
            auto* slot = reinterpret_cast<Slot*>(ptr);
            slot->next_free = free_head_;
            free_head_ = slot;
            --active_count_;
        }

        /**
         * @brief Release all allocated blocks and reset pool state.
         */
        void reset() noexcept {
            blocks_.clear();
            free_head_ = nullptr;
            bump_cur_ = nullptr;
            bump_end_ = nullptr;
            active_count_ = 0;
        }

        [[nodiscard]] size_t active_count() const noexcept { return active_count_; }
        [[nodiscard]] size_t block_count() const noexcept { return blocks_.size(); }
        [[nodiscard]] size_t capacity() const noexcept { return blocks_.size() * block_size_; }

    private:
        static_assert(std::is_trivially_destructible_v<Order>,
                      "Order must be trivially destructible for OrderPool");

        union Slot {
            Slot* next_free;
            Order order;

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
                auto block = std::make_unique<Slot[]>(block_size_);
                bump_cur_ = block.get();
                bump_end_ = bump_cur_ + block_size_;
                blocks_.push_back(std::move(block));
            }
            return bump_cur_++;
        }

        size_t block_size_ = kDefaultBlockSize;
        std::vector<std::unique_ptr<Slot[]>> blocks_;
        Slot* free_head_ = nullptr;
        Slot* bump_cur_ = nullptr;
        Slot* bump_end_ = nullptr;
        size_t active_count_ = 0;
    };

} // namespace orderflow_engine
