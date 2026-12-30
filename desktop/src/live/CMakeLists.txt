# Live mode: programs that run on the computer in an external Python and drive a hub.
b2op_add_module(live
    SOURCES
        Bridge.cpp
        LiveProcess.cpp
        LiveRuns.cpp
        Mirror.cpp
        Trust.cpp
    DEPENDS b2op_base b2op_device b2op_i18n b2op_project)
