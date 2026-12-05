if(NOT TARGET GTest::gtest_main)
    find_package(GTest CONFIG QUIET)

    if(NOT GTest_FOUND)
        include(FetchContent)
        FetchContent_Declare(
            googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(googletest)
    endif()
endif()

add_executable(test_order_book
    test_order_book.cpp
)

target_link_libraries(test_order_book PRIVATE
    orderflow_engine::orderflow_engine
    GTest::gtest_main
)

add_executable(test_order_pool
    test_order_pool.cpp
)

target_link_libraries(test_order_pool PRIVATE
    orderflow_engine::orderflow_engine
    GTest::gtest_main
)

add_executable(test_price_level_side
    test_price_level_side.cpp
)

add_executable(test_features
    test_features.cpp
)

target_link_libraries(test_features PRIVATE
    orderflow_engine::orderflow_engine
    GTest::gtest_main
)

target_link_libraries(test_price_level_side PRIVATE
    orderflow_engine::orderflow_engine
    GTest::gtest_main
)

if(ORDERFLOW_ENGINE_ENABLE_WARNINGS)
    foreach(_tgt IN ITEMS test_order_book test_order_pool test_price_level_side test_features)
        if(COMMAND quant_cpp_enable_warnings)
            quant_cpp_enable_warnings(${_tgt})
        elseif(MSVC)
            target_compile_options(${_tgt} PRIVATE /W4 /permissive-)
        else()
            target_compile_options(${_tgt} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
    endforeach()
endif()

include(GoogleTest)
gtest_discover_tests(test_order_book)
gtest_discover_tests(test_order_pool)
gtest_discover_tests(test_price_level_side)
gtest_discover_tests(test_features)
