# The scene preview, drawn by LVGL as on the hub. No GUI: the editor shows its pictures.
b2op_add_module(preview
    SOURCES
        LvglStage.cpp
        SceneBuilder.cpp
        SceneBuilder.h
    DEPENDS b2op_scene
    PRIVATE_DEPENDS b2op::lvgl)
