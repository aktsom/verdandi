#!/usr/bin/env bash
# Makes the runtime folder of the companion (plugin stage P1) from the standalone's zip (the one windows-m1 builds on this very commit) and the companion's own build.
# usage: make-runtime.sh <folder with the standalone zip (m1-zip)> <folder with norns-companion.exe and its DLLs> <out folder>
# The runtime is a COPY: it is installed in a folder of its own, never in the standalone's, and it holds no launcher, no maiden and no standalone norns.exe, so nothing in it can be taken for the standalone
# (the standalone's launcher only ever ends programs that run from its own folder).
set -eu
ZIPDIR="${1:?folder with the standalone zip}"; COMP="${2:?companion folder}"; OUT="${3:?out folder}"
PY="$(command -v python3 || command -v python)"
ZIP="$(ls "$ZIPDIR"/*.zip | grep -v -i asio | head -1)"
echo "standalone zip: $ZIP"
rm -rf "$OUT"; mkdir -p "$OUT"
"$PY" -I -c "import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$ZIP" "$OUT.x"
APP="$(find "$OUT.x" -maxdepth 2 -name norns.exe -printf '%h\n' | head -1)"
[ -n "$APP" ] || { echo "no norns.exe in the standalone zip"; exit 1; }
cp -r "$APP/." "$OUT/"
rm -rf "$OUT.x"
# out: what the standalone's start-up needs and the companion does not
rm -f "$OUT/Verdandi.exe" "$OUT/norns.exe" "$OUT/ws-wrapper.exe"
rm -rf "$OUT/maiden"
# P2a: MinGit (tools/mingit: 375 files, 94 MB, 187 of the package's 235 DLLs and EXEs) is the standalone's installer of scripts; no code of norns calls git, and it made the first start scan the most. Left out of the plug-in's runtime
# (a script that runs git itself through os.execute would not find it: decision D-P2A-2, reversible by deleting this line). busybox.exe stays (norns' shell).
rm -rf "$OUT/tools"
# in: the companion's norns and its DLLs (the same DLLs as the standalone's: copied only when missing)
cp "$COMP/norns-companion.exe" "$OUT/"
# the companion-only check class (plugin/sc): one line in sclang.log says whether MiPlaits and the UGens of the packs are classes. Not in the standalone zip
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$OUT/sc/companion-check"
cp "$HERE/../sc/VerdandiCompanionCheck.sc" "$OUT/sc/companion-check/"
# nothing of the script twins may ever be in the runtime (no licence on twins: its engine is built on the owner's PC, twins\ holds only the recipe tools)
if find "$OUT" \( -iname 'Twins.scx' -o -iname 'Twins.sc' -o -iname 'Twins.cpp' -o -iname 'Twins.so*' -o -iname 'engine_twins*' \) | grep -q .; then echo "ERROR: something of the script twins is in the runtime"; exit 1; fi
# the built-in test script (needs no grid, no mods, no other script): first start of a PC without a standalone copies dust-seed\code into the companion's own dust\code (companion_engine_win.c)
mkdir -p "$OUT/dust-seed/code/verdandi plug-in test"
cp "$HERE/../scripts/verdandi plug-in test/verdandi plug-in test.lua" "$OUT/dust-seed/code/verdandi plug-in test/"
echo "put here by the Verdandi plug-in; it is replaced by a newer version of the same script at the next start while this file is here. Delete this file to keep your own changes." > "$OUT/dust-seed/code/verdandi plug-in test/verdandi-plugin-seed.txt"
for d in "$COMP"/*.dll; do [ -f "$d" ] && [ ! -f "$OUT/$(basename "$d")" ] && cp "$d" "$OUT/"; done
# the standalone's PortAudio DLLs (sound card access) are not needed by the companion: left out so that nothing in this folder can open a card
rm -f "$OUT"/libportaudio*.dll
{ echo "Verdandi companion runtime (plugin stage P1)"; echo "commit ${GITHUB_SHA:-unknown}"; } > "$OUT/BUILD.txt"
du -sh "$OUT" | tee -a "$OUT/BUILD.txt"
ls "$OUT" | head -40
