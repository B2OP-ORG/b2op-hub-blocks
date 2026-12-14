# Blocks without a window: definitions from the web app, the workspace model, Blockly's JSON
# format, the layout of the zelos renderer. The block editor in ui/ draws and edits them.
b2op_add_module(blocks
    SOURCES
        AutoShadow.cpp
        Behaviours.cpp
        Behaviours.h
        Checks.cpp
        JsValue.cpp
        Layout.cpp
        Library.cpp
        Model.cpp
        Serialize.cpp
    DEPENDS b2op_base b2op_i18n)
