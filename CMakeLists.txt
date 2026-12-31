cmake_minimum_required(VERSION 3.16)

project(api_rate_limiter
    VERSION 1.0.0
    DESCRIPTION "A thread-safe, per-client token-bucket API rate limiter in C++"
    LANGUAGES CXX
)

option(RATE_LIMITER_BUILD_EXAMPLE "Build the usage example" ON)
option(RATE_LIMITER_BUILD_TESTS "Build the test executable" ON)

add_library(rate_limiter
    src/token_bucket_rate_limiter.cpp
)
add_library(rate_limiter::rate_limiter ALIAS rate_limiter)

target_compile_features(rate_limiter PUBLIC cxx_std_17)
target_include_directories(rate_limiter
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)
set_target_properties(rate_limiter PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

find_package(Threads REQUIRED)
target_link_libraries(rate_limiter PUBLIC Threads::Threads)

if(RATE_LIMITER_BUILD_EXAMPLE)
    add_executable(rate_limiter_demo examples/basic_usage.cpp)
    target_link_libraries(rate_limiter_demo PRIVATE rate_limiter::rate_limiter)
endif()

if(RATE_LIMITER_BUILD_TESTS)
    include(CTest)
    add_executable(rate_limiter_tests tests/test_rate_limiter.cpp)
    target_link_libraries(rate_limiter_tests PRIVATE rate_limiter::rate_limiter)
    add_test(NAME rate_limiter_tests COMMAND rate_limiter_tests)
endif()
