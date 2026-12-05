#include <cmath>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "orderflow_engine/features.h"

namespace {

using orderflow_engine::BookSnapshot;
using orderflow_engine::Event;
using orderflow_engine::EventType;
using orderflow_engine::FeatureExtractor;
using orderflow_engine::OrderBook;
using orderflow_engine::Side;

constexpr uint64_t ns(uint64_t hhmmssmmm) { return hhmmssmmm * 1'000'000ULL; }
constexpr uint64_t k0930 = ns(93'000'000);

Event event(uint64_t ts, uint64_t seq, uint64_t id, int64_t price, int64_t volume,
            EventType type, Side side) {
    return Event{ts, seq, id, price, volume, type, side};
}

void add(OrderBook& book, uint64_t seq, uint64_t id, int64_t price, int64_t volume, Side side,
         uint64_t ts = k0930) {
    book.apply(event(ts, seq, id, price, volume, EventType::ADD, side));
}

void expect_finite(const BookSnapshot& snap) {
    EXPECT_TRUE(std::isfinite(snap.mid_price));
    EXPECT_TRUE(std::isfinite(snap.imbalance_1));
    EXPECT_TRUE(std::isfinite(snap.imbalance_5));
    EXPECT_TRUE(std::isfinite(snap.imbalance_10));
    EXPECT_TRUE(std::isfinite(snap.bid_vwap_5));
    EXPECT_TRUE(std::isfinite(snap.ask_vwap_5));
    EXPECT_TRUE(std::isfinite(snap.slope_bid_5));
    EXPECT_TRUE(std::isfinite(snap.slope_ask_5));
}

TEST(FeatureExtractor, EmptyBook) {
    OrderBook book;
    const auto snap = FeatureExtractor::extract(book, k0930, 7);
    EXPECT_EQ(snap.timestamp, k0930);
    EXPECT_EQ(snap.seq, 7);
    EXPECT_EQ(snap.best_bid, 0);
    EXPECT_EQ(snap.best_ask, 0);
    EXPECT_DOUBLE_EQ(snap.mid_price, 0.0);
    EXPECT_EQ(snap.spread, 0);
    EXPECT_EQ(snap.bid_depth_10, 0);
    EXPECT_EQ(snap.ask_depth_10, 0);
    EXPECT_DOUBLE_EQ(snap.imbalance_1, 0.0);
    EXPECT_EQ(snap.bid_levels, 0);
    EXPECT_EQ(snap.ask_levels, 0);
    expect_finite(snap);
}

TEST(FeatureExtractor, OneSidedBook) {
    OrderBook bids;
    add(bids, 1, 1, 10000, 50, Side::BUY);
    auto snap = FeatureExtractor::extract(bids, k0930, 1);
    EXPECT_EQ(snap.best_bid, 10000);
    EXPECT_EQ(snap.best_ask, 0);
    EXPECT_DOUBLE_EQ(snap.mid_price, 0.0);
    EXPECT_EQ(snap.spread, 0);
    EXPECT_DOUBLE_EQ(snap.imbalance_1, 1.0);

    OrderBook asks;
    add(asks, 1, 2, 10100, 50, Side::SELL);
    snap = FeatureExtractor::extract(asks, k0930, 1);
    EXPECT_EQ(snap.best_bid, 0);
    EXPECT_EQ(snap.best_ask, 10100);
    EXPECT_DOUBLE_EQ(snap.mid_price, 0.0);
    EXPECT_EQ(snap.spread, 0);
    EXPECT_DOUBLE_EQ(snap.imbalance_1, -1.0);
}

TEST(FeatureExtractor, ThreeLevelsHandCalculated) {
    OrderBook book;
    add(book, 1, 1, 10000, 100, Side::BUY);
    add(book, 2, 2, 9900, 200, Side::BUY);
    add(book, 3, 3, 9800, 300, Side::BUY);
    add(book, 4, 4, 10100, 400, Side::SELL);
    add(book, 5, 5, 10200, 500, Side::SELL);
    add(book, 6, 6, 10300, 600, Side::SELL);
    const auto s = FeatureExtractor::extract(book, k0930, 6);

    EXPECT_EQ(s.best_bid, 10000); EXPECT_EQ(s.best_ask, 10100);
    EXPECT_DOUBLE_EQ(s.mid_price, 10050.0); EXPECT_EQ(s.spread, 100);
    EXPECT_EQ(s.bid_depth_1, 100); EXPECT_EQ(s.ask_depth_1, 400);
    EXPECT_EQ(s.bid_depth_5, 600); EXPECT_EQ(s.ask_depth_5, 1500);
    EXPECT_EQ(s.bid_depth_10, 600); EXPECT_EQ(s.ask_depth_10, 1500);
    EXPECT_DOUBLE_EQ(s.imbalance_1, -0.6);
    EXPECT_NEAR(s.imbalance_5, -3.0 / 7.0, 1e-12);
    EXPECT_NEAR(s.imbalance_10, -3.0 / 7.0, 1e-12);
    EXPECT_EQ(s.bid_levels, 3); EXPECT_EQ(s.ask_levels, 3);
    EXPECT_NEAR(s.bid_vwap_5, 9866.666666666667, 1e-9);
    EXPECT_NEAR(s.ask_vwap_5, 10213.333333333334, 1e-9);
    EXPECT_DOUBLE_EQ(s.slope_bid_5, 100.0); EXPECT_DOUBLE_EQ(s.slope_ask_5, 100.0);
}

TEST(FeatureExtractor, TenPlusLevelsHandCalculated) {
    OrderBook book;
    for (int i = 0; i < 12; ++i) {
        add(book, static_cast<uint64_t>(i + 1), static_cast<uint64_t>(i + 1), 10000 - i * 100,
            10 * (i + 1), Side::BUY);
        add(book, static_cast<uint64_t>(100 + i), static_cast<uint64_t>(100 + i), 10100 + i * 100,
            20 * (i + 1), Side::SELL);
    }
    const auto s = FeatureExtractor::extract(book, k0930, 24);
    EXPECT_EQ(s.bid_levels, 12); EXPECT_EQ(s.ask_levels, 12);
    EXPECT_LT(s.bid_depth_1, s.bid_depth_5); EXPECT_LT(s.bid_depth_5, s.bid_depth_10);
    EXPECT_LT(s.ask_depth_1, s.ask_depth_5); EXPECT_LT(s.ask_depth_5, s.ask_depth_10);
    EXPECT_EQ(s.bid_depth_5, 150); EXPECT_EQ(s.ask_depth_5, 300);
    EXPECT_EQ(s.bid_depth_10, 550); EXPECT_EQ(s.ask_depth_10, 1100);
    EXPECT_NEAR(s.bid_vwap_5, (10000.0 * 10 + 9900.0 * 20 + 9800.0 * 30 + 9700.0 * 40 + 9600.0 * 50) / 150.0, 1e-12);
    EXPECT_NEAR(s.ask_vwap_5, (10100.0 * 20 + 10200.0 * 40 + 10300.0 * 60 + 10400.0 * 80 + 10500.0 * 100) / 300.0, 1e-12);
    EXPECT_DOUBLE_EQ(s.slope_bid_5, 10.0); EXPECT_DOUBLE_EQ(s.slope_ask_5, 20.0);
}

TEST(FeatureExtractor, SingleLevelPerSide) {
    OrderBook book;
    add(book, 1, 1, 10000, 100, Side::BUY);
    add(book, 2, 2, 10100, 200, Side::SELL);
    const auto s = FeatureExtractor::extract(book, k0930, 2);
    EXPECT_DOUBLE_EQ(s.slope_bid_5, 0.0); EXPECT_DOUBLE_EQ(s.slope_ask_5, 0.0);
    EXPECT_DOUBLE_EQ(s.bid_vwap_5, 10000.0); EXPECT_DOUBLE_EQ(s.ask_vwap_5, 10100.0);
}

TEST(FeatureExtractor, EveryNEventsIntegrationInvariants) {
    OrderBook book;
    const std::vector<Event> events = {
        event(ns(92'500'000), 1, 1, 10000, 100, EventType::ADD, Side::BUY),
        event(k0930, 2, 2, 10100, 100, EventType::ADD, Side::SELL),
        event(k0930, 3, 3, 10200, 150, EventType::ADD, Side::BUY), // crossed
        event(k0930, 4, 3, 0, 0, EventType::CANCEL, Side::UNKNOWN), // recovery
        event(ns(100'000'000), 5, 4, 9900, 200, EventType::ADD, Side::BUY),
    };
    bool saw_cross = false;
    for (const auto& ev : events) {
        book.apply(ev);
        const auto s = FeatureExtractor::extract(book, ev.timestamp, ev.seq);
        expect_finite(s);
        if (s.best_bid > 0 && s.best_ask > 0 && s.spread <= 0) {
            saw_cross = true;
        }
        if (book.is_good() && book.ob_state() == 0 && !book.in_batch_auction() &&
            s.best_bid > 0 && s.best_ask > 0) {
            EXPECT_GE(s.spread, 0);
            EXPECT_GE(s.imbalance_1, -1.0); EXPECT_LE(s.imbalance_1, 1.0);
            EXPECT_GE(s.imbalance_5, -1.0); EXPECT_LE(s.imbalance_5, 1.0);
            EXPECT_GE(s.imbalance_10, -1.0); EXPECT_LE(s.imbalance_10, 1.0);
            EXPECT_LE(s.bid_depth_1, s.bid_depth_5); EXPECT_LE(s.bid_depth_5, s.bid_depth_10);
            EXPECT_LE(s.ask_depth_1, s.ask_depth_5); EXPECT_LE(s.ask_depth_5, s.ask_depth_10);
            EXPECT_LE(s.bid_vwap_5, static_cast<double>(s.best_bid));
            EXPECT_GE(s.ask_vwap_5, static_cast<double>(s.best_ask));
        }
    }
    EXPECT_TRUE(saw_cross);
}

TEST(FeatureExtractor, StaticHelperParityAndTimestampConversion) {
    OrderBook book;
    add(book, 1, 1, 10000, 100, Side::BUY);
    add(book, 2, 2, 9900, 200, Side::BUY);
    add(book, 3, 3, 10100, 300, Side::SELL);
    add(book, 4, 4, 10200, 400, Side::SELL);
    const auto s = FeatureExtractor::extract(book, k0930, 4);
    EXPECT_EQ(FeatureExtractor::sum_depth(*book.bid(), 5), s.bid_depth_5);
    EXPECT_EQ(FeatureExtractor::sum_depth(*book.ask(), 5), s.ask_depth_5);
    EXPECT_DOUBLE_EQ(FeatureExtractor::vwap(*book.bid(), 5), s.bid_vwap_5);
    EXPECT_DOUBLE_EQ(FeatureExtractor::vwap(*book.ask(), 5), s.ask_vwap_5);
    EXPECT_DOUBLE_EQ(FeatureExtractor::depth_slope(*book.bid(), 5), s.slope_bid_5);
    EXPECT_DOUBLE_EQ(FeatureExtractor::depth_slope(*book.ask(), 5), s.slope_ask_5);
    EXPECT_EQ(FeatureExtractor::timestamp_ns_to_day_ms(ns(93'059'500)), 34'259'500ULL);
    EXPECT_EQ(FeatureExtractor::timestamp_ns_to_day_ms(ns(93'100'000)), 34'260'000ULL);
    EXPECT_EQ(FeatureExtractor::timestamp_ns_to_day_ms(ns(93'100'000)) -
              FeatureExtractor::timestamp_ns_to_day_ms(ns(93'059'500)), 500ULL);
}

} // namespace
