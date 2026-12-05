#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "event_source.h"
#include "orderflow_engine/features.h"
#include "orderflow_engine/order_book.h"

namespace {

struct CliOptions {
    std::string events_path;
    std::string format = "auto";
    std::string timestamps_path;
    std::string out_csv_path;
    std::string features_out_csv_path;
};

void print_usage(const char* prog) {
    std::cerr << "Usage: " << prog
              << " --events <path.bin|csv> --timestamps <ts.txt> --out <rebuilt.csv>"
              << " [--format auto|bin|csv] [--features-out <features.csv>]\n";
}

CliOptions parse_args(int argc, char** argv) {
    CliOptions opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto next = [&](const char* flag) -> std::string {
            if (i + 1 >= argc) {
                throw std::invalid_argument(std::string("Missing value for ") + flag);
            }
            return argv[++i];
        };
        if (arg == "--events") {
            opts.events_path = next("--events");
        } else if (arg == "--format") {
            opts.format = next("--format");
        } else if (arg == "--timestamps") {
            opts.timestamps_path = next("--timestamps");
        } else if (arg == "--out") {
            opts.out_csv_path = next("--out");
        } else if (arg == "--features-out") {
            opts.features_out_csv_path = next("--features-out");
        } else if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            std::exit(0);
        } else {
            throw std::invalid_argument("Unknown argument: " + arg);
        }
    }
    if (opts.events_path.empty() || opts.timestamps_path.empty() || opts.out_csv_path.empty()) {
        throw std::invalid_argument("--events, --timestamps, and --out are all required");
    }
    return opts;
}

std::vector<uint64_t> load_timestamps(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        throw std::runtime_error("Failed to open timestamps file: " + path);
    }
    std::vector<uint64_t> out;
    uint64_t ts = 0;
    while (ifs >> ts) {
        out.push_back(ts);
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const CliOptions opts = parse_args(argc, argv);
        auto source = orderflow_engine::bench::create_file_event_source(opts.events_path, opts.format);
        const std::vector<orderflow_engine::Event> events = source->load();
        const std::vector<uint64_t> timestamps = load_timestamps(opts.timestamps_path);

        std::ofstream ofs(opts.out_csv_path);
        if (!ofs.is_open()) {
            throw std::runtime_error("Failed to open output CSV: " + opts.out_csv_path);
        }

        std::ofstream features_ofs;
        if (!opts.features_out_csv_path.empty()) {
            features_ofs.open(opts.features_out_csv_path);
            if (!features_ofs.is_open()) {
                throw std::runtime_error("Failed to open feature CSV: " + opts.features_out_csv_path);
            }
            features_ofs << "timestamp,seq,best_bid,best_ask,mid_price,spread,"
                         << "bid_depth_1,ask_depth_1,bid_depth_5,ask_depth_5,bid_depth_10,ask_depth_10,"
                         << "imbalance_1,imbalance_5,imbalance_10,bid_levels,ask_levels,"
                         << "bid_vwap_5,ask_vwap_5,slope_bid_5,slope_ask_5\n";
        }

        ofs << "timestamp,is_good,ob_state,in_batch_auction";
        for (int i = 1; i <= 10; ++i) {
            ofs << ",bid_price_" << i << ",bid_volume_" << i
                << ",ask_price_" << i << ",ask_volume_" << i;
        }
        ofs << '\n';

        orderflow_engine::OrderBook book;
        size_t ev_idx = 0;
        int64_t max_ob_state = 0;
        size_t continuous_snaps = 0;
        size_t continuous_clean = 0;

        const auto t0 = std::chrono::steady_clock::now();
        for (const uint64_t snap_ts : timestamps) {
            while (ev_idx < events.size() && events[ev_idx].timestamp <= snap_ts) {
                book.apply(events[ev_idx]);
                if (book.ob_state() > max_ob_state) {
                    max_ob_state = book.ob_state();
                }
                ++ev_idx;
            }

            if (!book.in_batch_auction()) {
                ++continuous_snaps;
                if (book.ob_state() == 0) {
                    ++continuous_clean;
                }
            }

            int64_t bp[10]{};
            int64_t bv[10]{};
            int64_t ap[10]{};
            int64_t av[10]{};

            int b = 0;
            for (const auto& [price, level] : *book.bid()) {
                if (b >= 10) {
                    break;
                }
                bp[b] = price;
                bv[b] = level.total_volume();
                ++b;
            }
            int a = 0;
            for (const auto& [price, level] : *book.ask()) {
                if (a >= 10) {
                    break;
                }
                ap[a] = price;
                av[a] = level.total_volume();
                ++a;
            }

            ofs << snap_ts << ','
                << (book.is_good() ? 1 : 0) << ','
                << book.ob_state() << ','
                << (book.in_batch_auction() ? 1 : 0);
            for (int i = 0; i < 10; ++i) {
                ofs << ',' << bp[i] << ',' << bv[i] << ',' << ap[i] << ',' << av[i];
            }
            ofs << '\n';

            if (features_ofs.is_open()) {
                const uint64_t snap_seq = ev_idx == 0 ? 0 : events[ev_idx - 1].seq;
                const auto snap = orderflow_engine::FeatureExtractor::extract(book, snap_ts, snap_seq);
                features_ofs << snap.timestamp << ',' << snap.seq << ',' << snap.best_bid << ',' << snap.best_ask << ','
                             << snap.mid_price << ',' << snap.spread << ',' << snap.bid_depth_1 << ',' << snap.ask_depth_1 << ','
                             << snap.bid_depth_5 << ',' << snap.ask_depth_5 << ',' << snap.bid_depth_10 << ',' << snap.ask_depth_10 << ','
                             << snap.imbalance_1 << ',' << snap.imbalance_5 << ',' << snap.imbalance_10 << ','
                             << snap.bid_levels << ',' << snap.ask_levels << ',' << snap.bid_vwap_5 << ',' << snap.ask_vwap_5 << ','
                             << snap.slope_bid_5 << ',' << snap.slope_ask_5 << '\n';
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsed_ms =
            std::chrono::duration<double, std::milli>(t1 - t0).count();

        std::cout << "events=" << events.size()
                  << " applied=" << ev_idx
                  << " snapshots=" << timestamps.size()
                  << " is_good=" << (book.is_good() ? 1 : 0)
                  << " max_ob_state=" << max_ob_state
                  << " continuous_clean=" << continuous_clean << "/" << continuous_snaps
                  << " elapsed_ms=" << elapsed_ms << '\n';
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << '\n';
        return 1;
    }
}
