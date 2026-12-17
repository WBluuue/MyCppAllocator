foreach(name allocation_bench unpooled_bench growth_bench pool_metadata_bench chunk_policy_bench pmr_container_bench memory_efficiency latency_bench validate)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE lab)
endforeach()
