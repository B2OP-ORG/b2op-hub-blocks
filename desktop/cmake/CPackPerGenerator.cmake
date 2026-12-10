# Run by CPack before each generator: the installer and the program it installs should not
# have names that are easily mixed up.
if(CPACK_GENERATOR STREQUAL "NSIS")
    string(APPEND CPACK_PACKAGE_FILE_NAME "-setup")
endif()
