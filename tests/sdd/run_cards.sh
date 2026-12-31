#!/bin/sh
# Runs the SDD card binaries (POSIX sh). A card fails when an observation contradicts its facts
# (non-zero exit status). Usage: run_cards.sh [CardName]
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
bindir="${SDD_BIN_DIR:-$here/bin}"   # scripts/coverage.sh runs instrumented cards from another directory
work="$bindir/work"   # cards that write files (ConfigManager) do so here, never in the repository
rm -rf "$work" "$here/checkouts"
mkdir -p "$work/haba"
export SORREL_REPO_ROOT="$root" SORREL_FACTS_DIR="$here/facts"
total=0; failed=0; skipped=0; failed_names=""
for bin in "$bindir"/*; do
    [ -f "$bin" ] && [ -x "$bin" ] || continue
    name=$(basename "$bin")
    [ -n "$1" ] && [ "$name" != "$1" ] && continue
    args=""
    case "$name" in
        PackagingAuditClass)
            if [ "${SDD_PACKAGING:-0}" != 1 ]; then skipped=$((skipped + 1)); echo "--- $name: skipped (SDD_PACKAGING=1 runs it after 'make package')"; continue; fi
            args="packaging_audit" ;;
    esac
    total=$((total + 1))
    echo "=== $name"
    if (cd "$work" && "$bin" $args); then :; else failed=$((failed + 1)); failed_names="$failed_names $name"; fi
done
echo
echo "SDD cards: $total run, $((total - failed)) passed, $failed failed, $skipped skipped"
[ "$failed" -eq 0 ] || { echo "failed:$failed_names"; exit 1; }
