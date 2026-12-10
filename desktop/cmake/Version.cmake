# The version of both apps lives in the web app's package.json.
#   B2OP_VERSION       full version, e.g. 2.19.0 or 2.19.0-beta.1
#   B2OP_VERSION_CORE  the numeric part, for project() and the Windows resource file
set(_package_json "${CMAKE_CURRENT_LIST_DIR}/../../package.json")
file(READ "${_package_json}" _package)
string(JSON B2OP_VERSION GET "${_package}" version)
if(NOT B2OP_VERSION MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)(-[0-9A-Za-z.-]+)?$")
    message(FATAL_ERROR "Unusable version \"${B2OP_VERSION}\" in package.json")
endif()
set(B2OP_VERSION_CORE "${CMAKE_MATCH_1}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_package_json}")
unset(_package)
unset(_package_json)
