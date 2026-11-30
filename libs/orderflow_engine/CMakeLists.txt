cmake_minimum_required(VERSION 3.20)

project(Orderflow_engine
    VERSION 0.1.0
    DESCRIPTION "High-performance C++ orderflow processing and market microstructure engine"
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
# Options
# ------------------------------------------------------------------------------
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_ORDERFLOW_ENGINE_IS_TOP_LEVEL ON)
else()
    set(_ORDERFLOW_ENGINE_IS_TOP_LEVEL OFF)
endif()

option(ORDERFLOW_ENGINE_BUILD_TESTS      "Build unit tests" ${_ORDERFLOW_ENGINE_IS_TOP_LEVEL})
option(ORDERFLOW_ENGINE_BUILD_BENCHMARKS "Build benchmark programs" ${_ORDERFLOW_ENGINE_IS_TOP_LEVEL})
option(ORDERFLOW_ENGINE_BUILD_EXAMPLES   "Build example programs" OFF)
option(ORDERFLOW_ENGINE_ENABLE_WARNINGS  "Enable strict compiler warnings" ON)

set(ORDERFLOW_ENGINE_HASH_MAP "boost" CACHE STRING "HashMap backend: boost | ankerl | absl | std")
set_property(CACHE ORDERFLOW_ENGINE_HASH_MAP PROPERTY STRINGS boost ankerl absl std)

set(ORDERFLOW_ENGINE_PRICE_LEVEL "tick_array" CACHE STRING "PriceLevel container: tick_array | flat_pool | flat_soa | map")
set_property(CACHE ORDERFLOW_ENGINE_PRICE_LEVEL PROPERTY STRINGS tick_array flat_pool flat_soa map)

# ------------------------------------------------------------------------------
# Sources & Headers
# ------------------------------------------------------------------------------
file(GLOB_RECURSE ORDERFLOW_ENGINE_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
)

file(GLOB_RECURSE ORDERFLOW_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
)

# ------------------------------------------------------------------------------
# Library Target: orderflow_engine
# ------------------------------------------------------------------------------
if(ORDERFLOW_ENGINE_SOURCES)
    add_library(orderflow_engine STATIC
        ${ORDERFLOW_ENGINE_SOURCES}
        ${ORDERFLOW_ENGINE_HEADERS}
    )
    set(ORDERFLOW_ENGINE_VISIBILITY PUBLIC)

    if(ORDERFLOW_ENGINE_ENABLE_WARNINGS)
        if(COMMAND quant_cpp_enable_warnings)
            quant_cpp_enable_warnings(orderflow_engine)
        elseif(MSVC)
            target_compile_options(orderflow_engine PRIVATE /W4 /permissive-)
        else()
            target_compile_options(orderflow_engine PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endif()
else()
    # Header-only mode while no source files exist under src/
    add_library(orderflow_engine INTERFACE
        ${ORDERFLOW_ENGINE_HEADERS}
    )
    set(ORDERFLOW_ENGINE_VISIBILITY INTERFACE)
endif()

add_library(orderflow_engine::orderflow_engine ALIAS orderflow_engine)

target_include_directories(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_compile_features(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY} cxx_std_20)

# ------------------------------------------------------------------------------
# HashMap Backend Selection
# ------------------------------------------------------------------------------
string(TOLOWER "${ORDERFLOW_ENGINE_HASH_MAP}" _ORDERFLOW_HASH_MAP_LOWER)
message(STATUS "Orderflow_engine HashMap backend: ${_ORDERFLOW_HASH_MAP_LOWER}")

if(_ORDERFLOW_HASH_MAP_LOWER STREQUAL "std")
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_HASH_BACKEND_STD
    )
elseif(_ORDERFLOW_HASH_MAP_LOWER STREQUAL "ankerl")
    include(FetchContent)
    if(CMAKE_VERSION VERSION_LESS 3.25)
        FetchContent_Declare(
            unordered_dense
            URL https://github.com/martinus/unordered_dense/archive/refs/tags/v4.5.0.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
    else()
        FetchContent_Declare(
            unordered_dense
            URL https://github.com/martinus/unordered_dense/archive/refs/tags/v4.5.0.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            SYSTEM
        )
    endif()
    FetchContent_MakeAvailable(unordered_dense)
    target_link_libraries(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        unordered_dense::unordered_dense
    )
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_HASH_BACKEND_ANKERL
    )
elseif(_ORDERFLOW_HASH_MAP_LOWER STREQUAL "boost")
    find_package(Boost 1.81 CONFIG QUIET)
    if(Boost_FOUND)
        target_link_libraries(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
            Boost::headers
        )
    else()
        include(FetchContent)
        set(BOOST_INCLUDE_LIBRARIES "unordered" CACHE STRING "" FORCE)
        set(BOOST_ENABLE_CMAKE ON CACHE BOOL "" FORCE)
        if(CMAKE_VERSION VERSION_LESS 3.25)
            FetchContent_Declare(
                boost
                URL https://github.com/boostorg/boost/releases/download/boost-1.87.0/boost-1.87.0-cmake.tar.xz
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            )
        else()
            FetchContent_Declare(
                boost
                URL https://github.com/boostorg/boost/releases/download/boost-1.87.0/boost-1.87.0-cmake.tar.xz
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
                SYSTEM
            )
        endif()
        FetchContent_MakeAvailable(boost)
        target_link_libraries(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
            Boost::unordered
        )
    endif()
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_HASH_BACKEND_BOOST
    )
elseif(_ORDERFLOW_HASH_MAP_LOWER STREQUAL "absl")
    find_package(absl CONFIG QUIET)
    if(NOT absl_FOUND)
        include(FetchContent)
        set(ABSL_PROPAGATE_CXX_STD ON CACHE BOOL "" FORCE)
        set(ABSL_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
        set(ABSL_BUILD_TESTING OFF CACHE BOOL "" FORCE)
        if(CMAKE_VERSION VERSION_LESS 3.25)
            FetchContent_Declare(
                abseil-cpp
                URL https://github.com/abseil/abseil-cpp/archive/refs/tags/20250127.0.tar.gz
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
            )
        else()
            FetchContent_Declare(
                abseil-cpp
                URL https://github.com/abseil/abseil-cpp/archive/refs/tags/20250127.0.tar.gz
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
                SYSTEM
            )
        endif()
        FetchContent_MakeAvailable(abseil-cpp)
    endif()
    target_link_libraries(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        absl::flat_hash_map
    )
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_HASH_BACKEND_ABSL
    )
else()
    message(FATAL_ERROR
        "Unsupported ORDERFLOW_ENGINE_HASH_MAP='${ORDERFLOW_ENGINE_HASH_MAP}'. Expected one of: std, ankerl, boost, absl"
    )
endif()

# ------------------------------------------------------------------------------
# PriceLevel Container Selection
# ------------------------------------------------------------------------------
string(TOLOWER "${ORDERFLOW_ENGINE_PRICE_LEVEL}" _ORDERFLOW_PRICE_LEVEL_LOWER)
message(STATUS "Orderflow_engine PriceLevel backend: ${_ORDERFLOW_PRICE_LEVEL_LOWER}")

if(_ORDERFLOW_PRICE_LEVEL_LOWER STREQUAL "map")
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_PRICE_LEVEL_BACKEND_MAP
    )
elseif(_ORDERFLOW_PRICE_LEVEL_LOWER STREQUAL "flat_soa")
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_SOA
    )
elseif(_ORDERFLOW_PRICE_LEVEL_LOWER STREQUAL "flat_pool")
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_POOL
    )
elseif(_ORDERFLOW_PRICE_LEVEL_LOWER STREQUAL "tick_array")
    target_compile_definitions(orderflow_engine ${ORDERFLOW_ENGINE_VISIBILITY}
        ORDERFLOW_PRICE_LEVEL_BACKEND_TICK_ARRAY
    )
else()
    message(FATAL_ERROR
        "Unsupported ORDERFLOW_ENGINE_PRICE_LEVEL='${ORDERFLOW_ENGINE_PRICE_LEVEL}'. Expected one of: map, flat_soa, flat_pool, tick_array"
    )
endif()

# ------------------------------------------------------------------------------
# Subdirectories (Tests / Benchmarks / Examples)
# ------------------------------------------------------------------------------
if(ORDERFLOW_ENGINE_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    enable_testing()
    add_subdirectory(tests)
endif()

if(ORDERFLOW_ENGINE_BUILD_BENCHMARKS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/CMakeLists.txt")
    add_subdirectory(benchmarks)
endif()

if(ORDERFLOW_ENGINE_BUILD_EXAMPLES AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt")
    add_subdirectory(examples)
endif()
