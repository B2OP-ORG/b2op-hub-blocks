add_executable(b2op_guide_pictures guidePictures.cpp)
target_link_libraries(b2op_guide_pictures PRIVATE b2op_ui b2op_ui_test_support b2op_warnings)
target_include_directories(b2op_guide_pictures PRIVATE "${CMAKE_SOURCE_DIR}/src/ui")
target_compile_definitions(b2op_guide_pictures PRIVATE B2OP_PICTURES="${CMAKE_SOURCE_DIR}/../src/docs/pictures")
add_dependencies(b2op_guide_pictures b2op_stage_resources)

# Fonts are drawn a little differently by other builds of FreeType.
if(NOT WIN32)
    add_test(NAME guide_pictures COMMAND b2op_guide_pictures --check)
endif()
