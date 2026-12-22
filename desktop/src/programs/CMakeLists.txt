# Blocks programs in projects, without a window: what the generator knows from a project's
# other files (scenes, remote names) and making a blocks file's Python again.
b2op_add_module(programs
    SOURCES
        Programs.cpp
    DEPENDS b2op_base b2op_project b2op_blocks)
