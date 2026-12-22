# Blocks without a window: definitions from the web app, the workspace model, Blockly's JSON
# format, the layout of the zelos renderer. The block editor in ui/ draws and edits them.
b2op_add_module(blocks
    SOURCES
        Actions.cpp
        AutoShadow.cpp
        Behaviours.cpp
        Behaviours.h
        Checks.cpp
        Codegen.cpp
        CodegenBlockly.cpp
        CodegenCore.h
        CodegenProject.cpp
        Edit.cpp
        Events.cpp
        JsValue.cpp
        Layout.cpp
        Rules.cpp
        Library.cpp
        Model.cpp
        PyText.cpp
        Serialize.cpp
        ToBlocksChecks.cpp
        ToBlocksCore.h
        ToBlocksMatch.cpp
        ToBlocksTemplates.cpp
        ToBlocksTranslate.cpp
        Toolbox.cpp
    DEPENDS b2op_base b2op_i18n b2op_python)
