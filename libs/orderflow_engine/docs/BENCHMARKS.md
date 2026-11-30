# 性能评测与选型实验报告

本文档记录 `Orderflow_engine` 在推进 **`OrderPool` 对象池**、**可插拔 `FlatHashMap` 订单索引** 与 **扁平化 `PriceLevelSide` 价位表** 过程中的完整实测数据、横向对比与选型结论。

---

## 一、测试环境与统一口径

- **硬件与系统**：macOS ARM64（Apple Silicon）
- **编译器与标准**：AppleClang 21.0.0，C++20，`Release`（`-O3`）
- **基准工具**：[`orderflow_replay_bench`](../benchmarks/replay_benchmark.cpp)
  - 每个场景回放 **1,000,000 条** 合成 A 股 L2/L3 逐笔事件（`seed = 42`）；
  - 每次运行先执行 `warmup = 1` 轮预热，随后连续计时 `runs = 5` 轮取 **Median**；延迟分位数单独一轮按 `batch_size = 64` 采样。
- **正确性底线**：
  - 每次对比的所有后端均先通过全量 GoogleTest（`Release` 与 `Debug + ASan/UBSan`）；
  - 同一场景下所有后端的 `is_good` 均为 `true`，且终态 `active_orders`、`levels (bid/ask)`、`best_bid`、`best_ask`、`sink_guard` 完全一致：
    - `normal`：`sink_guard = 77310918836`（`--snapshot-every 100`：`77312142956`）
    - `deep`：`sink_guard = 214751942062`（`--snapshot-every 100`：`214792206398`）
    - `churn`：`sink_guard = 55836060636`
    - `auction`：`sink_guard = 77310920353`

---

## 二、阶段 1 基线：`OrderPool + std::unordered_map + std::map`

落地 [`OrderPool`](../include/orderflow_engine/order_pool.h)（4096 槽位分段连续块 + LIFO Free-List）替换逐笔 `new`/`delete` 后的基线成绩（`order_index_` 未做 `reserve`）：

| 场景 | 终态活跃单 | Median 耗时 | Median 吞吐量 | Median ns/ev | P50 (ns/ev) | P99 (ns/ev) | P99.9 (ns/ev) | Max (ns/ev) |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `normal` | 4,996 | 27.03 ms | 37.00 M/s | 27.03 | 26.70 | 37.77 | 125.89 | 327.47 |
| `deep` | 99,998 | 41.63 ms | 24.02 M/s | 41.63 | 42.31 | 69.00 | 184.74 | 4478.52 |
| `churn` | 300 | 25.07 ms | 39.89 M/s | 25.07 | 24.73 | 35.81 | 121.58 | 317.70 |
| `auction` | 4,989 | 24.11 ms | 41.47 M/s | 24.11 | 24.09 | 35.80 | 107.75 | 909.50 |

---

## 三、实验一：HashMap 四端横向对比

固定 **`OrderPool` + `std::map` 价位表 + 构造预留 `order_index_.reserve(4096)`**，通过 `ORDERFLOW_ENGINE_HASH_MAP` 切换 [`detail::FlatHashMap`](../include/orderflow_engine/detail/hash_map.h) 后端对比：

### 1. `normal`（常规连续竞价，终态活跃单 4,996）

| 后端 | Median 耗时 | Median 吞吐量 | vs `std` | P50 (ns/ev) | P99 (ns/ev) | P99.9 (ns/ev) | Max (ns/ev) |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `std::unordered_map` | 25.08 ms | 39.88 M/s | 1.00x | 25.39 | 35.16 | 111.33 | 408.84 |
| `ankerl::unordered_dense::map` | 21.37 ms | 46.80 M/s | 1.17x | 21.48 | 30.59 | **96.36** | **322.27** |
| `absl::flat_hash_map` | 22.12 ms | 45.20 M/s | 1.13x | 20.84 | 30.61 | 573.98 | 685.55 |
| **`boost::unordered_flat_map`** | **14.67 ms** | **68.16 M/s** | **1.71x** | **14.31** | **20.84** | 138.29 | 369.14 |

### 2. `deep`（深度挂单，终态活跃单 99,998，`initial_capacity = 4096`）

| 后端 | Median 耗时 | Median 吞吐量 | vs `std` | P50 (ns/ev) | P99 (ns/ev) | P99.9 (ns/ev) | Max (ns/ev) |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `std::unordered_map` | 38.93 ms | 25.69 M/s | 1.00x | 37.77 | 74.22 | 205.49 | 5957.03 |
| `ankerl::unordered_dense::map` | 34.50 ms | 28.98 M/s | 1.13x | 35.80 | 72.75 | 189.63 | **1462.89** |
| `absl::flat_hash_map` | 29.72 ms | 33.65 M/s | 1.31x | 25.39 | **41.02** | 206.06 | 10108.72 |
| **`boost::unordered_flat_map`** | **21.48 ms** | **46.55 M/s** | **1.81x** | **20.83** | 42.31 | **122.48** | 7232.42 |

### 3. `churn`（高频撤单周转，终态活跃单 300）

| 后端 | Median 耗时 | Median 吞吐量 | vs `std` | P50 (ns/ev) | P99 (ns/ev) | P99.9 (ns/ev) | Max (ns/ev) |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `std::unordered_map` | 20.60 ms | 48.55 M/s | 1.00x | 20.19 | 28.66 | 105.07 | **271.48** |
| `ankerl::unordered_dense::map` | 17.17 ms | 58.23 M/s | 1.20x | 16.92 | 26.03 | **33.20** | 345.05 |
| **`absl::flat_hash_map`** | **16.74 ms** | **59.75 M/s** | **1.23x** | 16.92 | **24.73** | 98.80 | 729.16 |
| `boost::unordered_flat_map` | 16.85 ms | 59.35 M/s | 1.22x | **16.28** | 24.75 | 130.70 | 511.72 |

### 4. `auction`（集合竞价过渡，终态活跃单 4,989）

| 后端 | Median 耗时 | Median 吞吐量 | vs `std` | P50 (ns/ev) | P99 (ns/ev) | P99.9 (ns/ev) | Max (ns/ev) |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `std::unordered_map` | 22.85 ms | 43.76 M/s | 1.00x | 22.80 | 39.72 | 118.41 | 1121.75 |
| `ankerl::unordered_dense::map` | 16.39 ms | 61.00 M/s | 1.39x | 16.28 | **26.69** | 117.68 | **910.81** |
| `absl::flat_hash_map` | 19.01 ms | 52.60 M/s | 1.20x | 20.17 | 28.00 | **113.53** | 1863.28 |
| **`boost::unordered_flat_map`** | **15.31 ms** | **65.30 M/s** | **1.49x** | **15.62** | 35.80 | 150.25 | 3945.97 |

### 5. `deep` 场景 `initial_capacity` 消除 Rehash 尖峰（`boost::unordered_flat_map`）

| `initial_capacity` | Median 吞吐量 | Best 吞吐量 | P50 (ns/ev) | P99 (ns/ev) | Max (ns/ev) |
| :--- | ---: | ---: | ---: | ---: | ---: |
| `4096`（默认） | 49.93 M/s | 50.30 M/s | 18.23 | 33.05 | 7278.00 |
| **`131072`** | 49.64 M/s | **55.01 M/s** | 18.23 | 49.48 | **807.94** |

- **结论**：`boost::unordered_flat_map`（header-only，ARM64 NEON 并行探测）在常规、深度与集合竞价场景下大幅领跑（`1.49x–1.81x`），选定为 `ORDERFLOW_ENGINE_HASH_MAP` 默认值；大深度盘口通过 `OrderBook(initial_capacity)` 预留容量可将 `Max` 延迟尖峰降低约 9 倍。

---

## 四、实验二：PriceLevel 价位表四端横向对比

固定 **`OrderPool` + `boost::unordered_flat_map`**，通过 `ORDERFLOW_ENGINE_PRICE_LEVEL` 切换 [`detail::PriceLevelSide`](../include/orderflow_engine/detail/price_level_side.h) 实现对比：

### 1. 纯回放吞吐量（`--snapshot-every 0`，`deep` 使用 `--initial-capacity 131072`）

| 价位表后端 | `normal` | `deep` (`cap=131072`) | `churn` | `auction` |
| :--- | ---: | ---: | ---: | ---: |
| `std::map`（对照组） | 54.58 M/s (18.32 ns) | 43.35 M/s (23.07 ns) | 51.94 M/s (19.25 ns) | 52.49 M/s (19.05 ns) |
| `flat_soa`（移除 `Order::level`） | 47.48 M/s (21.06 ns) | 37.13 M/s (26.93 ns) | 47.77 M/s (20.93 ns) | 46.22 M/s (21.64 ns) |
| `flat_pool`（有序数组 + 池） | 59.37 M/s (16.84 ns) | 45.10 M/s (22.17 ns) | 55.88 M/s (17.90 ns) | 56.97 M/s (17.55 ns) |
| **`tick_array`（直接数组 + 位图）** | **64.09 M/s (15.60 ns)** | **51.77 M/s (19.32 ns)** | **65.99 M/s (15.15 ns)** | **60.39 M/s (16.56 ns)** |

### 2. 回放 + 每 100 笔读取前 10 档快照（`--snapshot-every 100`）

| 价位表后端 | `normal` Median | `normal` P99 | `deep` (`cap=131072`) Median | `deep` P99 |
| :--- | ---: | ---: | ---: | ---: |
| `std::map` | 54.25 M/s (18.43 ns) | 26.03 ns | 43.18 M/s (23.16 ns) | 35.81 ns |
| `flat_soa` | 46.97 M/s (21.29 ns) | 29.94 ns | 35.55 M/s (28.13 ns) | 44.28 ns |
| `flat_pool` | 59.37 M/s (16.84 ns) | 24.75 ns | 44.86 M/s (22.29 ns) | 46.22 ns |
| **`tick_array`** | **58.79 M/s (17.01 ns)** | **21.48 ns** | **50.17 M/s (19.93 ns)** | **31.91 ns** |

- **关键结论**：
  1. **必须保留 `Order::level` $O(1)$ 回指**：`flat_soa` 虽然将 `Order` 从 72B 压到 64B，但撤单与部分成交占总事件 50% 以上，每次定位价位都要搜表，导致整体反而慢于 `std::map`。
  2. **`tick_array` 全面胜出**：在 4 个场景下相比 `std::map` 提速 **15%–27%**，`ADD`/`CANCEL`/`EXECUTE` 全路径严格 $O(1)$，越界/非整 tick 自动降级 `overflow_`，且 `OrderBook::reset()` 仅清零脏位图字实现跨标的零 `memset` 复用，最终选定为 `ORDERFLOW_ENGINE_PRICE_LEVEL` 默认值。

---

## 五、真实市场数据实测（`Quant_Data` `2025-01-02`）

从 `Quant_Data/asset/` 导出 `2025-01-02` 真实 A 股股票与创业板 ETF 逐笔事件流（均已校验 `is_good = true`、`ob_state = 0`），在默认全链路（**`OrderPool + boost::unordered_flat_map + tick_array`**）下实测：

### 1. 默认架构实测吞吐与延迟

| 标的 | 事件数 | `tick_size` | 纯回放 Median | 纯回放 P99 | `--snapshot-every 100` Median | `--snapshot-every 100` P99 |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `300750.SZ`（宁德时代） | 419,587 | 100 | **65.95 M/s** (15.16 ns) | 24.73 ns | **63.11 M/s** (15.84 ns) | 24.09 ns |
| `000858.SZ`（五粮液） | 419,222 | 100 | **66.57 M/s** (15.02 ns) | 27.34 ns | **64.95 M/s** (15.40 ns) | 26.05 ns |
| `000001.SZ`（平安银行） | 384,221 | 100 | **88.34 M/s** (11.32 ns) | 21.48 ns | **85.61 M/s** (11.68 ns) | 20.17 ns |
| `600000.SH`（浦发银行） | 139,780 | 100 | **81.06 M/s** (12.34 ns) | 18.23 ns | **78.91 M/s** (12.67 ns) | 16.28 ns |
| `159915.SZ`（创业板 ETF） | 959,693 | **10** | **74.07 M/s** (13.50 ns) | 21.48 ns | **79.17 M/s** (12.63 ns) | 19.53 ns |

### 2. 真实数据上的优化前后对比与 `tick_size` 效果

| 架构组合 | `300750.SZ`（股票，tick=100） | `159915.SZ`（ETF，tick=10） |
| :--- | ---: | ---: |
| `OrderPool + std::unordered_map + std::map` | 30.51 M/s (32.77 ns) | 43.45 M/s (23.02 ns) |
| `OrderPool + boost + std::map` | 35.49 M/s (28.18 ns) | 61.19 M/s (16.34 ns) |
| `OrderPool + boost + flat_pool` | 44.86 M/s (22.29 ns) | 69.99 M/s (14.29 ns) |
| **`OrderPool + boost + tick_array`（默认）** | **65.95 M/s (15.16 ns)** | **74.07 M/s (Best 80.81 M/s)** |

> 注：未传入 `tick_size = 10` 前，`159915.SZ` 因 0.001 元档位无法被默认 `100` 整除而走 `overflow_`（59.45 M/s）；传入 `OrderBook(..., /*tick_size=*/10)` 后直接命中 `tick_array` 快路径，吞吐提升至 **74.07–79.17 M/s**（Best **80.81 M/s**）。

---

## 六、复现命令

```bash
# 默认配置（boost + tick_array）
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release -j
ctest --test-dir build/release --output-on-failure

# 切换不同组合跑对比（示例：ankerl + flat_pool）
cmake -S . -B build/bench-custom -DCMAKE_BUILD_TYPE=Release \
  -DORDERFLOW_ENGINE_HASH_MAP=ankerl \
  -DORDERFLOW_ENGINE_PRICE_LEVEL=flat_pool
cmake --build build/bench-custom -j
./build/bench-custom/libs/orderflow_engine/benchmarks/orderflow_replay_bench --scenario normal --snapshot-every 100
```
