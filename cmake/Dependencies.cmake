include(FetchContent)

function(quant_cpp_ensure_gtest)
    if(TARGET GTest::gtest_main)
        return()
    endif()

    find_package(GTest CONFIG QUIET)
    if(NOT GTest_FOUND)
        FetchContent_Declare(
            googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(googletest)
    endif()
endfunction()

# pybind11 3.0.1 adds Python 3.14 support. Prefer an installed package, but
# retain a self-contained FetchContent path for clean development machines.
function(quant_cpp_ensure_pybind11)
    if(TARGET pybind11::module)
        return()
    endif()

    set(PYBIND11_FINDPYTHON ON CACHE BOOL "Use modern FindPython integration" FORCE)
    find_package(pybind11 CONFIG QUIET)
    if(NOT pybind11_FOUND)
        FetchContent_Declare(
            pybind11
            GIT_REPOSITORY https://github.com/pybind/pybind11.git
            GIT_TAG v3.0.1
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(pybind11)
    endif()
endfunction()
