# The settings file and what it may contain. No GUI.
b2op_add_module(settings
    SOURCES Settings.cpp SettingsFile.cpp
    DEPENDS b2op_base)
