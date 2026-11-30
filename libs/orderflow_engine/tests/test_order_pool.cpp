#include <cstdint>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "orderflow_engine/order.h"
#include "orderflow_engine/order_pool.h"
#include "orderflow_engine/types.h"

namespace {

    using orderflow_engine::Order;
    using orderflow_engine::OrderPool;
    using orderflow_engine::Side;

    Order make_sample_order(uint64_t id, int64_t price, int64_t volume) {
        return Order{
            .order_id = id,
            .timestamp = 93'000'000ULL * 1'000'000ULL + id,
            .price = price,
            .volume = volume,
            .original_volume = volume,
            .side = (id % 2 == 0) ? Side::BUY : Side::SELL
        };
    }

    TEST(OrderPoolTest, BasicAllocateAndDeallocate) {
        OrderPool pool;
        EXPECT_EQ(pool.active_count(), size_t{0});
        EXPECT_EQ(pool.block_count(), size_t{0});
        EXPECT_EQ(pool.capacity(), size_t{0});

        pool.deallocate(nullptr);
        EXPECT_EQ(pool.active_count(), size_t{0});

        Order* o = pool.allocate(make_sample_order(101, 100500, 300));
        ASSERT_NE(o, nullptr);
        EXPECT_EQ(o->order_id, uint64_t{101});
        EXPECT_EQ(o->price, 100500);
        EXPECT_EQ(o->volume, 300);
        EXPECT_EQ(o->original_volume, 300);
        EXPECT_EQ(o->side, Side::SELL);
        EXPECT_EQ(o->prev, nullptr);
        EXPECT_EQ(o->next, nullptr);
#if !defined(ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_SOA)
        EXPECT_EQ(o->level, nullptr);
#endif
        EXPECT_EQ(pool.active_count(), size_t{1});
        EXPECT_EQ(pool.block_count(), size_t{1});
        EXPECT_EQ(pool.capacity(), OrderPool::kDefaultBlockSize);

        pool.deallocate(o);
        EXPECT_EQ(pool.active_count(), size_t{0});
        EXPECT_EQ(pool.block_count(), size_t{1});
    }

    TEST(OrderPoolTest, FreeListLifoReuse) {
        OrderPool pool(16);
        Order* first = pool.allocate(make_sample_order(1, 10000, 100));
        Order* second = pool.allocate(make_sample_order(2, 10100, 200));
        ASSERT_NE(first, second);
        EXPECT_EQ(pool.active_count(), size_t{2});
        EXPECT_EQ(pool.block_count(), size_t{1});

        pool.deallocate(first);
        pool.deallocate(second);
        EXPECT_EQ(pool.active_count(), size_t{0});

        // LIFO: second was freed last, so it should be returned first
        Order* reused_second = pool.allocate(make_sample_order(3, 10200, 300));
        Order* reused_first = pool.allocate(make_sample_order(4, 10300, 400));
        EXPECT_EQ(reused_second, second);
        EXPECT_EQ(reused_first, first);
        EXPECT_EQ(reused_second->order_id, uint64_t{3});
        EXPECT_EQ(reused_first->order_id, uint64_t{4});
        EXPECT_EQ(pool.active_count(), size_t{2});
        EXPECT_EQ(pool.block_count(), size_t{1});
    }

    TEST(OrderPoolTest, PointerStabilityAcrossBlockGrowth) {
        OrderPool pool(8);
        std::vector<Order*> ptrs;
        ptrs.reserve(200);

        for (uint64_t i = 0; i < 200; ++i) {
            Order* o = pool.allocate(make_sample_order(i + 1, 100000 + static_cast<int64_t>(i), 500 + static_cast<int64_t>(i)));
            ASSERT_NE(o, nullptr);
            ptrs.push_back(o);
        }

        EXPECT_EQ(pool.active_count(), size_t{200});
        EXPECT_EQ(pool.block_count(), size_t{25});
        EXPECT_EQ(pool.capacity(), size_t{200});

        for (uint64_t i = 0; i < 200; ++i) {
            const Order* o = ptrs[i];
            EXPECT_EQ(o->order_id, i + 1);
            EXPECT_EQ(o->price, 100000 + static_cast<int64_t>(i));
            EXPECT_EQ(o->volume, 500 + static_cast<int64_t>(i));
        }
    }

    TEST(OrderPoolTest, ResetReleasesBlocksAndAllowsReuse) {
        OrderPool pool(4);
        for (uint64_t i = 0; i < 20; ++i) {
            (void)pool.allocate(make_sample_order(i + 1, 10000, 100));
        }
        EXPECT_EQ(pool.active_count(), size_t{20});
        EXPECT_EQ(pool.block_count(), size_t{5});

        pool.reset();
        EXPECT_EQ(pool.active_count(), size_t{0});
        EXPECT_EQ(pool.block_count(), size_t{0});
        EXPECT_EQ(pool.capacity(), size_t{0});

        Order* fresh = pool.allocate(make_sample_order(999, 20000, 777));
        ASSERT_NE(fresh, nullptr);
        EXPECT_EQ(fresh->order_id, uint64_t{999});
        EXPECT_EQ(fresh->price, 20000);
        EXPECT_EQ(fresh->volume, 777);
        EXPECT_EQ(pool.active_count(), size_t{1});
        EXPECT_EQ(pool.block_count(), size_t{1});
    }

    TEST(OrderPoolTest, RandomStressTest) {
        OrderPool pool(64);
        struct LiveEntry {
            Order* ptr;
            uint64_t id;
            int64_t price;
            int64_t volume;
        };
        std::vector<LiveEntry> live;
        live.reserve(4096);

        std::mt19937_64 rng(20261130ULL);
        uint64_t next_id = 1;

        for (size_t step = 0; step < 100'000; ++step) {
            const bool do_alloc = live.empty() || ((rng() % 100) < 55);
            if (do_alloc) {
                const uint64_t id = next_id++;
                const int64_t price = 100000 + static_cast<int64_t>(id % 1000);
                const int64_t vol = 100 + static_cast<int64_t>(id % 500);
                Order* ptr = pool.allocate(make_sample_order(id, price, vol));
                ASSERT_NE(ptr, nullptr);
                live.push_back(LiveEntry{ptr, id, price, vol});
            } else {
                const size_t idx = static_cast<size_t>(rng() % live.size());
                const LiveEntry entry = live[idx];
                EXPECT_EQ(entry.ptr->order_id, entry.id);
                EXPECT_EQ(entry.ptr->price, entry.price);
                EXPECT_EQ(entry.ptr->volume, entry.volume);
                pool.deallocate(entry.ptr);
                live[idx] = live.back();
                live.pop_back();
            }
            ASSERT_EQ(pool.active_count(), live.size());
        }

        for (const LiveEntry& entry : live) {
            EXPECT_EQ(entry.ptr->order_id, entry.id);
            EXPECT_EQ(entry.ptr->price, entry.price);
            EXPECT_EQ(entry.ptr->volume, entry.volume);
            pool.deallocate(entry.ptr);
        }
        EXPECT_EQ(pool.active_count(), size_t{0});
    }

} // namespace
