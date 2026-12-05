#!/usr/bin/env bash
#
# receive.sh — server-side installer for b2op-hub-blocks uploads.
#
# Invoked over ssh by the deploy workflow / deploy.sh after the
# tarball and this script land in a staging dir:
#
#   ./receive.sh --tarball /path/blocks-html.tar.gz \
#                --dest    /var/www/code \
#                --commit  <sha> \
#                --ref     <ref> \
#                [--version <x.y.z>]   (default: version.json in the tarball)
#
# Every version is kept. Layout of <dest>:
#
#   index.html      loader (deploy/loader.html, shipped in the build as
#                   loader.html): opens the version saved in localStorage
#                   ("b2op.version"), else the latest, and saves it
#   versions.json   { "latest": "x.y.z", "versions": [{ "version", "date" }] }
#   favicon.svg     copied from the latest version
#   v/<version>/    one build each, with a RELEASE file
#
# Redeploying an existing version replaces just that version's folder
# (atomic swap). A flat pre-versioning install in <dest> is removed on
# the first versioned deploy. Nothing outside <dest> is touched.

set -euo pipefail

TARBALL=""
DEST=""
COMMIT=""
REF=""
VERSION=""

log() { printf '[receive] %s\n' "$*" >&2; }
die() { log "error: $*"; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --tarball) TARBALL="${2:?}"; shift 2 ;;
        --dest)    DEST="${2:?}";    shift 2 ;;
        --commit)  COMMIT="${2:-}";  shift 2 ;;
        --ref)     REF="${2:-}";     shift 2 ;;
        --version) VERSION="${2:-}"; shift 2 ;;
        -h|--help)
            sed -n '2,26p' "$0"
            exit 0
            ;;
        *) die "unknown argument: $1" ;;
    esac
done

[ -n "$TARBALL" ] || die "--tarball required"
[ -n "$DEST" ]    || die "--dest required"
[ -f "$TARBALL" ] || die "tarball not found: $TARBALL"

case "$DEST" in
    ""|/|/root|/home|/var|/etc|/usr|/bin|/sbin|/opt|/tmp)
        die "refusing to deploy into $DEST"
        ;;
esac

VERSION_RE='^[0-9]+\.[0-9]+\.[0-9]+([-+][0-9A-Za-z.-]+)?$'
STAMP="$(date -u +%Y%m%dT%H%M%SZ)"
VDIR="$DEST/v"
INCOMING="$VDIR/.incoming-$$"

mkdir -p -- "$VDIR"
rm -rf -- "$INCOMING"
trap 'rm -rf -- "$INCOMING"' EXIT

log "unpacking into $INCOMING"
mkdir -p -- "$INCOMING"
tar -xzf "$TARBALL" -C "$INCOMING"

[ -f "$INCOMING/index.html" ] || die "unpacked tree has no index.html"

if [ -z "$VERSION" ]; then
    [ -f "$INCOMING/version.json" ] || die "no version.json in the build and no --version given"
    VERSION="$(sed -n 's/.*"version"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$INCOMING/version.json" | head -n1)"
fi
printf '%s' "$VERSION" | grep -qE "$VERSION_RE" || die "bad version: '$VERSION'"

cat > "$INCOMING/RELEASE" <<EOF
version:   $VERSION
timestamp: $STAMP
commit:    $COMMIT
ref:       $REF
EOF

TARGET="$VDIR/$VERSION"
OLD="$VDIR/.old-$VERSION"
if [ -e "$TARGET" ]; then
    log "replacing existing version $VERSION"
    rm -rf -- "$OLD"
    mv -Tf -- "$TARGET" "$OLD"
else
    log "installing new version $VERSION"
fi
mv -Tf -- "$INCOMING" "$TARGET"
rm -rf -- "$OLD"

# Flat install from before versioning (its RELEASE sits in <dest>): drop it,
# keeping only v/ (the loader and index are rewritten below).
if [ -f "$DEST/RELEASE" ]; then
    log "removing pre-versioning install from $DEST"
    find "$DEST" -mindepth 1 -maxdepth 1 ! -name v -exec rm -rf -- {} +
fi

# ── versions.json ────────────────────────────────────────────────────────────

VERSIONS="$(
    for d in "$VDIR"/*/; do
        v="$(basename -- "$d")"
        [ -f "$d/index.html" ] || continue
        printf '%s' "$v" | grep -qE "$VERSION_RE" || continue
        printf '%s\n' "$v"
    done | sort -rV
)"
[ -n "$VERSIONS" ] || die "no versions installed in $VDIR"

# Latest = highest release; a pre-release only when there is no release.
LATEST="$(printf '%s\n' "$VERSIONS" | grep -v -- '-' | head -n1 || true)"
[ -n "$LATEST" ] || LATEST="$(printf '%s\n' "$VERSIONS" | head -n1)"

ENTRIES=""
while IFS= read -r v; do
    date="$(sed -n 's/^timestamp:[[:space:]]*//p' "$VDIR/$v/RELEASE" 2>/dev/null | head -n1 || true)"
    entry="{\"version\":\"$v\""
    [ -n "$date" ] && entry="$entry,\"date\":\"$date\""
    entry="$entry}"
    ENTRIES="${ENTRIES:+$ENTRIES,}$entry"
done <<< "$VERSIONS"
INDEX_JSON="{\"latest\":\"$LATEST\",\"versions\":[$ENTRIES]}"

printf '%s\n' "$INDEX_JSON" > "$DEST/.versions.json.tmp"
mv -f -- "$DEST/.versions.json.tmp" "$DEST/versions.json"

if [ -f "$VDIR/$LATEST/favicon.svg" ]; then
    cp -f -- "$VDIR/$LATEST/favicon.svg" "$DEST/.favicon.svg.tmp"
    mv -f -- "$DEST/.favicon.svg.tmp" "$DEST/favicon.svg"
fi

# ── Loader (root index.html) ─────────────────────────────────────────────────
# deploy/loader.html, shipped in each build as loader.html; the latest
# version's copy wins (deploying an older version keeps the newer loader).

LOADER="$VDIR/$LATEST/loader.html"
[ -f "$LOADER" ] || LOADER="$TARGET/loader.html"
if [ -f "$LOADER" ]; then
    cp -f -- "$LOADER" "$DEST/.index.html.tmp"
    mv -f -- "$DEST/.index.html.tmp" "$DEST/index.html"
else
    log "warning: no loader.html in $LATEST or $VERSION; root index.html left as is"
fi

rm -f -- "$TARBALL"

log "versions: $(printf '%s' "$VERSIONS" | tr '\n' ' ')(latest $LATEST)"
log "done"
