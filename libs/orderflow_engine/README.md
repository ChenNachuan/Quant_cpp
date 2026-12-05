# Orderflow_engine

基于 C++20 的高性能订单流与限价订单簿（LOB）重建引擎：从 A 股 L2/L3 逐笔数据重建完整订单簿，并提取盘口微观结构因子。

## 项目定位

`Orderflow_engine` 作为量化研究架构中的底层 C++ 计算内核，由上层平台因子层（`Quant_Platform`）通过 Python 绑定调用：

- **上游输入**：经过清洗与沪深格式归一化的逐笔事件流（`Event`）
- **核心引擎**：实时维护买卖双侧限价订单簿（`OrderBook` / `PriceLevel` / `Order`）与竞价状态机
- **下游输出**：按固定采样周期提取盘口微观结构快照特征（19 维特征），供分钟频因子聚合与研究使用

## 当前进度

- **已完成**
  - CMake 构建系统（C++20，自动识别 `include/` 与 `src/`，支持静态库/头文件库自适应）
  - 核心基础类型定义（[types.h](include/orderflow_engine/types.h)：`EventType`、`Side`、`Event`）
  - 订单节点结构（[order.h](include/orderflow_engine/order.h)：`Order` 节点、侵入式双向指针 `prev`/`next` 与价位回指 `void* level`）
  - 内存池（[order_pool.h](include/orderflow_engine/order_pool.h)：`OrderPool` 分段连续块 + LIFO 空闲链表，C++20 `std::construct_at` / `std::destroy_at` 生命周期管理）
  - 价位队列管理（[price_level.h](include/orderflow_engine/price_level.h)、[price_level.cpp](src/price_level.cpp)：`PriceLevel` 侵入式双向链表与增量量价维护 `add_order` / `reduce_order` / `remove_order`）
  - 可插拔扁平哈希索引（[hash_map.h](include/orderflow_engine/detail/hash_map.h)：默认 `boost::unordered_flat_map`，支持编译期切换 `ankerl` / `absl` / `std`）
  - 扁平化价位表（[price_level_side.h](include/orderflow_engine/detail/price_level_side.h)：默认 `tick_array` 直接数组 + 两级 64 位位图，支持编译期切换 `flat_pool` / `flat_soa` / `map`）
  - 订单簿引擎（[order_book.h](include/orderflow_engine/order_book.h)、[order_book.cpp](src/order_book.cpp)：`apply`、`reset`、`on_add`、`on_cancel`、`on_execute`、`pending_trade_` 乱序兜底、三段集合竞价状态机与 `initial_capacity` 预分配）
  - 单元测试套件（[test_order_book.cpp](tests/test_order_book.cpp)、[test_order_pool.cpp](tests/test_order_pool.cpp)、[test_price_level_side.cpp](tests/test_price_level_side.cpp)：基于 GoogleTest，覆盖盘口全路径、对象池压测与价位表随机对拍）
  - 回放基准与快照校验工具（[replay_benchmark.cpp](benchmarks/replay_benchmark.cpp)、[verify_snapshots.cpp](benchmarks/verify_snapshots.cpp)）
  - 特征提取器（[features.h](include/orderflow_engine/features.h)、[features.cpp](src/features.cpp)）：固定 160B 的 `BookSnapshot` POD 与无状态 `FeatureExtractor`
  - 特征单元测试（[test_features.cpp](tests/test_features.cpp)）：手算深度、OLS、交叉盘口与时间转换
  - Python 绑定（[`../../python`](../../python)）：pybind11/NumPy 结构化数组接口与 Python `unittest`

## 目录结构

```text
Orderflow_engine/
├── CMakeLists.txt
├── README.md
├── docs/
│   ├── DESIGN.md           # 架构设计与工程边界
│   ├── BENCHMARKS.md       # HashMap 与价位表横向评测报告
│   ├── DATA_CONTRACT.md    # 原始数据契约与清洗归一规则
│   ├── FEATURES.md         # 19 个微观结构特征定义与约束
│   └── TESTING.md          # 单元测试场景与快照对拍验证方案
├── include/
│   └── orderflow_engine/
│       ├── detail/
│       │   ├── hash_map.h              # 编译期可切换 FlatHashMap 适配层
│       │   ├── price_level_side.h      # 编译期可切换 PriceLevelSide 分发头
│       │   ├── price_level_side_tick.h # tick_array 直接数组 + 两级位图后端（默认）
│       │   ├── price_level_side_pool.h # flat_pool 有序数组 + PriceLevelPool 后端
│       │   ├── price_level_side_soa.h  # flat_soa 紧凑 SoA 数组后端
│       │   └── price_level_side_map.h  # std::map 对照后端
│       ├── types.h             # EventType, Side, Event
│       ├── features.h          # 160B BookSnapshot 与 FeatureExtractor
│       ├── order.h             # Order 活跃挂单节点
│       ├── order_pool.h        # OrderPool 分段对象池
│       ├── price_level.h       # PriceLevel 单价位 FIFO 队列
│       └── order_book.h        # OrderBook 订单簿接口
├── src/
│   ├── price_level.cpp         # PriceLevel 实现
│   ├── order_book.cpp          # OrderBook 实现
│   └── features.cpp            # 19 维特征实现
├── tests/
│   ├── CMakeLists.txt
│   ├── test_order_book.cpp     # OrderBook 单元测试（GoogleTest）
│   ├── test_order_pool.cpp     # OrderPool 单元测试（GoogleTest）
│   ├── test_price_level_side.cpp # PriceLevelSide 单元测试（GoogleTest）
│   └── test_features.cpp       # 特征提取单元测试
├── benchmarks/
│   ├── CMakeLists.txt
│   ├── event_source.h/.cpp     # Mock 与文件事件源
│   ├── replay_benchmark.cpp    # 吞吐与尾部延迟回放基准
│   └── verify_snapshots.cpp    # 快照一致性校验 CLI
└── ../../python/               # pybind11 Python 扩展与 unittest
```

## 依赖环境

- **核心 C++ 引擎**：CMake >= 3.20、支持 C++20 的编译器（Clang / GCC / MSVC）
- **哈希表后端**（由 `ORDERFLOW_ENGINE_HASH_MAP` 控制）：
  - `boost`（默认）：优先 `find_package(Boost 1.81 CONFIG)` 使用本机 `Boost::headers`（如 `brew install boost`），未安装时由 `FetchContent` 自动拉取；
  - `ankerl`：由 `FetchContent` 自动拉取 `martinus/unordered_dense v4.5.0`；
  - `absl`：优先 `find_package(absl)`，未安装时由 `FetchContent` 拉取 `abseil-cpp 20250127.0`；
  - `std`：零第三方依赖（`std::unordered_map`）。
- **单元测试**：GoogleTest（优先查找本地已安装的 `GTest`，未安装时由 CMake `FetchContent` 自动拉取 `v1.15.2`）
- **Python 集成层**：Python 3.10+、`pybind11`（Python 3.14 使用 v3.0.1）、NumPy、PyArrow

## 构建与测试

### 编译构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

### CMake 构建选项

| 选项 | 默认值 | 说明 |
| :--- | :--- | :--- |
| `ORDERFLOW_ENGINE_BUILD_TESTS` | 顶层构建为 `ON`，子项目引入为 `OFF` | 构建单元测试 |
| `ORDERFLOW_ENGINE_BUILD_BENCHMARKS` | 顶层构建为 `ON`，子项目引入为 `OFF` | 构建基准与快照校验程序 |
| `ORDERFLOW_ENGINE_BUILD_EXAMPLES` | `OFF` | 构建示例程序（需存在 `examples/CMakeLists.txt`） |
| `ORDERFLOW_ENGINE_ENABLE_WARNINGS` | `ON` | 为静态库目标启用严格编译警告（`-Wall -Wextra -Wpedantic`） |
| `ORDERFLOW_ENGINE_HASH_MAP` | `boost` | 订单索引哈希表后端：`boost` \| `ankerl` \| `absl` \| `std` |
| `ORDERFLOW_ENGINE_PRICE_LEVEL` | `tick_array` | 价位表容器后端：`tick_array` \| `flat_pool` \| `flat_soa` \| `map` |

### 运行基准测试

```bash
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release -j
./build/release/libs/orderflow_engine/benchmarks/orderflow_replay_bench --scenario normal
# 大深度盘口可指定 --initial-capacity 131072；--snapshot-every 100 可测 19 维特征快照采样
./build/release/libs/orderflow_engine/benchmarks/orderflow_replay_bench --scenario deep --initial-capacity 131072 --snapshot-every 100
# ETF（0.001 元最小变动价位）可指定 --tick-size 10
./build/release/libs/orderflow_engine/benchmarks/orderflow_replay_bench --input <etf.bin> --tick-size 10 --snapshot-every 100
```

### 运行测试

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DORDERFLOW_ENGINE_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure -V
```

### 作为子项目集成

```cmake
add_subdirectory(Orderflow_engine)
target_link_libraries(your_target PRIVATE orderflow_engine::orderflow_engine)
```

## 项目文档

- [架构与设计决策](docs/DESIGN.md)：四层结构、核心数据结构选型、事件处理路径、竞价状态机与优化路线
- [性能评测与选型实验报告](docs/BENCHMARKS.md)：`OrderPool`、四端 `FlatHashMap` 与四端 `PriceLevelSide` 完整实测对比数据
- [数据契约与清洗规则](docs/DATA_CONTRACT.md)：`cn_tick_l2` 三表字段、沪深市场差异、归一规则与时段边界
- [微观结构特征定义](docs/FEATURES.md)：19 个盘口特征的定义、计算公式、采样频率与值域约束
- [验证方案](docs/TESTING.md)：10 个核心单元测试场景、十档快照对拍基准与最小手算序列
