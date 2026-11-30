#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "orderflow_engine/detail/price_level_side.h"
#include "orderflow_engine/order.h"
#include "orderflow_engine/order_pool.h"
#include "orderflow_engine/types.h"

namespace {

    using orderflow_engine::Order;
    using orderflow_engine::OrderPool;
    using orderflow_engine::PriceLevel;
    using orderflow_engine::Side;
    using AskSide = orderflow_engine::detail::PriceLevelSide<false>;
    using BidSide = orderflow_engine::detail::PriceLevelSide<true>;

    TEST(PriceLevelSideTest, EmptyQueries) {
        BidSide bids;
        AskSide asks;

        EXPECT_TRUE(bids.empty());
        EXPECT_TRUE(asks.empty());
        EXPECT_EQ(bids.size(), size_t{0});
        EXPECT_EQ(asks.size(), size_t{0});
        EXPECT_FALSE(bids.best_price().has_value());
        EXPECT_FALSE(asks.best_price().has_value());
        EXPECT_FALSE(bids.volume_at(100000).has_value());
        EXPECT_FALSE(asks.volume_at(100000).has_value());
        EXPECT_EQ(bids.find_level(100000), nullptr);
        EXPECT_EQ(asks.find_level(100000), nullptr);
        EXPECT_THROW((void)bids.at(100000), std::out_of_range);
        EXPECT_THROW((void)asks.at(100000), std::out_of_range);
        EXPECT_EQ(bids.begin(), bids.end());
        EXPECT_EQ(asks.begin(), asks.end());
    }

    TEST(PriceLevelSideTest, OrderingAndEdgeRemovals) {
        OrderPool pool;
        BidSide bids;
        AskSide asks;

        auto add_to_bid = [&](uint64_t id, int64_t price, int64_t vol) {
            Order* o = pool.allocate(Order{.order_id = id, .timestamp = id, .price = price, .volume = vol, .original_volume = vol, .side = Side::BUY});
            bids.get_or_create(price)->add_order(o);
            return o;
        };
        auto add_to_ask = [&](uint64_t id, int64_t price, int64_t vol) {
            Order* o = pool.allocate(Order{.order_id = id, .timestamp = id, .price = price, .volume = vol, .original_volume = vol, .side = Side::SELL});
            asks.get_or_create(price)->add_order(o);
            return o;
        };

        Order* b1 = add_to_bid(1, 100000, 100);
        Order* b2 = add_to_bid(2, 100200, 200);
        Order* b3 = add_to_bid(3, 99800, 300);

        EXPECT_EQ(bids.size(), size_t{3});
        EXPECT_EQ(*bids.best_price(), 100200);

        std::vector<int64_t> bid_prices;
        for (const auto& [p, lv] : bids) {
            bid_prices.push_back(p);
            EXPECT_GT(lv.total_volume(), 0);
        }
        EXPECT_EQ(bid_prices, (std::vector<int64_t>{100200, 100000, 99800}));

        // Remove best bid (100200), middle (100000), and last (99800)
        bids.remove_order(b2);
        pool.deallocate(b2);
        EXPECT_EQ(*bids.best_price(), 100000);
        bids.remove_order(b1);
        pool.deallocate(b1);
        EXPECT_EQ(*bids.best_price(), 99800);
        bids.remove_order(b3);
        pool.deallocate(b3);
        EXPECT_TRUE(bids.empty());
        EXPECT_FALSE(bids.best_price().has_value());

        Order* a1 = add_to_ask(4, 100500, 100);
        Order* a2 = add_to_ask(5, 100300, 200);
        Order* a3 = add_to_ask(6, 100700, 300);

        EXPECT_EQ(*asks.best_price(), 100300);
        std::vector<int64_t> ask_prices;
        for (const auto& [p, lv] : asks) {
            ask_prices.push_back(p);
            EXPECT_GT(lv.total_volume(), 0);
        }
        EXPECT_EQ(ask_prices, (std::vector<int64_t>{100300, 100500, 100700}));

        asks.remove_order(a2);
        pool.deallocate(a2);
        EXPECT_EQ(*asks.best_price(), 100500);
        asks.remove_order(a1);
        pool.deallocate(a1);
        EXPECT_EQ(*asks.best_price(), 100700);
        asks.remove_order(a3);
        pool.deallocate(a3);
        EXPECT_TRUE(asks.empty());
    }

    TEST(PriceLevelSideTest, OverflowAndNonAlignedPrices) {
        OrderPool pool;
        BidSide bids;
        AskSide asks;

        // Mix normal 100-aligned prices, non-aligned ETF-like ticks, and far out-of-window prices
        const std::vector<int64_t> prices = {
            100000, 100010, 100100, 5000000, 1000, 99990, 99900
        };
        std::vector<Order*> bid_orders;
        std::vector<Order*> ask_orders;
        uint64_t id = 1;
        for (const int64_t p : prices) {
            Order* bo = pool.allocate(Order{.order_id = id++, .price = p, .volume = 100, .original_volume = 100, .side = Side::BUY});
            bids.get_or_create(p)->add_order(bo);
            bid_orders.push_back(bo);

            Order* ao = pool.allocate(Order{.order_id = id++, .price = p, .volume = 100, .original_volume = 100, .side = Side::SELL});
            asks.get_or_create(p)->add_order(ao);
            ask_orders.push_back(ao);
        }

        EXPECT_EQ(*bids.best_price(), 5000000);
        EXPECT_EQ(*asks.best_price(), 1000);

        std::vector<int64_t> got_bids;
        for (const auto& [p, lv] : bids) {
            got_bids.push_back(p);
            EXPECT_EQ(lv.total_volume(), 100);
        }
        EXPECT_EQ(got_bids, (std::vector<int64_t>{5000000, 100100, 100010, 100000, 99990, 99900, 1000}));

        std::vector<int64_t> got_asks;
        for (const auto& [p, lv] : asks) {
            got_asks.push_back(p);
            EXPECT_EQ(lv.total_volume(), 100);
        }
        EXPECT_EQ(got_asks, (std::vector<int64_t>{1000, 99900, 99990, 100000, 100010, 100100, 5000000}));

        for (Order* o : bid_orders) {
            bids.remove_order(o);
            pool.deallocate(o);
        }
        for (Order* o : ask_orders) {
            asks.remove_order(o);
            pool.deallocate(o);
        }
        EXPECT_TRUE(bids.empty());
        EXPECT_TRUE(asks.empty());
    }

    TEST(PriceLevelSideTest, RandomizedOracleStressTest) {
        OrderPool pool;
        BidSide bids;
        AskSide asks;
        std::map<int64_t, int64_t, std::greater<>> oracle_bid;
        std::map<int64_t, int64_t, std::less<>> oracle_ask;

        struct LiveOrder {
            Order* ptr;
            bool is_bid;
        };
        std::vector<LiveOrder> live;
        live.reserve(2048);

        std::mt19937_64 rng(20261130ULL);
        uint64_t next_id = 1;

        for (size_t step = 0; step < 50'000; ++step) {
            const uint64_t action = rng() % 100;
            if (live.empty() || action < 50) {
                const bool is_bid = (rng() % 2) == 0;
                // Mostly near 100000 ± 40 ticks, occasionally far away
                int64_t price = 100000 + static_cast<int64_t>((rng() % 81) - 40) * 100;
                if ((rng() % 50) == 0) {
                    price += 2'000'000;
                }
                const int64_t vol = static_cast<int64_t>(1 + (rng() % 500));
                Order* o = pool.allocate(Order{
                    .order_id = next_id++,
                    .timestamp = step,
                    .price = price,
                    .volume = vol,
                    .original_volume = vol,
                    .side = is_bid ? Side::BUY : Side::SELL
                });
                if (is_bid) {
                    bids.get_or_create(price)->add_order(o);
                    oracle_bid[price] += vol;
                } else {
                    asks.get_or_create(price)->add_order(o);
                    oracle_ask[price] += vol;
                }
                live.push_back(LiveOrder{o, is_bid});
            } else if (action < 75) {
                const size_t idx = static_cast<size_t>(rng() % live.size());
                const LiveOrder entry = live[idx];
                const int64_t price = entry.ptr->price;
                const int64_t vol = entry.ptr->volume;
                if (entry.is_bid) {
                    bids.remove_order(entry.ptr);
                    auto it = oracle_bid.find(price);
                    it->second -= vol;
                    if (it->second == 0) {
                        oracle_bid.erase(it);
                    }
                } else {
                    asks.remove_order(entry.ptr);
                    auto it = oracle_ask.find(price);
                    it->second -= vol;
                    if (it->second == 0) {
                        oracle_ask.erase(it);
                    }
                }
                pool.deallocate(entry.ptr);
                live[idx] = live.back();
                live.pop_back();
            } else {
                const size_t idx = static_cast<size_t>(rng() % live.size());
                const LiveOrder entry = live[idx];
                const int64_t price = entry.ptr->price;
                const int64_t exec_vol = 1 + static_cast<int64_t>(rng() % static_cast<uint64_t>(entry.ptr->volume));
                bool filled = false;
                if (entry.is_bid) {
                    filled = bids.reduce_and_maybe_remove_order(entry.ptr, exec_vol);
                    auto it = oracle_bid.find(price);
                    it->second -= exec_vol;
                    if (it->second == 0) {
                        oracle_bid.erase(it);
                    }
                } else {
                    filled = asks.reduce_and_maybe_remove_order(entry.ptr, exec_vol);
                    auto it = oracle_ask.find(price);
                    it->second -= exec_vol;
                    if (it->second == 0) {
                        oracle_ask.erase(it);
                    }
                }
                if (filled) {
                    pool.deallocate(entry.ptr);
                    live[idx] = live.back();
                    live.pop_back();
                }
            }

            if ((step % 500) == 0) {
                ASSERT_EQ(bids.size(), oracle_bid.size());
                ASSERT_EQ(asks.size(), oracle_ask.size());
                if (oracle_bid.empty()) {
                    EXPECT_FALSE(bids.best_price().has_value());
                } else {
                    ASSERT_TRUE(bids.best_price().has_value());
                    EXPECT_EQ(*bids.best_price(), oracle_bid.begin()->first);
                }
                if (oracle_ask.empty()) {
                    EXPECT_FALSE(asks.best_price().has_value());
                } else {
                    ASSERT_TRUE(asks.best_price().has_value());
                    EXPECT_EQ(*asks.best_price(), oracle_ask.begin()->first);
                }

                auto ob_it = oracle_bid.begin();
                int count = 0;
                for (const auto& [p, lv] : bids) {
                    ASSERT_NE(ob_it, oracle_bid.end());
                    EXPECT_EQ(p, ob_it->first);
                    EXPECT_EQ(lv.total_volume(), ob_it->second);
                    ++ob_it;
                    if (++count >= 10) {
                        break;
                    }
                }
            }
        }

        for (const LiveOrder& entry : live) {
            if (entry.is_bid) {
                bids.remove_order(entry.ptr);
            } else {
                asks.remove_order(entry.ptr);
            }
            pool.deallocate(entry.ptr);
        }
        EXPECT_TRUE(bids.empty());
        EXPECT_TRUE(asks.empty());
    }

    TEST(PriceLevelSideTest, ResetAndReanchorAcrossStocks) {
        OrderPool pool;
        BidSide bids;
        AskSide asks;

        // Stock A around 10.00 RMB (100000) + far overflow level
        Order* a_b1 = pool.allocate(Order{.order_id = 1, .price = 100000, .volume = 100, .original_volume = 100, .side = Side::BUY});
        Order* a_b2 = pool.allocate(Order{.order_id = 2, .price = 5000000, .volume = 200, .original_volume = 200, .side = Side::BUY});
        Order* a_a1 = pool.allocate(Order{.order_id = 3, .price = 100200, .volume = 300, .original_volume = 300, .side = Side::SELL});
        bids.get_or_create(100000)->add_order(a_b1);
        bids.get_or_create(5000000)->add_order(a_b2);
        asks.get_or_create(100200)->add_order(a_a1);
        EXPECT_EQ(*bids.best_price(), 5000000);
        EXPECT_EQ(*asks.best_price(), 100200);

        bids.reset();
        asks.reset();
        pool.reset();

        EXPECT_TRUE(bids.empty());
        EXPECT_TRUE(asks.empty());
        EXPECT_EQ(bids.size(), size_t{0});
        EXPECT_EQ(asks.size(), size_t{0});
        EXPECT_FALSE(bids.best_price().has_value());
        EXPECT_FALSE(asks.best_price().has_value());
        EXPECT_EQ(bids.begin(), bids.end());
        EXPECT_EQ(asks.begin(), asks.end());

        // Stock B around 200.00 RMB (2000000) — must re-anchor cleanly
        Order* b_b1 = pool.allocate(Order{.order_id = 10, .price = 2000000, .volume = 400, .original_volume = 400, .side = Side::BUY});
        Order* b_b2 = pool.allocate(Order{.order_id = 11, .price = 2000500, .volume = 500, .original_volume = 500, .side = Side::BUY});
        Order* b_a1 = pool.allocate(Order{.order_id = 12, .price = 2001000, .volume = 600, .original_volume = 600, .side = Side::SELL});
        bids.get_or_create(2000000)->add_order(b_b1);
        bids.get_or_create(2000500)->add_order(b_b2);
        asks.get_or_create(2001000)->add_order(b_a1);

        EXPECT_EQ(bids.size(), size_t{2});
        EXPECT_EQ(*bids.best_price(), 2000500);
        EXPECT_EQ(*bids.volume_at(2000000), 400);
        EXPECT_EQ(*asks.best_price(), 2001000);

        bids.remove_order(b_b2);
        EXPECT_EQ(*bids.best_price(), 2000000);
        bids.remove_order(b_b1);
        asks.remove_order(b_a1);
        EXPECT_TRUE(bids.empty());
        EXPECT_TRUE(asks.empty());
    }

    TEST(PriceLevelSideTest, CustomTickSizeEtf) {
        OrderPool pool;
        BidSide bids(10);
        AskSide asks(10);

        Order* b1 = pool.allocate(Order{.order_id = 1, .price = 20180, .volume = 1000, .original_volume = 1000, .side = Side::BUY});
        Order* b2 = pool.allocate(Order{.order_id = 2, .price = 20190, .volume = 2000, .original_volume = 2000, .side = Side::BUY});
        Order* a1 = pool.allocate(Order{.order_id = 3, .price = 20200, .volume = 3000, .original_volume = 3000, .side = Side::SELL});
        bids.get_or_create(20180)->add_order(b1);
        bids.get_or_create(20190)->add_order(b2);
        asks.get_or_create(20200)->add_order(a1);

        EXPECT_EQ(*bids.best_price(), 20190);
        EXPECT_EQ(*bids.volume_at(20180), 1000);
        EXPECT_EQ(*asks.best_price(), 20200);

        bids.reset(100);
        asks.reset(100);
        pool.reset();

        Order* s1 = pool.allocate(Order{.order_id = 4, .price = 100100, .volume = 500, .original_volume = 500, .side = Side::BUY});
        bids.get_or_create(100100)->add_order(s1);
        EXPECT_EQ(*bids.best_price(), 100100);
    }

} // namespace
