add_executable(allocator_tests
    test_fixed_block_pool.cpp
    test_fixed_block_pool_capacity.cpp
    test_fixed_block_pool_recycling.cpp
    test_object_pool.cpp
    test_arena_allocator.cpp
    test_pool_chunk.cpp
    test_size_class.cpp
    test_size_class_allocator.cpp
    test_size_class_allocator_allocation.cpp
)

target_link_libraries(allocator_tests
    PRIVATE
        mycppallocator
        Catch2::Catch2WithMain
)

include(Catch)
catch_discover_tests(allocator_tests)

if(MYCPPALLOCATOR_ENABLE_SANITIZERS)
    target_compile_options(allocator_tests PRIVATE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
    )

    target_link_options(allocator_tests PRIVATE
        -fsanitize=address,undefined
    )
endif()