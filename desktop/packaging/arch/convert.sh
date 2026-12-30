#!/bin/bash
# Converts build/packages/b2op-hub-editor_<version>_amd64.deb into an Arch package next to it,
# in an Arch container, and checks the result. Run packaging/deb/build.sh first.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)

if [ -z "${B2OP_IN_CONTAINER:-}" ]; then
    # shellcheck source=packaging/container.sh
    . "$here/../container.sh"
    run_in_container b2op-convert-arch "$here" packaging/arch/convert.sh "$@"
    exit
fi

packages=$(cd "$here/../../build/packages" && pwd)
debs=("$packages"/b2op-hub-editor_*_amd64.deb)
if [ ${#debs[@]} -ne 1 ] || [ ! -f "${debs[0]}" ]; then
    echo "Expected exactly one .deb in $packages" >&2
    exit 1
fi

# What the program needs on Arch. A change here is a change of the .deb's dependencies.
expected="curl esptool freetype2 glibc python sdl3 systemd-libs"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export TERM=${TERM:-dumb}
cp "${debs[0]}" "$work/"
cd "$work"
debtap -Q ./*.deb </dev/null
package=$(basename ./*.pkg.tar.zst)

mkdir root
bsdtar -xpf "$package" -C root
cd root

# debtap guesses names from lists of package contents. Debian names it may leave as they are:
sed -i -e 's/^depend = libcurl4.*/depend = curl/' \
    -e 's/^depend = libsdl3-0.*/depend = sdl3/' \
    -e 's/^depend = libfreetype6.*/depend = freetype2/' \
    -e 's/^depend = libsystemd0.*/depend = systemd-libs/' \
    -e 's/^depend = libc6.*/depend = glibc/' \
    -e 's/^depend = python3\b.*/depend = python/' \
    -e 's/^optdepend = bluez.*/optdepend = bluez: connect to hubs over Bluetooth/' \
    -e 's/^license = .*/license = AGPL-3.0-or-later/' \
    -e 's/^packager = .*/packager = Rbel12b <Rbel12b@users.noreply.github.com>/' .PKGINFO
# It leaves out what Arch's "base" contains. Dependencies should be named all the same.
for name in curl glibc systemd-libs; do
    grep -q "^depend = $name\b" .PKGINFO || echo "depend = $name" >>.PKGINFO
done

found=$(sed -n 's/^depend = \([^<>=]*\).*/\1/p' .PKGINFO | sort | tr '\n' ' ' | sed 's/ $//')
if [ "$found" != "$expected" ]; then
    echo "Unexpected dependencies after the conversion: $found" >&2
    echo "Expected:                                     $expected" >&2
    exit 1
fi

# Packed again as makepkg does it.
rm -f .MTREE
shopt -s dotglob nullglob
files=(*)
fakeroot -- bash -c '
    set -euo pipefail
    chown -R root:root .
    bsdtar --format=mtree --options="!all,use-set,type,uid,gid,mode,time,size,sha256,link" -czf .MTREE "$@"
    bsdtar --no-fflags -cf - .MTREE "$@" | zstd -q -19 -o "../new.pkg.tar.zst"
' bash "${files[@]}"
cd ..
mv new.pkg.tar.zst "$packages/$package"
bsdtar -xOf "$packages/$package" .PKGINFO
echo "Created $packages/$package"
