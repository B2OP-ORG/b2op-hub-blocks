# Scenes without a window: the model shared with the web app, geometry, the generated Python.
b2op_add_module(scene
    SOURCES
        Codegen.cpp
        Edit.cpp
        Geometry.cpp
        Images.cpp
        Model.cpp
    DEPENDS b2op_base b2op_i18n b2op_imaging b2op_project)
