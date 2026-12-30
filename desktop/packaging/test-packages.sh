#!/bin/sh
# Installs the packages from build/packages/ on clean systems, runs the program and removes
# them again. Arguments choose what to test; without any, everything:
#
#   test-packages.sh [debian] [ubuntu] [arch] [appimage]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
packages=$(cd "$here/../build/packages" && pwd)
version=$(sed -n 's/^  "version": "\(.*\)",$/\1/p' "$here/../../package.json")
engine=${CONTAINER:-docker}

# on_clean_system <image> <script>: runs the script in a new container, after $common.
on_clean_system() {
    echo "=== $1"
    "$engine" run --rm --volume "$packages:/packages:ro" --env "VERSION=$version" "$1" sh -euc "$common$2"
}

# shellcheck disable=SC2016 # expanded in the container
common='
fail() { echo "FAILED: $1" >&2; exit 1; }
# check_program <command…>: the program starts, finds its data, and the system is complete.
check_program() {
    "$@" --version | grep -Fx "b2op-hub-editor $VERSION" || fail "--version"
    "$@" --doctor >/tmp/doctor || fail "--doctor"
    cat /tmp/doctor
    ! grep -q MISSING /tmp/doctor || fail "resources missing"
    [ ! -e "$HOME/.config/b2op-hub-editor" ] || fail "--doctor wrote files"
}
check_tools() {
    grep -Eq "^  python3 +3\.[0-9]+" /tmp/doctor || fail "python3 not usable"
    grep -Eq "^  esptool +[45]\.[0-9]+" /tmp/doctor || fail "esptool not usable"
}
# check_window <command…>: opens its window on a virtual display and keeps running. Needs Xvfb.
check_window() {
    Xvfb :9 -screen 0 1366x768x24 >/dev/null 2>&1 &
    sleep 2
    code=0
    DISPLAY=:9 timeout 6 "$@" >/tmp/window 2>&1 || code=$?
    log=$HOME/.local/state/b2op-hub-editor/b2op-hub-editor.log
    cat "$log" || true
    # SDL turns the signal of timeout into a polite quit.
    [ "$code" = 0 ] || [ "$code" = 124 ] || { cat /tmp/window; fail "the window ended with $code"; }
    grep -q "Drawing with" "$log" || fail "no window"
    ! grep -E "\[(error|warning)\]" "$log" || fail "problems in the log"
    rm -rf "$HOME/.local/state/b2op-hub-editor" "$HOME/.config/b2op-hub-editor"
}
check_nothing_left() {
    left=$(find / -xdev \( -path /proc -o -path /sys -o -path /packages \) -prune -o -iname "*b2op*" -print)
    [ -z "$left" ] || fail "left behind: $left"
}
'

# shellcheck disable=SC2016
deb='
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install --yes -qq /packages/b2op-hub-editor_*_amd64.deb >/tmp/install 2>&1 || { cat /tmp/install; exit 1; }
check_program b2op-hub-editor
check_tools
apt-get install --yes -qq xvfb >/dev/null 2>&1
check_window b2op-hub-editor
test -f /usr/lib/udev/rules.d/70-b2op-hub.rules || fail "no udev rules"
apt-get purge --yes -qq b2op-hub-editor >/dev/null
check_nothing_left
'

# shellcheck disable=SC2016
arch='
sed -i "/^NoExtract/d" /etc/pacman.conf # the image leaves out documentation
pacman -Syu --noconfirm >/dev/null 2>&1
pacman -U --noconfirm /packages/b2op-hub-editor-*.pkg.tar.zst >/tmp/install 2>&1 || { cat /tmp/install; exit 1; }
! grep -iE "warning|error" /tmp/install || fail "pacman complained"
check_program b2op-hub-editor
check_tools
pacman -S --noconfirm xorg-server-xvfb >/dev/null 2>&1
check_window b2op-hub-editor
pacman -Qkk b2op-hub-editor || fail "files differ from the package"
pacman -Rns --noconfirm b2op-hub-editor >/dev/null
rm -f /var/log/pacman.log
check_nothing_left
'

# shellcheck disable=SC2016
appimage='
# No FUSE in a container, so the AppImage unpacks itself.
export APPIMAGE_EXTRACT_AND_RUN=1
stripped=$(echo /packages/b2op-hub-editor-"$VERSION"-x86_64.AppImage)
full=$(echo /packages/b2op-hub-editor-"$VERSION"-full-x86_64.AppImage)

# A program from outside must see the environment of the system, not ours.
mkdir /tmp/bin
cat >/tmp/bin/python3 <<"SCRIPT"
#!/bin/sh
env >/tmp/python-environment
echo "Python 3.12.0"
SCRIPT
chmod +x /tmp/bin/python3
export PATH="/tmp/bin:$PATH" LD_LIBRARY_PATH=/opt/of-the-system
if command -v apt-get >/dev/null; then
    { apt-get update -qq && apt-get install --yes -qq xvfb; } >/dev/null 2>&1
else
    dnf install --assumeyes --quiet xorg-x11-server-Xvfb >/dev/null 2>&1
fi
check_program "$stripped"
grep -q "/tmp/bin/python3" /tmp/doctor || fail "fake python3 not found"
grep -Fx "PATH=$PATH" /tmp/python-environment || fail "PATH changed"
grep -Fx "LD_LIBRARY_PATH=/opt/of-the-system" /tmp/python-environment || fail "LD_LIBRARY_PATH changed"
! grep -E "^(APPDIR|APPIMAGE|ARGV0|OWD)=" /tmp/python-environment || fail "AppImage variables passed on"

grep -Eq "^  tools +not in this package" /tmp/doctor || fail "the stripped AppImage has a tools folder"
check_window "$stripped"
check_program "$full"
grep -Eq "^  tools +/.*/tools$" /tmp/doctor || fail "the full AppImage has no tools folder"
'

[ $# -gt 0 ] || set -- debian ubuntu arch appimage
for system; do
    case $system in
    debian) on_clean_system debian:13 "$deb" ;;
    ubuntu) on_clean_system ubuntu:26.04 "$deb" ;;
    arch) on_clean_system archlinux:latest "$arch" ;;
    appimage)
        # The oldest system that is supported, one between and a different family.
        on_clean_system debian:12 "$appimage"
        on_clean_system ubuntu:24.04 "$appimage"
        on_clean_system fedora:latest "$appimage"
        ;;
    *)
        echo "Unknown system: $system" >&2
        exit 2
        ;;
    esac
done
echo "All packages passed."
