#!/bin/bash
# M50 stage 0, evidence tool (needs unifdef): evaluates the conditionals of the files that carry virtual grid parts for three builds (Linux desktop, Windows, Mac) and writes the result per file,
# so that two commits can be compared with diff. "old" = the macro names before M50 (VGRID_ROTATE), "new" = VGRID_WINDOW / VGRID_SWITCH. run from the repository root of each commit.
# usage: views.sh OUTDIR MODE   MODE=old|new ; evaluates the conditionals of the grid files for three builds with unifdef
out=$1; mode=$2; mkdir -p $out
F="matron/src/platform/macos/sdl_bridge.cc matron/src/platform/macos/sdl_bridge.h matron/src/platform/macos/vgrid_skin.c matron/src/platform/macos/vgrid_skin.h matron/src/platform/macos/vgrid_device.c matron/src/platform/macos/vgrid_device.h matron/src/weaver.cc matron/src/device/device_list.cc matron/src/device/device_list.h matron/src/device/device_monome.cc matron/src/device/device_monome.h"
if [ $mode = old ]; then
  LIN="-DNORNS_DESKTOP -DNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -DVGRID_ROTATE"
  WIN="-DNORNS_DESKTOP -DNORNS_LINUX_DESKTOP -DNORNS_WINDOWS -UVGRID_ROTATE"
  MAC="-DNORNS_DESKTOP -UNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -UVGRID_ROTATE"
else
  LIN="-DNORNS_DESKTOP -DNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -DVGRID_WINDOW -DVGRID_SWITCH"
  WIN="-DNORNS_DESKTOP -DNORNS_LINUX_DESKTOP -DNORNS_WINDOWS -UVGRID_WINDOW -UVGRID_SWITCH"
  MAC="-DNORNS_DESKTOP -UNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -UVGRID_WINDOW -UVGRID_SWITCH"
fi
for v in LIN WIN MAC; do
  for f in $F; do
    n=$(echo $f | tr / _)
    unifdef ${!v} $f 2>/dev/null | grep -v 'platform/common/vgrid_features.h' > $out/$v.$n
  done
done
