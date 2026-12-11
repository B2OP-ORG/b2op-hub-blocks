# Link b2op_warnings (PRIVATE) into our own targets. Third-party code is not checked.
add_library(b2op_warnings INTERFACE)
if(MSVC)
    target_compile_options(b2op_warnings INTERFACE /W4 /permissive- /utf-8 $<$<BOOL:${B2OP_WERROR}>:/WX>)
    # fopen() and others are standard; Microsoft's replacements are not portable.
    target_compile_definitions(b2op_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(b2op_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual -Wimplicit-fallthrough
        # Naming only the fields that matter is what {.field = value} is for.
        -Wno-missing-field-initializers
        # GCC 12 finds problems inside harmless uses of std::string and std::vector (e.g. GCC
        # bugs 105651 and 105329).
        "$<$<AND:$<CXX_COMPILER_ID:GNU>,$<VERSION_LESS:$<CXX_COMPILER_VERSION>,13>>:-Wno-restrict;-Wno-maybe-uninitialized;-Wno-array-bounds;-Wno-stringop-overflow;-Wno-stringop-overread>"
        # An std::expected with a vector in it looks to GCC (12 to 16) as if it freed memory that was
        # never allocated. The address sanitizer, which would see that, finds nothing.
        $<$<CXX_COMPILER_ID:GNU>:-Wno-free-nonheap-object>
        $<$<BOOL:${B2OP_WERROR}>:-Werror>)
endif()
