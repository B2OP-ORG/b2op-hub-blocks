# The settings file and what it may contain. No GUI.
b2op_add_module(settings
    SOURCES Settings.cpp SettingsFile.cpp
    DEPENDS b2op_base)
# Off in the .deb: there the package manager takes care of new versions.
option(B2OP_APP_UPDATE_CHECK "Look for new app versions by default" ON)
target_compile_definitions(b2op_settings PUBLIC B2OP_APP_UPDATE_CHECK_DEFAULT=$<BOOL:${B2OP_APP_UPDATE_CHECK}>)
