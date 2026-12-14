add_executable(b2op_benchmark benchmark.cpp)
target_link_libraries(b2op_benchmark PRIVATE b2op_ui b2op_ui_test_support b2op_warnings)
add_dependencies(b2op_benchmark b2op_stage_resources)
target_include_directories(b2op_benchmark PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(b2op_benchmark PRIVATE B2OP_STUBS="${CMAKE_SOURCE_DIR}/../src/lsp/stubs/files"
    B2OP_BLOCK_SAMPLES="${CMAKE_SOURCE_DIR}/data/generated/blocks/samples")
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME benchmark COMMAND b2op_benchmark --check)
endif()
