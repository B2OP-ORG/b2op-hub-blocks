# Tests of a connected hub, for the app and for the command line. No GUI.
b2op_add_module(hwtest
    SOURCES
        ApiNames.cpp
        ConnectionTests.cpp
        Context.cpp
        Context.h
        FileTests.cpp
        HardwareTests.cpp
        HubTests.cpp
        LiveTests.cpp
        Media.cpp
        Media.h
        PartTests.cpp
        PinTests.cpp
        PortTests.cpp
        ProjectTests.cpp
        ProgramTests.cpp
        PythonTests.cpp
        RestartTests.cpp
        TestList.h
    DEPENDS b2op_base b2op_device b2op_docs b2op_i18n b2op_project b2op_run)
