#!/usr/bin/env bash
# Makes the probe zip from a build folder. usage: package-probe.sh <build dir> <config> <short commit> <out dir>
# The zip holds the two probe folders (named like the plug-ins), install.cmd, uninstall.cmd and README.txt.
set -eu
BUILD="${1:?build dir}"; CONFIG="${2:?config}"; SHORT="${3:?short commit}"; OUT="${4:?out dir}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROBE="$HERE/../probe"
STAGE="$OUT/stage/Verdandi-Probe-Params"
rm -rf "$OUT/stage"; mkdir -p "$STAGE"
ARCH="x86_64-win"
pack() { # <target> <name>
    local src="$BUILD/VST3/$CONFIG/$1.vst3" dst="$STAGE/$2.vst3"
    [ -d "$src" ] || { echo "missing $src"; exit 1; }
    mkdir -p "$dst/Contents"
    cp -r "$src/Contents/." "$dst/Contents/"
    mv "$dst/Contents/$ARCH/$1.vst3" "$dst/Contents/$ARCH/$2.vst3"
    sed -i "s/\"Name\": \"$1\"/\"Name\": \"$2\"/" "$dst/Contents/Resources/moduleinfo.json"
}
pack probe_params "Verdandi Probe Params"
pack probe_params_units "Verdandi Probe Params Units"
cp "$PROBE/install/install.cmd" "$PROBE/install/uninstall.cmd" "$STAGE/"
sed "s/@COMMIT@/$SHORT/g" "$PROBE/install/README-probe.txt" > "$STAGE/README.txt"
sed -i 's/\r$//; s/$/\r/' "$STAGE/README.txt"
ZIP="Verdandi-Probe-Params-$SHORT.zip"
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
