//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <string_view>

#if defined(ORDERFLOW_HASH_BACKEND_ANKERL)
#include <ankerl/unordered_dense.h>
#elif defined(ORDERFLOW_HASH_BACKEND_BOOST)
#include <boost/unordered/unordered_flat_map.hpp>
#elif defined(ORDERFLOW_HASH_BACKEND_ABSL)
#include <absl/container/flat_hash_map.h>
#else
#include <unordered_map>
#endif

namespace orderflow_engine::detail {

#if defined(ORDERFLOW_HASH_BACKEND_ANKERL)
    template <typename K, typename V>
    using FlatHashMap = ankerl::unordered_dense::map<K, V>;

    inline constexpr std::string_view hash_map_backend_name() noexcept {
        return "ankerl::unordered_dense::map";
    }
#elif defined(ORDERFLOW_HASH_BACKEND_BOOST)
    template <typename K, typename V>
    using FlatHashMap = boost::unordered_flat_map<K, V>;

    inline constexpr std::string_view hash_map_backend_name() noexcept {
        return "boost::unordered_flat_map";
    }
#elif defined(ORDERFLOW_HASH_BACKEND_ABSL)
    template <typename K, typename V>
    using FlatHashMap = absl::flat_hash_map<K, V>;

    inline constexpr std::string_view hash_map_backend_name() noexcept {
        return "absl::flat_hash_map";
    }
#else
    template <typename K, typename V>
    using FlatHashMap = std::unordered_map<K, V>;

    inline constexpr std::string_view hash_map_backend_name() noexcept {
        return "std::unordered_map";
    }
#endif

} // namespace orderflow_engine::detail
