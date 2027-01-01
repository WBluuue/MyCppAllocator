add_executable(allocator_tests
    fixed_block_pool/test_fixed_block_pool.cpp
    fixed_block_pool/test_fixed_block_pool_capacity.cpp
    fixed_block_pool/test_fixed_block_pool_recycling.cpp
    object_pool/test_object_pool.cpp
    arena_allocator/test_arena_allocator.cpp
    pool_chunk/test_pool_chunk.cpp
    size_class_allocator/test_size_class_allocator.cpp
    multi_thread_allocator/test_multi_thread_allocator.cpp
    multi_thread_allocator/test_multi_thread_resource.cpp
)

target_include_directories(allocator_tests PRIVATE common)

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