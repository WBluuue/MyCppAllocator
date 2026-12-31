cmake_minimum_required(VERSION 3.20)

project(MyCppAllocator LANGUAGES CXX)

add_library(mycppallocator INTERFACE)

target_include_directories(mycppallocator INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(mycppallocator INTERFACE cxx_std_20)

find_package(Threads REQUIRED)
target_link_libraries(mycppallocator INTERFACE Threads::Threads)

include(CTest)

option(
    MYCPPALLOCATOR_ENABLE_SANITIZERS
    "Enable ASan and UBSan for tests"
    OFF
)

if(BUILD_TESTING)
    find_package(Catch2 3 REQUIRED)
    add_subdirectory(tests)
endif()