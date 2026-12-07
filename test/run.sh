#!/bin/sh
# Regression tests for la_dedup and la_svg2g.
#
# Dedup cases: test/cases/*.gcode with matching .expect holding the expected
# output of `la_strip | la_dedup`.
#
# SVG2G cases: test/svg2g/*.svg with matching .args and .expect holding the
# expected output of `la_svg2g $(cat case.args) < case.svg`.
#
# Run: make -C src test   or   sh test/run.sh

set -u

here=$(cd "$(dirname "$0")" && pwd)
strip=$here/../src/bin/la_strip
dedup=$here/../src/bin/la_dedup
svg2g=$here/../src/bin/la_svg2g
opt=$here/../src/bin/la_opt

for tool in "$strip" "$dedup" "$svg2g" "$opt"; do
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

for input in "$here"/svg2g/*.svg; do
    [ -f "$input" ] || continue
    name=$(basename "$input" .svg)
    expect=$here/svg2g/$name.expect
    argsfile=$here/svg2g/$name.args

    if [ ! -f "$expect" ]; then
        printf '  FAIL  %-26s (no .expect file)\n' "$name"
        fail=$((fail + 1))
        continue
    fi

    args=""
    if [ -f "$argsfile" ]; then
        args=$(cat "$argsfile")
    fi

    # shellcheck disable=SC2086
    "$svg2g" $args < "$input" > "$actual" 2>/dev/null

    if cmp -s "$expect" "$actual"; then
        printf '  PASS  svg2g/%s\n' "$name"
        pass=$((pass + 1))
    else
        printf '  FAIL  svg2g/%s\n' "$name"
        diff -u "$expect" "$actual" | sed 's/^/          /' | head -40
        fail=$((fail + 1))
    fi
done

for input in "$here"/opt/*.gcode; do
    [ -f "$input" ] || continue
    name=$(basename "$input" .gcode)
    expect=$here/opt/$name.expect

    if [ ! -f "$expect" ]; then
        printf '  FAIL  %-26s (no .expect file)\n' "$name"
        fail=$((fail + 1))
        continue
    fi

    "$opt" < "$input" > "$actual" 2>/dev/null

    if cmp -s "$expect" "$actual"; then
        printf '  PASS  opt/%s\n' "$name"
        pass=$((pass + 1))
    else
        printf '  FAIL  opt/%s\n' "$name"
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
