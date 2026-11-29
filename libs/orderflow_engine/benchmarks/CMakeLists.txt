add_executable(orderflow_replay_bench
    event_source.cpp
    replay_benchmark.cpp
)

target_link_libraries(orderflow_replay_bench PRIVATE
    orderflow_engine::orderflow_engine
)

add_executable(orderflow_verify_snapshots
    event_source.cpp
    verify_snapshots.cpp
)

target_link_libraries(orderflow_verify_snapshots PRIVATE
    orderflow_engine::orderflow_engine
)

if(ORDERFLOW_ENGINE_ENABLE_WARNINGS)
    foreach(_tgt IN ITEMS orderflow_replay_bench orderflow_verify_snapshots)
        if(COMMAND quant_cpp_enable_warnings)
            quant_cpp_enable_warnings(${_tgt})
        elseif(MSVC)
            target_compile_options(${_tgt} PRIVATE /W4 /permissive-)
        else()
            target_compile_options(${_tgt} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endforeach()
endif()
