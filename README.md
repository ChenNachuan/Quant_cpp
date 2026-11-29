# Quant_cpp

基于 C++20 的高性能量化研究与市场微观结构计算 Monorepo。

## 目录结构

```text
Quant_cpp/
├── CMakeLists.txt          # Monorepo 根级 CMake 编排
├── CMakePresets.json       # Debug / Release 构建与测试预设
├── cmake/                  # 公共 CMake 模块（编译警告、第三方依赖）
├── libs/
│   └── orderflow_engine/   # 高性能订单流与限价订单簿（LOB）重建引擎
├── apps/                   # 可执行程序与 CLI 工具（规划中）
├── python/                 # pybind11 Python 绑定层（规划中）
└── docs/                   # 跨模块架构与开发文档索引
```

## 快速构建与测试

### 使用 CMakePresets（推荐）

```bash
# Debug 构建与单元测试
cmake --preset debug
cmake --build --preset debug
ctest --preset debug

# Release 构建（含 Benchmark）
cmake --preset release
cmake --build --preset release
```

### 子项目独立构建

`libs/orderflow_engine` 仍支持独立配置与构建：

```bash
cmake -S libs/orderflow_engine -B build/orderflow_only -DCMAKE_BUILD_TYPE=Release
cmake --build build/orderflow_only
ctest --test-dir build/orderflow_only --output-on-failure
```

## 文档

- [文档索引](docs/README.md)
- [Orderflow_engine 详细说明](libs/orderflow_engine/README.md)
