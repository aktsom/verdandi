#!/usr/bin/env bash
# P2s/P2v/P2w/P2y: makes the zip of the MIDI-out PROBE: the normal zip of the same commit with the two plug-in folders replaced by the probe build (test controllers only when VERDANDI_MIDI_SPIKE is ccblock, map, map+live, cc or cc+data).
# usage: package-spike.sh <normal zip> <spike build dir (with VST3/Release)> <short commit> <out dir>
# The normal zip and the normal -latest copies are not touched; the spike has its own name and never a -latest copy.
set -eu
NORMAL="${1:?normal zip}"; BUILD="${2:?spike build dir}"; SHORT="${3:?short commit}"; OUT="${4:?out dir}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PY="$(command -v python3 || command -v python)"
STAGE="$OUT/spike-stage/Verdandi-Companion-Spike"
rm -rf "$OUT/spike-stage"; mkdir -p "$STAGE"
"$PY" -I -c "import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$NORMAL" "$OUT/spike-stage/unz"
SRC="$OUT/spike-stage/unz/Verdandi-Companion-Test"
[ -d "$SRC" ] || SRC="$(find "$OUT/spike-stage/unz" -maxdepth 1 -mindepth 1 -type d | head -n 1)"
cp -r "$SRC/." "$STAGE/"
ARCH="x86_64-win"
swap() { # <target> <name>
    local src="$BUILD/VST3/Release/$1.vst3" dst="$STAGE/$2.vst3"
    [ -f "$src/Contents/$ARCH/$1.vst3" ] || { echo "missing $src/Contents/$ARCH/$1.vst3"; exit 1; }
    [ -d "$dst/Contents" ] || { echo "the normal zip has no $2.vst3"; exit 1; }
    cp "$src/Contents/$ARCH/$1.vst3" "$dst/Contents/$ARCH/$2.vst3"
    cp "$src/Contents/Resources/moduleinfo.json" "$dst/Contents/Resources/moduleinfo.json"
    sed -i "s/\"Name\": \"$1\"/\"Name\": \"$2\"/" "$dst/Contents/Resources/moduleinfo.json"
}
swap companion_6mono "Verdandi Companion Test 6 mono"
swap companion_3stereo "Verdandi Companion Test 3 stereo"
swap companion_single "Verdandi Companion Test SINGLE"
sed "s/@COMMIT@/$SHORT/g" "$HERE/../install/README-spike.txt" > "$STAGE/README.txt"
sed -i 's/\r$//; s/$/\r/' "$STAGE/README.txt"
ZIP="Verdandi-Companion-Spike-$SHORT.zip"
rm -f "$OUT/$ZIP"
"$PY" -I - "$OUT/spike-stage/Verdandi-Companion-Spike" "$OUT/$ZIP" << 'PYEOF'
import os, sys, zipfile
root, out = sys.argv[1], sys.argv[2]
top = os.path.basename(root)
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for d, _, files in os.walk(root):
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, top + "/" + os.path.relpath(p, root).replace(os.sep, "/"))
PYEOF
rm -rf "$OUT/spike-stage"
echo "made $OUT/$ZIP"
(cd "$OUT" && sha256sum "$ZIP" | tee "$ZIP.sha256")
