# Python as text: highlighting, and the parser of Python → blocks. No GUI, so other code and
# tests can use it.
b2op_add_module(python
    SOURCES
        Ast.cpp
        Parser.cpp
        Tokenizer.cpp)
