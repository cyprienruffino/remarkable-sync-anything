cmake_minimum_required(VERSION 3.16)
project(remarkable-sync-anything LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core)

add_library(envelope STATIC codec/envelope.cpp)
target_include_directories(envelope PUBLIC codec)
target_link_libraries(envelope PUBLIC Qt6::Core)
set_target_properties(envelope PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(CMAKE_AUTOMOC ON)
add_library(engine STATIC engine/planner.cpp engine/engine.cpp engine/engine.h)
target_include_directories(engine PUBLIC engine)
target_link_libraries(engine PUBLIC envelope)
set_target_properties(engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

# envelope: reads and writes envelopes on a computer
add_executable(envelope-tool tools/envelope.cpp)
set_target_properties(envelope-tool PROPERTIES OUTPUT_NAME envelope)
target_link_libraries(envelope-tool envelope)
install(TARGETS envelope-tool)

option(BUILD_TESTS "Build the tests" OFF)
if(BUILD_TESTS)
    enable_testing()
    add_executable(envelope_test tests/envelope_test.cpp)
    target_link_libraries(envelope_test envelope)
    add_test(NAME envelope COMMAND envelope_test)
    add_executable(planner_test tests/planner_test.cpp)
    target_link_libraries(planner_test engine)
    add_test(NAME planner COMMAND planner_test)
    add_executable(engine_test tests/engine_test.cpp)
    target_link_libraries(engine_test engine)
    add_test(NAME engine COMMAND engine_test)
endif()
