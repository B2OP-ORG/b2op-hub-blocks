#!/bin/sh
# Builds the AppImage in a Debian 12 container, into build/packages/:
#
#   build.sh               b2op-hub-editor-<version>-x86_64.AppImage, without external programs,
#                          and its debug symbols as b2op-hub-editor-<version>-x86_64.debug
#   build.sh --with-tools  b2op-hub-editor-<version>-full-x86_64.AppImage, with them
set -eu
here=$(cd "$(dirname "$0")" && pwd)

tools=OFF
variant=
for argument; do
    case $argument in
    --with-tools)
        tools=ON
        variant=-full
        ;;
    *)
        echo "Usage: $0 [--with-tools]" >&2
        exit 2
        ;;
    esac
done

if [ -z "${B2OP_IN_CONTAINER:-}" ]; then
    # shellcheck source=packaging/container.sh
    . "$here/../container.sh"
    run_in_container b2op-build-appimage "$here" packaging/appimage/build.sh "$@"
    exit
fi

cd "$here/../.."
build=build/appimage
# The full variant ships esptool as wheels for the user's Python (needs network and pip).
wheels=
if [ "$tools" = ON ]; then
    wheels=${B2OP_ESPTOOL_WHEELS:-$PWD/build/esptool-wheels-linux}
    [ -f "$wheels/index.json" ] || python3 tools/esptool-bundle/build_wheels.py "$wheels" --platform manylinux
fi
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-g -DCMAKE_CXX_FLAGS=-g \
    -DCMAKE_INSTALL_PREFIX=/usr -DB2OP_SYSTEM_DEPS=OFF -DB2OP_BUNDLE_TOOLS=$tools -DB2OP_BUNDLE_LANGUAGE_SERVER=$tools \
    -DB2OP_ESPTOOL_WHEELS="$wheels" \
    -DB2OP_WERROR="${B2OP_WERROR:-OFF}"
cmake --build "$build"
ctest --test-dir "$build" --output-on-failure

appdir=$build/AppDir$variant
rm -rf "$appdir"
DESTDIR="$PWD/$appdir" cmake --install "$build"
program=$appdir/usr/bin/b2op-hub-editor

version=$(sed -n 's/^#define B2OP_VERSION "\(.*\)"$/\1/p' "$build/src/base/VersionInfo.h")
mkdir -p build/packages
name=b2op-hub-editor-$version$variant-x86_64
symbols=b2op-hub-editor-$version-x86_64.debug
if [ -z "$variant" ]; then
    objcopy --only-keep-debug --compress-debug-sections "$program" "build/packages/$symbols"
    chmod a-x "build/packages/$symbols"
fi
strip "$program"
[ -n "$variant" ] || objcopy --add-gnu-debuglink="build/packages/$symbols" "$program"

# Copies the libraries that a system may lack next to the program, which finds them through
# its RUNPATH. LD_LIBRARY_PATH stays as it is: programs we start must not inherit ours.
# AppRun becomes a link to the program.
NO_STRIP=1 linuxdeploy --appdir "$appdir" --executable "$program" \
    --desktop-file "$appdir/usr/share/applications/b2op-hub-editor.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/256x256/apps/b2op-hub-editor.png"

ARCH=x86_64 appimagetool --no-appstream --runtime-file /opt/appimage/runtime \
    "$appdir" "build/packages/$name.AppImage"
