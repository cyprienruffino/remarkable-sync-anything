cmake_minimum_required(VERSION 3.16)
project(remarkable-sync-anything LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core)

add_library(envelope STATIC codec/envelope.cpp)
target_include_directories(envelope PUBLIC codec)
target_link_libraries(envelope PUBLIC Qt6::Core)
set_target_properties(envelope PROPERTIES POSITION_INDEPENDENT_CODE ON)

option(BUILD_TESTS "Build the tests" OFF)
if(BUILD_TESTS)
    enable_testing()
    add_executable(envelope_test tests/envelope_test.cpp)
    target_link_libraries(envelope_test envelope)
    add_test(NAME envelope COMMAND envelope_test)
endif()
