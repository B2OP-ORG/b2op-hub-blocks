# Link b2op_warnings (PRIVATE) into our own targets. Third-party code is not checked.
add_library(b2op_warnings INTERFACE)
if(MSVC)
    target_compile_options(b2op_warnings INTERFACE /W4 /permissive- /utf-8 $<$<BOOL:${B2OP_WERROR}>:/WX>)
    # fopen() and others are standard; Microsoft's replacements are not portable.
    target_compile_definitions(b2op_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(b2op_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual -Wimplicit-fallthrough
        $<$<BOOL:${B2OP_WERROR}>:-Werror>)
endif()
