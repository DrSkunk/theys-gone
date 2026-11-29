#!/usr/bin/env bash
# Rebuilds tools/test_protocol.cpp once per COOP_MUTANT_IS(n) twin in src/coop/*.hpp and fails if the
# tests still pass with that rule disabled, or if the unmutated tests fail.
set -euo pipefail
cd "$(dirname "$0")/.."
CXX=${CXX:-c++}
bin=$(mktemp /tmp/theys-gone-mutant.XXXXXX)
trap 'rm -f "$bin"' EXIT
build() { "$CXX" -std=c++20 -Wall -Wextra -Werror -DCOOP_MUTANT="$1" tools/test_protocol.cpp -o "$bin"; }

ids=$(grep -ho 'COOP_MUTANT_IS([0-9]*)' src/coop/*.hpp | tr -dc '0-9\n' | sort -n | uniq)
[ -n "$ids" ] || { echo "no mutation twins found"; exit 1; }
build 0 && "$bin" >/dev/null || { echo "unmutated tests fail"; exit 1; }

survivors=()
for id in $ids; do
    where=$(grep -n "COOP_MUTANT_IS($id)" src/coop/*.hpp | head -1 | cut -d: -f1,2)
    build "$id"
    if { "$bin" >/dev/null 2>&1; } 2>/dev/null; then
        echo "SURVIVED twin $id ($where)"
        survivors+=("$id")
    else
        echo "killed   twin $id ($where)"
    fi
done
[ ${#survivors[@]} -eq 0 ] || { echo "${#survivors[@]} twin(s) passed the tests"; exit 1; }
echo "all $(wc -w <<<"$ids" | tr -d ' ') twins killed"
