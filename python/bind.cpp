#include <cstring>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "orderflow_engine/features.h"

namespace py = pybind11;
namespace ofe = orderflow_engine;

namespace {

constexpr uint64_t kOpenMs = 9ULL * 60ULL * 60ULL * 1000ULL + 30ULL * 60ULL * 1000ULL;
constexpr uint64_t kCloseMs = 14ULL * 60ULL * 60ULL * 1000ULL + 57ULL * 60ULL * 1000ULL;

constexpr std::string_view kFeatureColumns[] = {
    "best_bid", "best_ask", "mid_price", "spread",
    "bid_depth_1", "ask_depth_1", "bid_depth_5", "ask_depth_5", "bid_depth_10", "ask_depth_10",
    "imbalance_1", "imbalance_5", "imbalance_10", "bid_levels", "ask_levels",
    "bid_vwap_5", "ask_vwap_5", "slope_bid_5", "slope_ask_5",
};
constexpr std::string_view kSnapshotColumns[] = {
    "timestamp", "seq", "best_bid", "best_ask", "mid_price", "spread",
    "bid_depth_1", "ask_depth_1", "bid_depth_5", "ask_depth_5", "bid_depth_10", "ask_depth_10",
    "imbalance_1", "imbalance_5", "imbalance_10", "bid_levels", "ask_levels",
    "bid_vwap_5", "ask_vwap_5", "slope_bid_5", "slope_ask_5",
};

bool is_continuous_time(uint64_t timestamp) {
    const uint64_t ms = ofe::FeatureExtractor::timestamp_ns_to_day_ms(timestamp);
    return ms >= kOpenMs && ms < kCloseMs;
}

std::vector<ofe::BookSnapshot> extract_impl(const ofe::Event* events, size_t size,
                                            uint64_t snapshot_interval_ms, int64_t tick_size,
                                            size_t initial_capacity, bool only_continuous,
                                            bool only_good) {
    if (snapshot_interval_ms == 0) {
        throw std::invalid_argument("snapshot_interval_ms must be greater than zero");
    }

    ofe::OrderBook book(initial_capacity, tick_size);
    std::vector<ofe::BookSnapshot> snapshots;
    bool active_bucket = false;
    uint64_t bucket_id = 0;
    uint64_t last_timestamp = 0;
    uint64_t last_seq = 0;

    const auto flush = [&] {
        if (!active_bucket) {
            return;
        }
        if ((!only_good || (book.is_good() && book.ob_state() == 0)) &&
            (!only_continuous || (is_continuous_time(last_timestamp) && !book.in_batch_auction()))) {
            snapshots.push_back(ofe::FeatureExtractor::extract(book, last_timestamp, last_seq));
        }
    };

    for (size_t i = 0; i < size; ++i) {
        const ofe::Event& event = events[i];
        const bool in_continuous_window = is_continuous_time(event.timestamp);
        const uint64_t event_bucket =
            ofe::FeatureExtractor::timestamp_ns_to_day_ms(event.timestamp) / snapshot_interval_ms;

        // A boundary event belongs to the next bucket.  Flush the prior one
        // before applying it, particularly before the 14:57 closing auction.
        if (active_bucket &&
            ((only_continuous && !in_continuous_window) || event_bucket != bucket_id)) {
            flush();
            active_bucket = false;
        }

        book.apply(event);

        if (only_continuous && (!in_continuous_window || book.in_batch_auction())) {
            continue;
        }
        if (!active_bucket) {
            active_bucket = true;
            bucket_id = event_bucket;
        }
        last_timestamp = event.timestamp;
        last_seq = event.seq;
    }
    flush();
    return snapshots;
}

py::array_t<ofe::BookSnapshot> as_array(const std::vector<ofe::BookSnapshot>& snapshots) {
    py::array_t<ofe::BookSnapshot> result(snapshots.size());
    if (!snapshots.empty()) {
        std::memcpy(result.mutable_data(), snapshots.data(), snapshots.size() * sizeof(ofe::BookSnapshot));
    }
    return result;
}

template <typename T, typename Getter>
py::array_t<T> column_array(const std::vector<ofe::BookSnapshot>& snapshots, Getter getter) {
    py::array_t<T> values(snapshots.size());
    auto out = values.template mutable_unchecked<1>();
    for (size_t i = 0; i < snapshots.size(); ++i) {
        out(static_cast<py::ssize_t>(i)) = getter(snapshots[i]);
    }
    return values;
}

py::dict columns_dict(const std::vector<ofe::BookSnapshot>& s) {
    py::dict out;
    out["timestamp"] = column_array<uint64_t>(s, [](const auto& x) { return x.timestamp; });
    out["seq"] = column_array<uint64_t>(s, [](const auto& x) { return x.seq; });
    out["best_bid"] = column_array<int64_t>(s, [](const auto& x) { return x.best_bid; });
    out["best_ask"] = column_array<int64_t>(s, [](const auto& x) { return x.best_ask; });
    out["mid_price"] = column_array<double>(s, [](const auto& x) { return x.mid_price; });
    out["spread"] = column_array<int64_t>(s, [](const auto& x) { return x.spread; });
    out["bid_depth_1"] = column_array<int64_t>(s, [](const auto& x) { return x.bid_depth_1; });
    out["ask_depth_1"] = column_array<int64_t>(s, [](const auto& x) { return x.ask_depth_1; });
    out["bid_depth_5"] = column_array<int64_t>(s, [](const auto& x) { return x.bid_depth_5; });
    out["ask_depth_5"] = column_array<int64_t>(s, [](const auto& x) { return x.ask_depth_5; });
    out["bid_depth_10"] = column_array<int64_t>(s, [](const auto& x) { return x.bid_depth_10; });
    out["ask_depth_10"] = column_array<int64_t>(s, [](const auto& x) { return x.ask_depth_10; });
    out["imbalance_1"] = column_array<double>(s, [](const auto& x) { return x.imbalance_1; });
    out["imbalance_5"] = column_array<double>(s, [](const auto& x) { return x.imbalance_5; });
    out["imbalance_10"] = column_array<double>(s, [](const auto& x) { return x.imbalance_10; });
    out["bid_levels"] = column_array<int32_t>(s, [](const auto& x) { return x.bid_levels; });
    out["ask_levels"] = column_array<int32_t>(s, [](const auto& x) { return x.ask_levels; });
    out["bid_vwap_5"] = column_array<double>(s, [](const auto& x) { return x.bid_vwap_5; });
    out["ask_vwap_5"] = column_array<double>(s, [](const auto& x) { return x.ask_vwap_5; });
    out["slope_bid_5"] = column_array<double>(s, [](const auto& x) { return x.slope_bid_5; });
    out["slope_ask_5"] = column_array<double>(s, [](const auto& x) { return x.slope_ask_5; });
    return out;
}

py::list column_names(const std::string_view* columns, size_t count) {
    py::list out;
    for (size_t i = 0; i < count; ++i) {
        out.append(py::str(columns[i]));
    }
    return out;
}

} // namespace

PYBIND11_MODULE(orderflow_engine, m) {
    m.doc() = "C++20 order-book reconstruction and 19-feature LOB snapshot extraction.";
    static_assert(sizeof(ofe::Event) == 48, "PyEventRecord ABI must remain 48 bytes");
    static_assert(sizeof(ofe::BookSnapshot) == 160, "BookSnapshot ABI must remain 160 bytes");

    py::enum_<ofe::EventType>(m, "EventType")
        .value("ADD", ofe::EventType::ADD).value("CANCEL", ofe::EventType::CANCEL)
        .value("EXECUTE", ofe::EventType::EXECUTE).value("MODIFY", ofe::EventType::MODIFY)
        .export_values();
    py::enum_<ofe::Side>(m, "Side")
        .value("BUY", ofe::Side::BUY).value("SELL", ofe::Side::SELL).value("UNKNOWN", ofe::Side::UNKNOWN)
        .export_values();

    py::class_<ofe::Event>(m, "PyEventRecord")
        .def(py::init<>())
        .def_readwrite("timestamp", &ofe::Event::timestamp).def_readwrite("seq", &ofe::Event::seq)
        .def_readwrite("order_id", &ofe::Event::order_id).def_readwrite("price", &ofe::Event::price)
        .def_readwrite("volume", &ofe::Event::volume).def_readwrite("type", &ofe::Event::type)
        .def_readwrite("side", &ofe::Event::side);
    py::class_<ofe::BookSnapshot>(m, "BookSnapshot")
        .def_readonly("timestamp", &ofe::BookSnapshot::timestamp).def_readonly("seq", &ofe::BookSnapshot::seq)
        .def_readonly("best_bid", &ofe::BookSnapshot::best_bid).def_readonly("best_ask", &ofe::BookSnapshot::best_ask)
        .def_readonly("mid_price", &ofe::BookSnapshot::mid_price).def_readonly("spread", &ofe::BookSnapshot::spread)
        .def_readonly("bid_depth_1", &ofe::BookSnapshot::bid_depth_1).def_readonly("ask_depth_1", &ofe::BookSnapshot::ask_depth_1)
        .def_readonly("bid_depth_5", &ofe::BookSnapshot::bid_depth_5).def_readonly("ask_depth_5", &ofe::BookSnapshot::ask_depth_5)
        .def_readonly("bid_depth_10", &ofe::BookSnapshot::bid_depth_10).def_readonly("ask_depth_10", &ofe::BookSnapshot::ask_depth_10)
        .def_readonly("imbalance_1", &ofe::BookSnapshot::imbalance_1).def_readonly("imbalance_5", &ofe::BookSnapshot::imbalance_5)
        .def_readonly("imbalance_10", &ofe::BookSnapshot::imbalance_10).def_readonly("bid_levels", &ofe::BookSnapshot::bid_levels)
        .def_readonly("ask_levels", &ofe::BookSnapshot::ask_levels).def_readonly("bid_vwap_5", &ofe::BookSnapshot::bid_vwap_5)
        .def_readonly("ask_vwap_5", &ofe::BookSnapshot::ask_vwap_5).def_readonly("slope_bid_5", &ofe::BookSnapshot::slope_bid_5)
        .def_readonly("slope_ask_5", &ofe::BookSnapshot::slope_ask_5);

    PYBIND11_NUMPY_DTYPE(ofe::Event, timestamp, seq, order_id, price, volume, type, side);
    PYBIND11_NUMPY_DTYPE(ofe::BookSnapshot, timestamp, seq, best_bid, best_ask, mid_price, spread,
                          bid_depth_1, ask_depth_1, bid_depth_5, ask_depth_5, bid_depth_10, ask_depth_10,
                          imbalance_1, imbalance_5, imbalance_10, bid_levels, ask_levels,
                          bid_vwap_5, ask_vwap_5, slope_bid_5, slope_ask_5);

    py::class_<ofe::OrderBook>(m, "OrderBook")
        .def(py::init<size_t, int64_t>(), py::arg("initial_capacity") = ofe::OrderBook::kDefaultInitialCapacity,
             py::arg("tick_size") = ofe::OrderBook::kDefaultTickSize)
        .def("apply", &ofe::OrderBook::apply)
        .def("reset", &ofe::OrderBook::reset, py::arg("tick_size") = 0)
        .def_property_readonly("is_good", &ofe::OrderBook::is_good)
        .def_property_readonly("ob_state", &ofe::OrderBook::ob_state)
        .def_property_readonly("in_batch_auction", &ofe::OrderBook::in_batch_auction)
        .def("extract_snapshot", [](const ofe::OrderBook& book, uint64_t timestamp, uint64_t seq) {
            return ofe::FeatureExtractor::extract(book, timestamp, seq);
        }, py::arg("timestamp"), py::arg("seq") = 0);

    m.attr("FEATURE_COLUMNS") = column_names(kFeatureColumns, std::size(kFeatureColumns));
    m.attr("SNAPSHOT_COLUMNS") = column_names(kSnapshotColumns, std::size(kSnapshotColumns));

    const auto extract = [](py::array_t<ofe::Event, py::array::c_style | py::array::forcecast> events,
                            uint64_t snapshot_interval_ms, int64_t tick_size, size_t initial_capacity,
                            bool only_continuous, bool only_good) {
        const auto input = events.request();
        std::vector<ofe::BookSnapshot> snapshots;
        {
            py::gil_scoped_release release;
            snapshots = extract_impl(static_cast<const ofe::Event*>(input.ptr), static_cast<size_t>(input.size),
                                     snapshot_interval_ms, tick_size, initial_capacity, only_continuous, only_good);
        }
        return as_array(snapshots);
    };
    m.def("extract_features", extract, py::arg("events"), py::arg("snapshot_interval_ms") = 3000,
          py::arg("tick_size") = 100, py::arg("initial_capacity") = 4096,
          py::arg("only_continuous") = true, py::arg("only_good") = true,
          "Extract structured 160-byte snapshots. tick_size is 100 for stocks and 10 for ETFs; "
          "mid_price == 0.0 is the empty/one-sided sentinel. only_continuous limits output to [09:30, 14:57), "
          "and only_good=True drops invalid books.");
    m.def("extract_features_columns", [](py::array_t<ofe::Event, py::array::c_style | py::array::forcecast> events,
                                                 uint64_t snapshot_interval_ms, int64_t tick_size,
                                                 size_t initial_capacity, bool only_continuous, bool only_good) {
        const auto input = events.request();
        std::vector<ofe::BookSnapshot> snapshots;
        {
            py::gil_scoped_release release;
            snapshots = extract_impl(static_cast<const ofe::Event*>(input.ptr), static_cast<size_t>(input.size),
                                     snapshot_interval_ms, tick_size, initial_capacity, only_continuous, only_good);
        }
        return columns_dict(snapshots);
    }, py::arg("events"), py::arg("snapshot_interval_ms") = 3000, py::arg("tick_size") = 100,
       py::arg("initial_capacity") = 4096, py::arg("only_continuous") = true, py::arg("only_good") = true,
       "Extract the same snapshots as extract_features as a column-name to NumPy-array mapping.");
}
