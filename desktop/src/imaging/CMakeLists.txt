# Pictures for scenes: read, crop, scale, write PNG. No GUI.
b2op_add_module(imaging
    SOURCES
        Imaging.cpp
    DEPENDS b2op_base
    PRIVATE_DEPENDS b2op::stb_image b2op::stb_image_write)
