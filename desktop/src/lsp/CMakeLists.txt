# The language server: the protocol, starting and restarting the server, the stubs it reads.
# No GUI.
b2op_add_module(lsp
    SOURCES
        Client.cpp
        Framing.cpp
        LanguageService.cpp
        Protocol.cpp
        Stubs.cpp
        Text.cpp
    DEPENDS b2op_base)
