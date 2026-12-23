#!/usr/bin/env bash
# Builds and runs the tests with the `coverage` preset, prints line
# coverage of the library and the CLI, and fails if the total is below a
# minimum.
#
#   scripts/coverage.sh [MIN_PERCENT]    # default: 85
#
# Also writes build/coverage/coverage.lcov, which CI uploads to Codecov.
set -euo pipefail

min=${1:-85}
cd "$(dirname "$0")/.."
build=build/coverage

# Profiles of an older build would be merged into this run's.
rm -rf "$build/profraw"
cmake --workflow --preset coverage

llvm-profdata merge -sparse "$build"/profraw/*.profraw -o "$build/coverage.profdata"
args=(
    "$build/tests/covarray_tests"
    -object "$build/tests/covarray_spdlog_tests"
    -object "$build/apps/cli/tests/covarray_cli_tests"
    "-instr-profile=$build/coverage.profdata"
    '-ignore-filename-regex=(/tests/|/vcpkg_installed/|^/usr/)'
)
llvm-cov export "${args[@]}" -format=lcov > "$build/coverage.lcov"
llvm-cov export "${args[@]}" -summary-only > "$build/coverage.json"

python3 - "$build/coverage.json" "$min" <<'PY'
import json
import os
import sys

data = json.load(open(sys.argv[1]))["data"][0]
minimum = float(sys.argv[2])
for file in data["files"]:
    lines = file["summary"]["lines"]
    name = os.path.relpath(file["filename"])
    print(f"{lines['percent']:7.2f}%  {lines['covered']:5}/{lines['count']:<5} {name}")
total = data["totals"]["lines"]["percent"]
print(f"{total:7.2f}%  total (minimum {minimum:g}%)")
sys.exit(total < minimum)
PY
