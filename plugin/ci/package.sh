#!/usr/bin/env bash
# Makes the release zip from a build folder. usage: package.sh <build dir> <config> <short commit> <out dir>
# The zip holds the three plug-in folders (named like the plug-ins), install.cmd, uninstall.cmd and README.txt.
set -eu
BUILD="${1:?build dir}"; CONFIG="${2:?config}"; SHORT="${3:?short commit}"; OUT="${4:?out dir}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PLUGIN="$HERE/.."
STAGE="$OUT/stage/Verdandi-Companion-Test"
rm -rf "$OUT/stage"; mkdir -p "$STAGE"
ARCH="x86_64-win"
pack() { # <target> <name>
    local src="$BUILD/VST3/$CONFIG/$1.vst3" dst="$STAGE/$2.vst3"
    [ -d "$src" ] || { echo "missing $src"; exit 1; }
    mkdir -p "$dst/Contents"
    cp -r "$src/Contents/." "$dst/Contents/"
    # the binary inside carries the name of the plug-in
    mv "$dst/Contents/$ARCH/$1.vst3" "$dst/Contents/$ARCH/$2.vst3"
    # the module list names the module like the file
    sed -i "s/\"Name\": \"$1\"/\"Name\": \"$2\"/" "$dst/Contents/Resources/moduleinfo.json"
}
pack companion_6mono "Verdandi Companion Test 6 mono"
pack companion_3stereo "Verdandi Companion Test 3 stereo"
pack companion_single "Verdandi Companion Test SINGLE"
# stage P1: the runtime of the companion (norns-companion.exe, SuperCollider, lua, sc ...), made by make-runtime.sh; RUNTIME_DIR is optional (a zip without it still installs, and says so)
if [ -n "${RUNTIME_DIR:-}" ] && [ -d "$RUNTIME_DIR" ]; then
    mkdir -p "$STAGE/runtime"
    cp -r "$RUNTIME_DIR/." "$STAGE/runtime/"
fi
cp "$PLUGIN/install/install.cmd" "$PLUGIN/install/uninstall.cmd" "$STAGE/"
sed "s/@COMMIT@/$SHORT/g" "$PLUGIN/install/README-zip.txt" > "$STAGE/README.txt"
sed -i 's/\r$//; s/$/\r/' "$STAGE/README.txt"
ZIP="Verdandi-Companion-Test-$SHORT.zip"
rm -f "$OUT/$ZIP"
PY="$(command -v python3 || command -v python)"
"$PY" -I - "$OUT/stage" "$OUT/$ZIP" << 'PYEOF'
import os, sys, zipfile
root, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for d, _, files in os.walk(root):
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.relpath(p, root).replace(os.sep, "/"))
PYEOF
echo "made $OUT/$ZIP"
(cd "$OUT" && sha256sum "$ZIP" | tee "$ZIP.sha256")
