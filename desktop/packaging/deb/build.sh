#!/bin/sh
# Builds build/packages/b2op-hub-editor_<version>_amd64.deb in a Debian 13 container.
set -eu
here=$(cd "$(dirname "$0")" && pwd)

if [ -z "${B2OP_IN_CONTAINER:-}" ]; then
    # shellcheck source=packaging/container.sh
    . "$here/../container.sh"
    run_in_container b2op-build-deb "$here" packaging/deb/build.sh "$@"
    exit
fi

cd "$here/../.."
build=build/deb
# The language server goes along: no Debian package of ty is known (recheck before a release).
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DB2OP_BUNDLE_LANGUAGE_SERVER=ON -DB2OP_APP_UPDATE_CHECK=OFF -DB2OP_WERROR="${B2OP_WERROR:-OFF}"
cmake --build "$build"
ctest --test-dir "$build" --output-on-failure
rm -rf "$build/packages"
(cd "$build" && cpack -G DEB)
mkdir -p build/packages
cp "$build"/packages/*.deb build/packages/
dpkg-deb --info "$build"/packages/*.deb
