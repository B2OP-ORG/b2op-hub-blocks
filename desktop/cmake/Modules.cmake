# b2op_add_module(<name>
#     SOURCES <files...>            compiled everywhere
#     LINUX_SOURCES <files...>      compiled on Linux only
#     WINDOWS_SOURCES <files...>    compiled on Windows only
#     DEPENDS <targets...>          what this module and its users may include
#     PRIVATE_DEPENDS <targets...>  what only the module's own sources may include)
#
# Builds the static library b2op_<name> from src/<name>/. Public headers live in
# src/<name>/include/<name>/ and are included as "<name>/Header.h". Every module has its own
# include root, so including a header of a module that is not a dependency does not compile.
function(b2op_add_module name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LINUX_SOURCES;WINDOWS_SOURCES;DEPENDS;PRIVATE_DEPENDS")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "b2op_add_module(${name}): unexpected ${arg_UNPARSED_ARGUMENTS}")
    endif()
    set(sources ${arg_SOURCES})
    if(WIN32)
        list(APPEND sources ${arg_WINDOWS_SOURCES})
    else()
        list(APPEND sources ${arg_LINUX_SOURCES})
    endif()
    add_library(b2op_${name} STATIC ${sources})
    target_include_directories(b2op_${name}
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(b2op_${name} PUBLIC ${arg_DEPENDS} PRIVATE ${arg_PRIVATE_DEPENDS} b2op_warnings)
    if(WIN32)
        target_compile_definitions(b2op_${name} PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    endif()
endfunction()

# b2op_add_test(<name> SOURCES <files...> DEPENDS <targets...>)
# One doctest executable, b2op_test_<name>, registered with CTest.
function(b2op_add_test name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;DEPENDS")
    add_executable(b2op_test_${name} ${arg_SOURCES})
    target_link_libraries(b2op_test_${name} PRIVATE ${arg_DEPENDS} b2op_test_support b2op_warnings)
    add_test(NAME ${name} COMMAND b2op_test_${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 300)
endfunction()
