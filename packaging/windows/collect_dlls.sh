#!/usr/bin/env bash
#-----------------------------------------------------------------------------
# Collect the non-Qt MinGW runtime DLLs a staged Windows install needs.
#
# windeployqt copies the Qt DLLs and plugins, but not their transitive
# non-Qt dependencies (PROJ drags in curl/sqlite/tiff/..., the C++ runtime
# needs libstdc++/libgcc/winpthread, ...). This walks the PE import tables
# of everything staged and copies each referenced DLL that resolves inside
# the MSYS2 flavor's bin directory - Windows system DLLs (kernel32 &
# friends) are not there and are skipped automatically.
#
# Usage: collect_dlls.sh <staging-dir>
#-----------------------------------------------------------------------------
set -euo pipefail

STAGING=$(cd "${1:?usage: collect_dlls.sh <staging-dir>}" && pwd)
# MSYS2 flavor prefix (MINGW64 -> /mingw64, UCRT64 -> /ucrt64, ...).
MINGW_BIN="${MSYSTEM_PREFIX:-/mingw64}/bin"
[ -d "$MINGW_BIN" ] || { echo "error: $MINGW_BIN not found (not an MSYS2 shell?)" >&2; exit 1; }

declare -A seen=()
queue=()

enqueue() {
    local name=$1
    [ -n "$name" ] || return 0
    local key=${name,,}
    [ -n "${seen[$key]:-}" ] && return 0
    seen[$key]=1
    local src="$MINGW_BIN/$name"
    if [ -f "$src" ]; then
        cp -f "$src" "$STAGING/"
        echo "collected: $name"
        queue+=("$name")
    fi
}

# Seed with the executable and every DLL already in staging (windeployqt's
# output), then walk the import tables breadth-first.
for f in "$STAGING"/*.exe "$STAGING"/*.dll; do
    [ -e "$f" ] || continue
    enqueue "$(basename "$f")"
done

while [ ${#queue[@]} -gt 0 ]; do
    cur=${queue[0]}
    queue=("${queue[@]:1}")
    while IFS= read -r dep; do
        dep=${dep%$'\r'}
        enqueue "$dep"
    done < <(objdump -p "$STAGING/$cur" 2>/dev/null \
             | sed -n 's/^[[:space:]]*DLL Name:[[:space:]]*//p')
done

echo "collect_dlls: $(find "$STAGING" -maxdepth 1 -type f | wc -l) top-level files staged"