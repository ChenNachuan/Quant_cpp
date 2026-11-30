//
// Created by Chen Nachuan on 2026/11/20.
//

#include "orderflow_engine/order_book.h"
#include "orderflow_engine/order.h"
#include "orderflow_engine/types.h"

namespace orderflow_engine {

    namespace {
        constexpr uint64_t kOpenAuctionEndNs = 93'000'000ULL * 1'000'000ULL;    // 09:30:00.000
        constexpr uint64_t kCloseAuctionStartNs = 145'700'000ULL * 1'000'000ULL; // 14:57:00.000
    }

    OrderBook::OrderBook(size_t initial_capacity, int64_t tick_size)
        : ask_(tick_size), bid_(tick_size) {
        if (initial_capacity > 0) {
            order_index_.reserve(initial_capacity);
        }
    }

    void OrderBook::reset(int64_t tick_size) {
        ask_.reset(tick_size);
        bid_.reset(tick_size);
        order_index_.clear();
        pending_trade_.clear();
        order_pool_.reset();
        is_good_ = true;
        ob_state_ = 0;
        in_batch_auction_ = true;
        last_timestamp_ = 0;
    }

    std::optional<int64_t> OrderBook::best_ask() const {
        return ask_.best_price();
    }

    std::optional<int64_t> OrderBook::best_bid() const {
        return bid_.best_price();
    }

    std::optional<int64_t> OrderBook::ask_volume_at(int64_t price) const {
        return ask_.volume_at(price);
    }

    std::optional<int64_t> OrderBook::bid_volume_at(int64_t price) const {
        return bid_.volume_at(price);
    }

    const Order* OrderBook::get_order(uint64_t order_id) const {
        auto it = order_index_.find(order_id);
        if (it == order_index_.end()) {
            return nullptr;
        }
        return it->second;
    }

    void OrderBook::apply(const Event& event) {
        // 更新时间戳（单调向前推进）
        if (event.timestamp > last_timestamp_) {
            last_timestamp_ = event.timestamp;
        }

        // 更新集合竞价状态：收盘集合竞价（>= 14:57）直接跳过，不再更新订单簿
        if (event.timestamp >= kCloseAuctionStartNs) {
            in_batch_auction_ = true;
            return;
        }
        if (event.timestamp >= kOpenAuctionEndNs) {
            in_batch_auction_ = false;
        } else {
            in_batch_auction_ = true;
        }

        // 按照 EventType 分派处理
        switch (event.type) {
            case EventType::ADD:
                on_add(event);
                break;
            case EventType::CANCEL:
                on_cancel(event);
                break;
            case EventType::EXECUTE:
                on_execute(event);
                break;
            default:
                is_good_ = false;
                break;
        }

        // 连续竞价期间检查交叉盘口与未消化 pending trade
        if (!in_batch_auction_) {
            const std::optional<int64_t> best_ask_price = best_ask();
            const std::optional<int64_t> best_bid_price = best_bid();

            const bool is_crossed = best_ask_price.has_value()
                && best_bid_price.has_value()
                && *best_ask_price <= *best_bid_price;

            if (is_crossed || !pending_trade_.empty()) {
                ob_state_++;
            } else {
                ob_state_ = 0;
            }
        }
    }

    void OrderBook::on_add(const Event& event) {
        // Event 检查是否干净，并且是否已经在 OrderBook 中
        if (event.volume <= 0 ||
            (event.side != Side::BUY && event.side != Side::SELL) ||
            order_index_.contains(event.order_id)) {

            is_good_ = false;
            return;
        }

        int64_t remaining_volume = event.volume;
        // 如果在 pending_trade_里面有对应的 id，减去对应量，将剩余量挂进 OrderBook
        if (auto ptr = pending_trade_.find(event.order_id);
            ptr != pending_trade_.end()) {

            remaining_volume = event.volume - ptr->second;
            pending_trade_.erase(ptr);
        }

        // 判定剩余的 volume 是否需要挂进订单
        if (remaining_volume < 0) {
            is_good_ = false;
            return;
        }
        if (remaining_volume == 0){return;}

        // 将剩余部分初始化成一笔新订单
        auto* order = order_pool_.allocate(Order{
            .order_id = event.order_id,
            .timestamp = event.timestamp,
            .price = event.price,
            .volume = remaining_volume,
            .original_volume = event.volume,
            .side = event.side
        });

        // 根据ask/bid 挂进对应的订单簿
        if (order->side == Side::BUY) {
            bid_.get_or_create(event.price)->add_order(order);
            order_index_.emplace(order->order_id, order);
        } else {
            ask_.get_or_create(event.price)->add_order(order);
            order_index_.emplace(order->order_id, order);
        }


    }

    void OrderBook::on_cancel(const Event& event) {
        const auto it = order_index_.find(event.order_id);
        // 判断订单是否正常，并且是否在 order_index_内
        if (it == order_index_.end()) {
            is_good_ = false;
            return;
        }

        Order* order = it->second;

        // 从对应价位队列移除订单（空档位自动清理）
        if (order->side == Side::SELL) {
            ask_.remove_order(order);
        } else {
            bid_.remove_order(order);
        }

        // 释放对应订单的内存
        order_index_.erase(it);
        order_pool_.deallocate(order);

    }

    void OrderBook::on_execute(const Event& event) {
        if (event.volume <= 0) {
            is_good_ = false;
            return;
        }

        const auto it = order_index_.find(event.order_id);

        // 如果订单不在 OrderBook 中，加入 Pending_trade_
        if (it == order_index_.end()) {
            pending_trade_[event.order_id] += event.volume;
            return;
        }

        Order* order = it->second;
        if (order->volume < event.volume) {
            // 负值防御：成交量大于挂单剩余量
            is_good_ = false;
            return;
        }

        // 在对应的 PriceLevel 扣减订单量，若完全成交则移除并清理空档位
        const bool filled = (order->side == Side::BUY)
            ? bid_.reduce_and_maybe_remove_order(order, event.volume)
            : ask_.reduce_and_maybe_remove_order(order, event.volume);

        if (filled) {
            // 释放内存
            order_index_.erase(it);
            order_pool_.deallocate(order);
        }

    }

}
