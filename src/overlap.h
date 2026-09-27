#ifndef overlap_h
#define overlap_h

#include "line.h"

// What the overlap pass did. Only used by the hidden -d flag, so passing NULL
// is fine.
typedef struct {
    int lines_in;
    int lines_out;
    int conflicts;   // overlapping pairs that were resolved
    int boundaries;  // stubs left behind, i.e. places where the power changes
} OverlapStats;

// Resolve overlaps between collinear cuts. The result keeps the order of the
// input, and a cut can be split in two, so the array may grow; both the buffer
// and the count are replaced through the parameters.
void remove_overlapping_lines(Line **lines, int *count, OverlapStats *stats);

#endif
