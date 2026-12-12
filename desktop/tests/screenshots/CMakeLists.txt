add_executable(b2op_screenshots screenshots.cpp)
target_link_libraries(b2op_screenshots PRIVATE b2op_ui b2op_ui_test_support b2op_warnings)
target_include_directories(b2op_screenshots PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(b2op_screenshots PRIVATE B2OP_STUBS="${CMAKE_SOURCE_DIR}/../src/lsp/stubs/files")
