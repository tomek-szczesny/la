#ifndef CLIPPER2_WRAP_H
#define CLIPPER2_WRAP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Coordinates are in 0.001mm units (1 unit = 0.001 mm). */

typedef struct {
    int64_t x;
    int64_t y;
} c2_pt64;

typedef struct {
    c2_pt64 *pts;
    int count;
} c2_path64;

typedef struct {
    c2_path64 *items;
    int count;
} c2_paths64;

/* Free paths returned by c2_* functions. Safe to call with NULL/items==NULL. */
void c2_paths64_free(c2_paths64 *p);

/*
 * Offset a single closed polygon.
 *
 * pts/count: input polygon vertices (closed implicitly; do not repeat first point).
 * delta: offset distance in 0.001mm units. Positive expands, negative shrinks
 *        (per Clipper2 convention for the given path orientation).
 * join_type: 0 = Miter, 1 = Square, 2 = Bevel, 3 = Round.
 * miter_limit: miter limit (used when join_type is Miter).
 *
 * Returns resulting paths (may be empty / count==0). Caller must free with c2_paths64_free().
 */
c2_paths64 c2_offset_path(const c2_pt64 *pts, int count, int64_t delta, int join_type, double miter_limit);

/*
 * Offset one or more closed polygons as a subject set (Clipper2 unions/resolves as needed).
 * Same parameters as c2_offset_path, but takes multiple input paths.
 */
c2_paths64 c2_offset_paths(const c2_path64 *paths, int count, int64_t delta, int join_type, double miter_limit);

#ifdef __cplusplus
}
#endif

#endif
