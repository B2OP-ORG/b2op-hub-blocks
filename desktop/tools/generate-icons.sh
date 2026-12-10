#!/bin/sh
# Renders data/icons/ from the web app's icon. The results are committed, so building needs
# neither program. Needs rsvg-convert and ImageMagick.
set -eu
cd "$(dirname "$0")/.."
svg=../public/favicon.svg
out=data/icons
mkdir -p "$out"
cp "$svg" "$out/b2op-hub-editor.svg"
for size in 16 24 32 48 64 128 256 512; do
    rsvg-convert -w "$size" -h "$size" "$svg" -o "$out/b2op-hub-editor-$size.png"
done
magick "$out/b2op-hub-editor-16.png" "$out/b2op-hub-editor-24.png" "$out/b2op-hub-editor-32.png" \
    "$out/b2op-hub-editor-48.png" "$out/b2op-hub-editor-64.png" "$out/b2op-hub-editor-128.png" \
    "$out/b2op-hub-editor-256.png" "$out/b2op-hub-editor.ico"
