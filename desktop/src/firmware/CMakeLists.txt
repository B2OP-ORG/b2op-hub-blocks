# Firmware updates: the catalog on the firmware server, downloads, esptool, the whole sequence.
b2op_add_module(firmware
    SOURCES
        Catalog.cpp
        Esptool.cpp
        Store.cpp
        Updater.cpp
    DEPENDS b2op_base b2op_device b2op_i18n)
