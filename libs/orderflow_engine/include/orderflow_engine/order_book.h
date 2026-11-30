//
// Created by Chen Nachuan on 2026/11/19.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include "orderflow_engine/detail/hash_map.h"
#include "orderflow_engine/detail/price_level_side.h"
#include "orderflow_engine/order_pool.h"
#include "orderflow_engine/price_level.h"
#include "orderflow_engine/types.h"

namespace orderflow_engine {
    class OrderBook {
    public:
        using AskSide = detail::PriceLevelSide<false>;
        using BidSide = detail::PriceLevelSide<true>;

        static constexpr size_t kDefaultInitialCapacity = 4096;
        static constexpr int64_t kDefaultTickSize = 100;

        // 构造和析构函数
        explicit OrderBook(size_t initial_capacity = kDefaultInitialCapacity,
                           int64_t tick_size = kDefaultTickSize);
        ~OrderBook() = default;

        //禁用拷贝
        OrderBook(const OrderBook&) = delete;            // 禁止用别的 OrderBook 复制造出新的
        OrderBook& operator=(const OrderBook&) = delete; // 禁止用 = 把一个 OrderBook 复制给另一个

        // 唯一的操作入口 apply 函数
        void apply(const Event& event);

        // 重置订单簿状态，便于跨标的/跨交易日复用实例（可同时更新 tick_size，0 表示保持不变）
        void reset(int64_t tick_size = 0);

        // 查询最优买卖价
        [[nodiscard]] std::optional<int64_t> best_ask() const;
        [[nodiscard]] std::optional<int64_t> best_bid() const;

        // 查询对应价位的 volume
        [[nodiscard]] std::optional<int64_t> ask_volume_at(int64_t price) const;
        [[nodiscard]] std::optional<int64_t> bid_volume_at(int64_t price) const;

        // 返回对应 ask 和 bid 的对应指针
        [[nodiscard]] const AskSide* ask() const { return &ask_; }
        [[nodiscard]] const BidSide* bid() const { return &bid_; }

        [[nodiscard]] const Order* get_order(uint64_t order_id) const;

        // 获得订单数，ask 和 bid 的 price 数
        [[nodiscard]] size_t order_count() const { return order_index_.size(); }
        [[nodiscard]] size_t bid_level_count() const { return bid_.size(); }
        [[nodiscard]] size_t ask_level_count() const { return ask_.size(); }

        // 访问状态变量
        [[nodiscard]] bool is_good() const { return is_good_; }
        [[nodiscard]] int64_t ob_state() const { return ob_state_; }
        [[nodiscard]] bool in_batch_auction() const { return in_batch_auction_; }
        [[nodiscard]] static constexpr std::string_view hash_map_backend() noexcept {
            return detail::hash_map_backend_name();
        }
        [[nodiscard]] static constexpr std::string_view price_level_backend() noexcept {
            return detail::price_level_backend_name();
        }

    private:
        void on_add(const Event& event);
        void on_cancel(const Event& event);
        void on_execute(const Event& event);

        // Order 对象池：必须声明在持有 Order* 的容器之前，保证最后析构
        OrderPool order_pool_;

        // 买卖两侧价位表
        AskSide ask_;
        BidSide bid_;

        // 全局订单索引
        detail::FlatHashMap<uint64_t, Order*> order_index_;

        // 判定池 记录“先于委托到达的成交量”
        detail::FlatHashMap<uint64_t, int64_t> pending_trade_;

        // 判断订单薄状态是否健康
        bool is_good_ = true;
        // 记录两个的最优价是否交叉
        int64_t ob_state_ = 0;

        // 集合竞价标志
        bool in_batch_auction_ = true;
        // 最后一个时间的时间戳
        uint64_t last_timestamp_ = 0;
    };
}
