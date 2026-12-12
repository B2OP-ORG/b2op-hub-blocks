# The language server ty, put into the packages that include it: the Windows installer and zip,
# the .deb and the full AppImage (see packaging/). Downloaded once at configure time, pinned by
# version and SHA-256; never at run time. Before raising the version, run
# desktop/tools/lsp-acceptance/acceptance.py with the new one.

option(B2OP_BUNDLE_LANGUAGE_SERVER "Put the language server ty into the package" ${WIN32})

set(B2OP_TY_VERSION "1.3.0")
if(WIN32)
    set(_ty_asset "ty-x86_64-pc-windows-msvc.zip")
    set(_ty_sha256 "510d563c43348b9166f7ffd2db83910855f14867b5db00ef91a2ae5867cd862f")
    set(_ty_program "ty.exe")
else()
    # Linked statically (musl): runs on any distribution.
    set(_ty_asset "ty-x86_64-unknown-linux-musl.tar.gz")
    set(_ty_sha256 "117063670da3369154612c5d6a3519d502b30a8329e4d9069224fb05395e2501")
    set(_ty_program "ty-x86_64-unknown-linux-musl/ty")
endif()

if(B2OP_BUNDLE_LANGUAGE_SERVER)
    set(_ty_dir "${CMAKE_BINARY_DIR}/downloads/ty-${B2OP_TY_VERSION}")
    set(_ty_archive "${_ty_dir}/${_ty_asset}")
    if(NOT EXISTS "${_ty_dir}/${_ty_program}")
        message(STATUS "Downloading ty ${B2OP_TY_VERSION}")
        file(DOWNLOAD "https://github.com/astral-sh/ty/releases/download/${B2OP_TY_VERSION}/${_ty_asset}"
            "${_ty_archive}" EXPECTED_HASH SHA256=${_ty_sha256} STATUS _ty_status TLS_VERIFY ON)
        list(GET _ty_status 0 _ty_code)
        if(NOT _ty_code EQUAL 0)
            file(REMOVE "${_ty_archive}")
            message(FATAL_ERROR "ty ${B2OP_TY_VERSION} could not be downloaded: ${_ty_status}\n"
                "Configure with -DB2OP_BUNDLE_LANGUAGE_SERVER=OFF to build without it.")
        endif()
        file(ARCHIVE_EXTRACT INPUT "${_ty_archive}" DESTINATION "${_ty_dir}")
    endif()
    install(PROGRAMS "${_ty_dir}/${_ty_program}" DESTINATION "${B2OP_INSTALL_TOOLS}" COMPONENT tools)
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/tools/licenses/ty.txt"
        DESTINATION "${B2OP_INSTALL_RESOURCES}/licenses" COMPONENT resources)
endif()
unset(_ty_asset)
unset(_ty_sha256)
unset(_ty_program)
