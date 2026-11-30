# 架构与设计决策

本文档定义 `Orderflow_engine` 的核心分层结构、关键数据结构选型、事件驱动路径以及工程演进边界。

---

## 一、四层核心架构

引擎按职责由底向上划分为四个层次，严格隔离数据载体与状态管理逻辑：

| 层次 | 对应类型 | 职责边界 |
| :--- | :--- | :--- |
| **输入事件层** | `Event`（`EventType`, `Side`） | 只读的标准化行情输入契约，表达单条新增、撤单或成交动作；不包含任何订单簿内部状态 |
| **挂单节点层** | `Order` | 簿中单个活跃挂单的数据载体，保存订单标识、价格、剩余量、原始申报量、方向以及链表/回指指针 |
| **价位队列层** | `PriceLevel` | 维护单一价格档位上的 FIFO 挂单队列，负责保证链表的指针封闭性以及 `total_volume` / `order_count` 的原子同步更新；不感知订单簿全局索引与内存分配 |
| **订单簿控制层** | `OrderBook` | 唯一对外事件入口；负责全局 `order_id` 索引、买卖两侧有序价位表、乱序 `pending_trades` 兜底、竞价状态切换、异常检测与节点生命周期管理 |

---

## 二、核心设计决策

1. **定点整数表示价格（`int64_t`，放大 `10000` 倍）**
   - 直接承接原始数据万分之一元整数精度（A 股最小变动价位 `0.01` 元对应 `100` 单位），彻底避免浮点数舍入误差与价格键比对不稳定问题。
2. **有符号整数表示数量与计数（`int64_t`）**
   - `volume`、`original_volume` 与 `order_count` 均采用有符号 `int64_t`，防止异常扣减时发生无符号下溢回绕（静默变成极大正数），便于在 Debug 断言与运行期直接捕获负值异常。
3. **`PriceLevel` 采用侵入式双向链表**
   - 将 `prev` / `next` 指针直接嵌入 `Order` 节点，`PriceLevel` 仅持有 `head_` 和 `tail_`。相比 `std::list` 省去每次入队/出队的额外节点堆分配，同时保证队尾追加与任意位置摘除均为严格 $O(1)$。
4. **`Order` 内嵌 `void* level` 回指所属 `PriceLevel`**
   - 撤单或成交时通过 `order_id` 拿到 `Order*` 后，顺着 `level` 回指即可在 $O(1)$ 时间内直接定位到对应 `PriceLevel`，无需再到价位映射表中执行一次 $O(\log N)$ 的价格查找。
5. **买卖两侧价位表采用扁平化容器 `detail::PriceLevelSide`（默认 `tick_array`）**
   - 通过 [`detail/price_level_side.h`](../include/orderflow_engine/detail/price_level_side.h) 与 CMake 选项 `ORDERFLOW_ENGINE_PRICE_LEVEL` 支持编译期切换 `tick_array`（默认）/ `flat_pool` / `flat_soa` / `map`。
   - 默认后端 `tick_array` 为每侧分配 8192 档直接偏移数组（可配置 `tick_size`，默认 `100` 对应股票 0.01 元，ETF 可传 `10` 对应 0.001 元；首次写入居中锚定）+ 两级 64 位位图（`std::countl_zero` / `std::countr_zero` 跳空档），`ADD`/`CANCEL`/`EXECUTE` 全路径均为严格 $O(1)$ 下标/指针直达；越界涨跌停或非整 tick 自动降级到 `std::map` `overflow_`。
   - `OrderBook::reset(int64_t tick_size = 0)` 支持跨标的/跨交易日实例复用：`tick_array` 仅遍历两级摘要位图中置 1 的脏字清零（不 `memset` 512 KB 槽位数组），并在下一只标的首笔入簿时自动重新锚定价格窗口。
6. **全局订单索引采用 `detail::FlatHashMap`（默认 `boost::unordered_flat_map`）**
   - 维护 `order_id -> Order*` 映射，确保每笔 `CANCEL` 与 `EXECUTE` 都能在平均 $O(1)$ 时间内定位目标订单。
   - 通过 [`detail/hash_map.h`](../include/orderflow_engine/detail/hash_map.h) 与 CMake 选项 `ORDERFLOW_ENGINE_HASH_MAP` 支持编译期切换后端（`boost` / `ankerl` / `absl` / `std`），默认选用实测吞吐最优的 `boost::unordered_flat_map`。
   - `OrderBook` 构造函数提供可选参数 `explicit OrderBook(size_t initial_capacity = 4096, int64_t tick_size = 100)` 对 `order_index_` 做初始 `reserve`；对大深度盘口（如 10 万活跃挂单）可传入更大的初始容量以消除回放途中的动态 rehash 尖峰。
7. **增量维护价位汇总量**
   - `PriceLevel` 在每次 `add_order` / `reduce_order` / `remove_order` 时同步加减 `tol_volume_` 与 `order_count_`，特征提取器读取任意价位深度只需 $O(1)$ 访问，无需遍历链表求和。
8. **`pending_trades` 乱序成交兜底**
   - 在上交所逐笔流中，成交事件偶发先于对应的委托事件到达。当 `EXECUTE` 在 `order_index` 中找不到目标订单时，先按 `order_id` 将成交量暂存到 `pending_trades`；待后续 `ADD` 到达时优先扣除提前成交量，仅将剩余有效量挂入订单簿。
9. **`OrderPool` 分段对象池内存管理**
   - [`OrderPool`](../include/orderflow_engine/order_pool.h) 采用“分段连续内存块（Chunked Slab，默认 `4096` 槽/块）+ 侵入式 LIFO 空闲链表（Free-List）”替代逐笔 `new`/`delete`。
   - 旧块永不搬迁，确保 `PriceLevel` 与 `order_index_` 持有的 `Order*` 指针在池扩容期间 100% 稳定；`Slot` 通过 `union { Slot* next_free; Order order; }` 配合 C++20 `std::construct_at` / `std::destroy_at` 实现零额外内存开销的生命周期管理；`~OrderBook() = default` 按块释放内存，析构复杂度从 $O(N)$ 降至 $O(\text{块数})$。

---

## 三、事件处理三条路径

所有行情事件通过 `OrderBook::apply(Event)` 统一入口进入，先更新竞价状态机，再按事件类型分派：

### 1. `ADD`（新增委托）
1. 校验委托量 `volume > 0`、方向有效且 `order_id` 未重复存在。
2. 检查 `pending_trades` 中是否存在该 `order_id` 的提前成交记录；若有则取出并扣减，若扣减后剩余量 `<= 0` 则直接结束（`< 0` 时标记异常），不入簿。
3. 分配并初始化 `Order` 节点（填入 `order_id`、`timestamp`、`price`、剩余 `volume`、`original_volume`、`side`）。
4. 根据 `side` 选择 `bids` 或 `asks`，查找或新建对应价格的 `PriceLevel`。
5. 调用 `PriceLevel::add_order` 将节点挂入队尾、绑定 `level` 回指并更新价位汇总量。
6. 将 `order_id -> Order*` 写入 `order_index`。

### 2. `CANCEL`（撤单）
1. 在 `order_index` 中查找 `order_id`；若不存在则标记订单簿异常状态（`is_good = false`）并返回。
2. 取出 `Order*` 及其 `level` 回指指向的 `PriceLevel*`。
3. 调用 `PriceLevel::remove_order` 将节点从侵入式链表摘除，并扣减 `tol_volume_` 与 `order_count_`。
4. 若该 `PriceLevel` 已空（`is_empty()`），将其从对应的 `bids` 或 `asks` 价位表中删除。
5. 从 `order_index` 移除该 `order_id`，并释放 `Order` 节点。

### 3. `EXECUTE`（成交）
1. 在 `order_index` 中查找 `order_id`；若不存在，视作乱序到达的提前成交，将本次成交量累加到 `pending_trades[order_id]` 后返回。
2. 校验订单剩余量是否足够（`order->volume >= e.volume`）；若不足则发生负值异常，标记 `is_good = false` 并返回。
3. 通过 `level` 回指找到 `PriceLevel*`，调用 `PriceLevel::reduce_order` 同步扣减订单剩余量与价位总量。
4. 若扣减后 `order->volume == 0`，调用 `PriceLevel::remove_order` 摘除节点；若价位变空则从 `bids`/`asks` 删除，随后清理 `order_index` 并释放节点。

---

## 四、集合竞价状态机

引擎依据事件时间戳（纳秒精度日内时间）维护三段交易状态：

| 时段 | 竞价状态 | 处理策略 |
| :--- | :--- | :--- |
| **09:15:00 – 09:30:00** | 开盘集合竞价（`in_batch_auction = true`） | 正常维护委托入簿与撤单，但不判定盘口交叉为异常 |
| **09:30:00 – 14:57:00** | 连续竞价（`in_batch_auction = false`） | 每次事件后校验 `best_bid < best_ask`；若出现买一大于等于卖一（crossed book），累加异常计数 `ob_state`；恢复正常后重置 `ob_state = 0` |
| **14:57:00 – 15:00:00** | 收盘集合竞价（`in_batch_auction = true`） | 简化处理：跳过委托入簿或仅保留连续竞价末态用于特征输出 |

---

## 五、工程边界与取舍

为控制复杂度并聚焦离线因子研究，当前版本明确界定如下边界：

- **当前实现范围**：
  - 支持限价委托（含清洗层已转为限价的本方最优委托）的增、删、减处理；
  - `void* level` 的 $O(1)$ 价位回指与 `PriceLevel` 增量统计；
  - `pending_trades` 乱序成交兜底与负值防御检测；
  - 三段式集合竞价状态机与交叉盘口异常计数。
- **刻意不做的特性**：
  - 不处理实盘市价单自动转限价或跨档扫单撮合（A 股逐笔成交已由交易所拆分完毕，市价单占比极低且已在清洗层处理）；
  - 不维护收盘集合竞价（14:57 后）的挂单队列；
  - 不强制做 64 字节 cache-line 对齐（当前面向离线单线程回放，不存在多线程伪共享）；
  - 不实现订单排队位置查询（`GetQueuePosition`），仅聚焦盘口微观结构特征提取。

---

## 六、性能优化进展与后续方向

1. **已完成 — 内存分配优化（`OrderPool`）**：已将 `Order` 的 `new`/`delete` 替换为基于分段连续内存块的 `free-list` 对象池（[`OrderPool`](../include/orderflow_engine/order_pool.h)），消除频繁系统堆分配与 $O(N)$ 析构开销。
2. **已完成 — 订单哈希索引优化（`detail::FlatHashMap`）**：已通过编译期可切换适配层对比 `std::unordered_map`、`ankerl::unordered_dense::map`、`absl::flat_hash_map` 与 `boost::unordered_flat_map`。在 AppleClang 21 ARM64（`-O3`，100 万事件回放，`OrderPool` + `reserve(4096)`）实测中位数吞吐（M events/s）如下：
   - `normal`（4,996 活跃单）：`std` 39.88 / `ankerl` 46.80 / `absl` 45.20 / **`boost` 68.16**（1.71x）
   - `deep`（99,998 活跃单）：`std` 25.69 / `ankerl` 28.98 / `absl` 33.65 / **`boost` 46.55**（1.81x）
   - `churn`（高频撤单）：`std` 48.55 / `ankerl` 58.23 / **`absl` 59.75** / `boost` 59.35（1.22x）
   - `auction`（集合竞价过渡）：`std` 43.76 / `ankerl` 61.00 / `absl` 52.60 / **`boost` 65.30**（1.49x）
   - 综合吞吐与 header-only 工程代价，默认选定 `boost::unordered_flat_map`；同时 `deep` 场景下将 `initial_capacity` 从 `4096` 调大至 `131072` 可消除回放中途 rehash，使 `Max` 批次延迟峰值从 ~7.28 μs 降至 ~0.81 μs。
3. **已完成 — 价位表容器优化（`detail::PriceLevelSide`）**：对比 `std::map`、`flat_soa`（移除 `Order::level`）、`flat_pool`（有序数组 + `PriceLevelPool`）与 `tick_array`（直接偏移数组 + 64 位两级位图）。在固定 `OrderPool` + `boost::unordered_flat_map` 下（100 万事件回放，`deep` 指定 `--initial-capacity 131072`）：
   - 纯回放中位数吞吐（M events/s）：
     - `normal`：`map` 54.58 / `flat_soa` 47.48 / `flat_pool` 59.37 / **`tick_array` 64.09**（1.17x）
     - `deep`：`map` 43.35 / `flat_soa` 37.13 / `flat_pool` 45.10 / **`tick_array` 51.77**（1.19x）
     - `churn`：`map` 51.94 / `flat_soa` 47.77 / `flat_pool` 55.88 / **`tick_array` 65.99**（1.27x）
     - `auction`：`map` 52.49 / `flat_soa` 46.22 / `flat_pool` 56.97 / **`tick_array` 60.39**（1.15x）
   - `--snapshot-every 100`（每 100 笔读取前 10 档）：`normal` 下 `tick_array` 达 **58.79 M/s**（P99 = 21.48 ns），`deep` 下达 **50.17 M/s**（P99 = 31.91 ns）。
   - 实测表明保留 `Order::level` $O(1)$ 直达至关重要（`flat_soa` 每次撤单/成交搜表反而慢于 `std::map`），最终选定 `tick_array` 作为默认后端。
   - **真实市场数据实测（`Quant_Data` `2025-01-02`）**：在默认全链路（`OrderPool + boost::unordered_flat_map + tick_array`）下，A 股代表性股票（`300750.SZ` / `000858.SZ` / `000001.SZ` / `600000.SH`）达到 **65.95–88.34 M events/s**（`300750.SZ` 相比 `std::unordered_map + std::map` 提速 **2.16x**）；创业板 ETF `159915.SZ`（95.9 万笔，传入 `tick_size = 10`）达到 **74.07–79.17 M events/s**（Best **80.81 M/s**）。
   - 两次横向实验及真实数据实测的完整吞吐、延迟分位数（P50 / P99 / P99.9 / Max）及复现命令详见 [性能评测与选型实验报告](BENCHMARKS.md)。
4. **后续 — 快照懒更新与特征提取器**：在高频逐笔事件流中仅标记脏状态，仅当到达固定采样间隔需要输出特征时才读取盘口前 $N$ 档。
