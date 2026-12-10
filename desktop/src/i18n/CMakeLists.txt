# Translated texts: catalogs, tr(), choice of language, inline markup. No GUI.
b2op_add_module(i18n
    SOURCES Languages.cpp RichText.cpp Translations.cpp
    DEPENDS b2op_base)
