#!/usr/bin/env bash
# Records a CPU profile of a command with perf and renders it as a flame
# graph SVG. See docs/performance.md.
#
#   scripts/flamegraph.sh OUT.svg -- build/profile/apps/cli/covarray verify FILE
#
# Needs perf, and Brendan Gregg's FlameGraph scripts
# (https://github.com/brendangregg/FlameGraph): set FLAMEGRAPH_DIR to a
# checkout of them. Build the command with the `profile` preset, which
# keeps frame pointers, or the stacks will be cut short.
#
# Records user-space cycles only (`cycles:u`, `--user-callchains`), which
# works with the default kernel.perf_event_paranoid=2: no root needed.
set -euo pipefail

if [[ $# -lt 3 || $2 != "--" ]]; then
    echo "usage: $0 OUT.svg -- COMMAND [ARGS...]" >&2
    exit 2
fi
out=$1
shift 2

: "${FLAMEGRAPH_DIR:?set FLAMEGRAPH_DIR to a checkout of https://github.com/brendangregg/FlameGraph}"
frequency=${PERF_FREQUENCY:-1999}
title=${FLAMEGRAPH_TITLE:-$(basename "$1") ${*:2}}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

perf record -e cycles:u -F "$frequency" --call-graph fp --user-callchains \
    -o "$work/perf.data" -- "$@"
# Perl warns about every unset LC_* variable without this.
export LC_ALL=C
perf script -i "$work/perf.data" | perl "$FLAMEGRAPH_DIR/stackcollapse-perf.pl" |
    sed -E 's/\(anonymous namespace\):://g' |
    perl "$FLAMEGRAPH_DIR/flamegraph.pl" --title "$title" --width 1400 >"$out"
echo "wrote $out" >&2
