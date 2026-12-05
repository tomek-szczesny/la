#!/bin/sh
# Regression tests for la_dedup's overlap resolution.
#
# Each case is a gcode file in cases/ with a matching .expect holding the
# expected output of `la_strip | la_dedup`. The rule each case pins down is
# written in a comment at the top of the case file, and the .expect files were
# derived from those rules rather than captured from a run, so they assert
# intended behaviour instead of snapshotting whatever the code happened to do.
#
# Run it with:  make -C src test      or      sh test/run.sh

set -u

here=$(cd "$(dirname "$0")" && pwd)
strip=$here/../src/bin/la_strip
dedup=$here/../src/bin/la_dedup

for tool in "$strip" "$dedup"; do
    if [ ! -x "$tool" ]; then
        echo "error: $tool not found, run make in src/ first" >&2
        exit 1
    fi
done

pass=0
fail=0
actual=$(mktemp)
trap 'rm -f "$actual"' EXIT

for input in "$here"/cases/*.gcode; do
    name=$(basename "$input" .gcode)
    expect=$here/cases/$name.expect

    if [ ! -f "$expect" ]; then
        printf '  FAIL  %-26s (no .expect file)\n' "$name"
        fail=$((fail + 1))
        continue
    fi

    "$strip" < "$input" 2>/dev/null | "$dedup" 2>/dev/null > "$actual"

    if cmp -s "$expect" "$actual"; then
        printf '  PASS  %s\n' "$name"
        pass=$((pass + 1))
    else
        printf '  FAIL  %s\n' "$name"
        diff -u "$expect" "$actual" | sed 's/^/          /'
        fail=$((fail + 1))
    fi
done

echo
if [ "$fail" -eq 0 ]; then
    echo "$pass case(s) passed"
else
    echo "$fail of $((pass + fail)) case(s) failed"
fi
[ "$fail" -eq 0 ]
