# The remote controller without a window: layouts shared with the web app.
b2op_add_module(remote
    SOURCES
        Edit.cpp
        Inputs.cpp
        Layout.cpp
        Sessions.cpp
    DEPENDS b2op_base b2op_device b2op_i18n b2op_project b2op_run)
