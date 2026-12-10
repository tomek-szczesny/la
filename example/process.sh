#!/bin/bash

# This Bash script demonstrates an example workflow.
# It accepts a single argument which is a path to input gcode file.
# It strips all comments and codes unrecognized by la (la_strip),
# deduplicates cuts (la_dedup), duplicates the result into two passes
# (la_dup), and wraps it with the standard header/footer template (la_wrap).

# Exit if la is not installed
for prog in la_strip la_dedup la_dup la_wrap; do
    if ! command -v "$prog" &> /dev/null; then
        echo "Error: la is not installed (missing $prog)" >&2
        exit 1
    fi
done

# Preparing output file name
dirbase="$(dirname -- "$1")"
name="$(basename -- "$1")"
if [[ "$name" == *.* ]]; then
  ext="${name##*.}"                # text after last dot
  base="${name%.*}"                # everything before last dot
  outname="${base}.processed.${ext}"
else
  outname="${name}.processed"
fi
outfile="${dirbase}/${outname}"

# The processing chain of commands
cat "$1" | la_strip | la_dedup | la_dup -n 2 | la_wrap > "$outfile"
