# Tries a real hub. Not a test that CTest runs: it needs one.
add_executable(b2op_hardware_check hardware.cpp)
target_link_libraries(b2op_hardware_check PRIVATE b2op_device b2op_firmware b2op_hwtest b2op_live b2op_project b2op_run b2op_scene b2op::stb_image_write b2op_warnings)
target_compile_definitions(b2op_hardware_check PRIVATE B2OP_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../data")
add_dependencies(b2op_hardware_check b2op_stage_resources)
if(WIN32)
    target_compile_definitions(b2op_hardware_check PRIVATE UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
endif()
