#!/usr/bin/env bash
# Cross-compiles the co-op plugin (Windows x64 DLL) with MinGW-w64.
set -euo pipefail
cd -- "$(dirname -- "$0")"
CXX="${CXX:-x86_64-w64-mingw32-g++}"
mkdir -p package
# Release builds pass COOP_VERSION; local builds are marked as development builds.
coop_version="${COOP_VERSION:-$(tr -d '[:space:]' < version.txt)-dev}"
case "$coop_version" in *[!0-9A-Za-z.+-]*) echo "invalid COOP_VERSION: $coop_version" >&2; exit 1 ;; esac
# COOP_GUARD_ALLOC=1 makes a diagnostic build (src/coop/guard_alloc.cpp) in package/TheysGone-guard.asi.
out=package/TheysGone.asi; flags=-s
if [ -n "${COOP_GUARD_ALLOC:-}" ]; then
    out=package/TheysGone-guard.asi; flags="-DCOOP_GUARD_ALLOC -g1"; coop_version="$coop_version+guard"
fi
# shellcheck disable=SC2086
"$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -shared -static $flags \
  -DCOOP_VERSION="\"${coop_version}\"" \
  -o "$out" src/coop/*.cpp \
  -lws2_32 -lbcrypt -Wl,--subsystem,windows -Wl,--no-insert-timestamp
mkdir -p package/BendGame/Content/Paks
cp assets/branding/pakchunk99-TheysGone_Brand_P.pak package/BendGame/Content/Paks/
echo "built $out ($coop_version)"
