#!/usr/bin/env bash
# Fetches the Steinberg VST3 SDK (MIT licence) at the PINNED release and checks the commit. usage: fetch-sdk.sh <target dir>
# Only the four parts the build needs are fetched (base, cmake, pluginterfaces, public.sdk): no VSTGUI, no tutorials, no docs.
set -eu
DEST="${1:?usage: fetch-sdk.sh <target dir>}"
TAG="v3.8.1_build_84"
COMMIT="3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96"
if [ -f "$DEST/CMakeLists.txt" ] && [ "$(git -C "$DEST" rev-parse HEAD 2> /dev/null)" = "$COMMIT" ]; then
    echo "SDK already there at $COMMIT"
    exit 0
fi
rm -rf "$DEST"
git clone --quiet --depth 1 --branch "$TAG" https://github.com/steinbergmedia/vst3sdk.git "$DEST"
GOT="$(git -C "$DEST" rev-parse HEAD)"
if [ "$GOT" != "$COMMIT" ]; then
    echo "ERROR: the tag $TAG is at $GOT, expected $COMMIT (the pin is checked so that a moved tag cannot change the build)"
    exit 1
fi
git -C "$DEST" submodule update --quiet --init --depth 1 base cmake pluginterfaces public.sdk
echo "SDK $TAG ($COMMIT) is in $DEST"
for d in base cmake pluginterfaces public.sdk; do echo "  $d: $(git -C "$DEST/$d" rev-parse --short=8 HEAD)"; done
