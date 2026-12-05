cmake_minimum_required(VERSION 3.20)

project(Quant_cpp
    VERSION 0.1.0
    DESCRIPTION "High-performance C++20 quantitative research and market microstructure monorepo"
    LANGUAGES CXX
)

# ------------------------------------------------------------------------------
# Global C++ Settings
# ------------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ------------------------------------------------------------------------------
# Monorepo Options
# ------------------------------------------------------------------------------
option(QUANT_CPP_BUILD_TESTS      "Build unit tests across all subprojects" ON)
option(QUANT_CPP_BUILD_BENCHMARKS "Build benchmark programs" ON)
option(QUANT_CPP_BUILD_EXAMPLES   "Build example programs" OFF)
option(QUANT_CPP_ENABLE_WARNINGS  "Enable strict compiler warnings" ON)
option(QUANT_CPP_BUILD_PYTHON     "Build pybind11 Python bindings" OFF)

# ------------------------------------------------------------------------------
# Shared CMake Modules
# ------------------------------------------------------------------------------
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Dependencies)

if(QUANT_CPP_BUILD_TESTS)
    enable_testing()
    quant_cpp_ensure_gtest()
endif()

# ------------------------------------------------------------------------------
# Subprojects: C++ Core Libraries
# ------------------------------------------------------------------------------
set(ORDERFLOW_ENGINE_BUILD_TESTS      ${QUANT_CPP_BUILD_TESTS}      CACHE BOOL "" FORCE)
set(ORDERFLOW_ENGINE_BUILD_BENCHMARKS ${QUANT_CPP_BUILD_BENCHMARKS} CACHE BOOL "" FORCE)
set(ORDERFLOW_ENGINE_BUILD_EXAMPLES   ${QUANT_CPP_BUILD_EXAMPLES}   CACHE BOOL "" FORCE)
set(ORDERFLOW_ENGINE_ENABLE_WARNINGS  ${QUANT_CPP_ENABLE_WARNINGS}  CACHE BOOL "" FORCE)

add_subdirectory(libs/orderflow_engine)

if(QUANT_CPP_BUILD_PYTHON)
    get_target_property(_orderflow_engine_type orderflow_engine TYPE)
    if(NOT _orderflow_engine_type STREQUAL "INTERFACE_LIBRARY")
        set_target_properties(orderflow_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endif()
    quant_cpp_ensure_pybind11()
    add_subdirectory(python)
endif()
