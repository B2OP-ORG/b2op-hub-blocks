# Documentation without a window: guides, the reference made from the stubs, Markdown as blocks.
b2op_add_module(docs
    SOURCES
        ApiModel.cpp
        Examples.cpp
        Library.cpp
        Markdown.cpp
        Pages.cpp
        Pictures.cpp
        Rst.cpp
        Search.cpp
        Snippets.cpp
        StubParser.cpp
        Text.h
    DEPENDS b2op_base
    PRIVATE_DEPENDS b2op_python b2op::md4c)
