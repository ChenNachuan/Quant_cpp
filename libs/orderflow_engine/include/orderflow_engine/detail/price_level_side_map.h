//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <type_traits>

#include "orderflow_engine/order.h"
#include "orderflow_engine/price_level.h"

namespace orderflow_engine::detail {

    /**
     * @brief Baseline std::map price-level container.
     */
    template <bool IsBid>
    class PriceLevelSide {
    public:
        using MapType = std::map<
            int64_t, PriceLevel, std::conditional_t<IsBid, std::greater<>, std::less<>>>;
        using const_iterator = typename MapType::const_iterator;

        explicit PriceLevelSide(int64_t /*tick_size*/ = 100) {}

        [[nodiscard]] bool empty() const noexcept { return levels_.empty(); }
        [[nodiscard]] size_t size() const noexcept { return levels_.size(); }

        [[nodiscard]] std::optional<int64_t> best_price() const noexcept {
            if (levels_.empty()) {
                return std::nullopt;
            }
            return levels_.begin()->first;
        }

        [[nodiscard]] std::optional<int64_t> volume_at(int64_t price) const {
            const auto it = levels_.find(price);
            if (it == levels_.end()) {
                return std::nullopt;
            }
            return it->second.total_volume();
        }

        [[nodiscard]] const PriceLevel* find_level(int64_t price) const {
            const auto it = levels_.find(price);
            return (it == levels_.end()) ? nullptr : &it->second;
        }

        [[nodiscard]] const PriceLevel& at(int64_t price) const {
            return levels_.at(price);
        }

        [[nodiscard]] const_iterator begin() const noexcept { return levels_.begin(); }
        [[nodiscard]] const_iterator end() const noexcept { return levels_.end(); }

        PriceLevel* get_or_create(int64_t price) {
            return &levels_.try_emplace(price, price).first->second;
        }

        void remove_order(Order* order) {
            auto* level = static_cast<PriceLevel*>(order->level);
            level->remove_order(order);
            if (level->is_empty()) {
                levels_.erase(order->price);
            }
        }

        bool reduce_and_maybe_remove_order(Order* order, int64_t volume) {
            auto* level = static_cast<PriceLevel*>(order->level);
            level->reduce_order(order, volume);
            if (order->volume == 0) {
                level->remove_order(order);
                if (level->is_empty()) {
                    levels_.erase(order->price);
                }
                return true;
            }
            return false;
        }

        void reset(int64_t /*new_tick_size*/ = 0) noexcept {
            levels_.clear();
        }

    private:
        MapType levels_;
    };

} // namespace orderflow_engine::detail
