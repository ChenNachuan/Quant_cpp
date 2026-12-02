//
// Created by Chen Nachuan on 2026/11/30.
//

#pragma once

#include <string_view>

#if defined(ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_SOA)
#include "orderflow_engine/detail/price_level_side_soa.h"
#elif defined(ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_POOL)
#include "orderflow_engine/detail/price_level_side_pool.h"
#elif defined(ORDERFLOW_PRICE_LEVEL_BACKEND_TICK_ARRAY)
#include "orderflow_engine/detail/price_level_side_tick.h"
#else
#include "orderflow_engine/detail/price_level_side_map.h"
#endif

namespace orderflow_engine::detail {

    inline constexpr std::string_view price_level_backend_name() noexcept {
#if defined(ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_SOA)
        return "flat_soa (Sorted SoA Vector)";
#elif defined(ORDERFLOW_PRICE_LEVEL_BACKEND_FLAT_POOL)
        return "flat_pool (Sorted Vector + PriceLevelPool)";
#elif defined(ORDERFLOW_PRICE_LEVEL_BACKEND_TICK_ARRAY)
        return "tick_array (Direct Tick Array + Bitset)";
#else
        return "std::map";
#endif
    }

} // namespace orderflow_engine::detail
