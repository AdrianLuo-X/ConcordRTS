#!/usr/bin/env bash
# Run from the source root after building the portable core targets.
set -euo pipefail
umask 077
export LC_ALL=C
if [[ $# != 2 || $(uname -sm) != "Linux x86_64" ]]; then
    echo "Usage on Linux x86-64: bash $0 CORE_BUILD NEW_OUTPUT" >&2
    exit 2
fi

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
source_dir=$(pwd -P)
build=$(cd -- "$1" && pwd -P)
cache="$build/CMakeCache.txt"
for setting in "CMAKE_HOME_DIRECTORY:INTERNAL=$source_dir" \
               "CONCORD_PORTABLE_CORE:BOOL=ON" "CMAKE_BUILD_TYPE:STRING=Release"; do
    if ! grep -Fxq -- "$setting" "$cache"; then
        echo "Expected a Release portable core configured from this source tree" >&2
        exit 2
    fi
done
compiler=$(sed -n 's/^CMAKE_CXX_COMPILER:[^=]*=//p' "$cache")
session="$build/concord_production_session_recovery_smoke"
secure="$build/concord_secure_bytes_contract"
map="$source_dir/tests/fixtures/runtime_production_committed_tick.map"
if [[ ! -x $compiler || ! -x $secure || ! -x $session || ! -f $map ]]; then
    echo "Missing compiler, core targets or committed tick fixture" >&2
    exit 2
fi

# Claim a fresh directory, retaining all outputs even on failure.
mkdir -- "$2"
out=$(cd -- "$2" && pwd -P)
mkdir -- "$out"/{tmp,committed,recovery,mission}
export TMPDIR="$out/tmp"
"$compiler" -std=c++20 -O2 -DNDEBUG -ffp-contract=off -fno-fast-math -pthread \
    "$here/LinuxCoreAbi.cpp" -latomic -o "$out/linux-core-abi"
"$out/linux-core-abi"
"$secure"
CONCORD_RECOVERY_CONTRACT_OUTPUT="$out/recovery" \
CONCORD_TEAM_MISSION_RECOVERY_OUTPUT="$out/mission" "$session"
CONCORD_PRODUCTION_COMMITTED_TICK_OUTPUT="$out/committed" \
CONCORD_PRODUCTION_COMMITTED_TICK_MAP="$map" "$session" --committed-tick

# Cover relative names and every byte of the 4 tick, 27 session and 22 mission files.
cd -- "$out"
find committed recovery mission -type f -print0 | sort -z | xargs -0 -r sha256sum > files.sha256
# The session fixture reserves a per-process directory. Keep that physical
# path in files.sha256, but compare the same logical filenames on each run.
run=(recovery/*)
if [[ $(wc -l < files.sha256) != 54 || ${#run[@]} != 1 || ! -d ${run[0]} ||
      ! ${run[0]} =~ ^recovery/run-[0-9]+-0$ ]]; then
    echo "Unexpected production output layout" >&2
    exit 1
fi
report=498ca6ca5d09bf66c7712500341bb24a03b324993770bd381606579dce6549bc
echo "$report  committed/result.txt" | sha256sum --check -
sed -E '/  committed\/result\.txt$/d; s@  recovery/run-[0-9]+-0/@  recovery/@' \
    files.sha256 > outputs.sha256
expected=2848cdf67a0d7d15cecc980a7b2c2bc3ac790747d0839e733f773c7bb0e3ab9e
echo "$expected  outputs.sha256" | sha256sum --check -
echo "All 53 production outputs match the reference"
