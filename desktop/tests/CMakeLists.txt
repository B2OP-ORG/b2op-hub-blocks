# A small program that plays every external program the tests need.
add_executable(b2op_test_helper helper/helper.cpp)
target_link_libraries(b2op_test_helper PRIVATE b2op_warnings)

add_library(b2op_test_support STATIC support/main.cpp support/TestSupport.cpp)
target_include_directories(b2op_test_support PUBLIC support)
target_link_libraries(b2op_test_support PUBLIC doctest::doctest b2op_base PRIVATE b2op_warnings)
add_dependencies(b2op_test_support b2op_test_helper)

b2op_add_test(base
    SOURCES
        base/EnvironmentTest.cpp
        base/FilesTest.cpp
        base/JsonTest.cpp
        base/LogTest.cpp
        base/MainQueueTest.cpp
        base/PathsTest.cpp
        base/ProcessTest.cpp
        base/StringsTest.cpp
        base/ToolLocatorTest.cpp
        base/VersionTest.cpp
    DEPENDS b2op_base)
# For private headers of the module under test.
target_include_directories(b2op_test_base PRIVATE "${CMAKE_SOURCE_DIR}/src/base")

b2op_add_test(app
    SOURCES app/ApplicationTest.cpp app/CommandLineTest.cpp
    DEPENDS b2op_app)
add_dependencies(b2op_test_app b2op_stage_resources b2op-hub-editor)

# The version the web app exported must be the one CMake read.
add_test(NAME program_version COMMAND b2op-hub-editor --version)
string(REPLACE "." "\\." _version_pattern "${B2OP_VERSION}")
set_tests_properties(program_version PROPERTIES PASS_REGULAR_EXPRESSION "b2op-hub-editor ${_version_pattern}")
add_test(NAME program_unknown_argument COMMAND b2op-hub-editor --nonsense)
set_tests_properties(program_unknown_argument PROPERTIES WILL_FAIL ON)
