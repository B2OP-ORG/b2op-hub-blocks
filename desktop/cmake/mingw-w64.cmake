# Cross-build for Windows from Linux. In an MSYS2 shell on Windows the same compilers are
# found under the same names.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(_triplet x86_64-w64-mingw32)
# Debian and Ubuntu install two thread models side by side; std::thread needs the posix one.
find_program(_cc NAMES ${_triplet}-gcc-posix ${_triplet}-gcc REQUIRED)
find_program(_cxx NAMES ${_triplet}-g++-posix ${_triplet}-g++ REQUIRED)
set(CMAKE_C_COMPILER "${_cc}")
set(CMAKE_CXX_COMPILER "${_cxx}")
find_program(_rc NAMES ${_triplet}-windres windres REQUIRED)
set(CMAKE_RC_COMPILER "${_rc}")

if(NOT CMAKE_HOST_WIN32)
    set(CMAKE_FIND_ROOT_PATH /usr/${_triplet})
    set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

    # Lets CTest run the tests. Without Wine they are only compiled.
    find_program(_wine NAMES wine)
    if(_wine)
        set(CMAKE_CROSSCOMPILING_EMULATOR "${_wine}")
    endif()
endif()
