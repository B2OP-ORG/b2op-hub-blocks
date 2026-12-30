# What the program needs on this computer, and whether it is there: for the page "Check setup"
# and --doctor.
b2op_add_module(setup
    SOURCES Setup.cpp
    DEPENDS b2op_base b2op_device)
